#include "KiroUsageConfig.h"
#include "KiroUsageCore.h"
#include "KiroUsageFetcher.h"
#include "KiroUsageOptions.h"
#include "KiroUsageVersion.h"
#include "PluginInterface.h"
#include "resource.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <mutex>
#include <string>
#include <thread>

extern "C" IMAGE_DOS_HEADER __ImageBase;

namespace {

constexpr int kIconGap = 3;     // pixels between the icon and the value
constexpr int kBarHeight = 2;   // pixels of the remaining-credits bar under the item

// Icon edge in pixels for the DC's DPI. The .ico holds 16 and 32 pixel images.
int IconSizeFor(HDC hdc) {
    int dpi = GetDeviceCaps(hdc, LOGPIXELSY);
    if (dpi <= 0) dpi = 96;
    return std::max(8, MulDiv(16, dpi, 96));
}

// Single display item: "Kiro: 93.2%" in the taskbar, full details on hover.
// With the icon option on, the item draws itself: the Kiro icon replaces the text label.
// With it off, TrafficMonitor draws the label (editable in its Display Text settings).
class KiroDisplayItem final : public IPluginItem {
public:
    KiroDisplayItem()
        : name_(L"Kiro Credits Remaining")
        , id_(L"kiro_credits_remaining")
        , label_(L"Kiro: ")
        , sample_(L"100.0% OV:0%") {}

    const wchar_t* GetItemName() const override { return name_; }
    const wchar_t* GetItemId() const override { return id_; }
    const wchar_t* GetItemLableText() const override { return label_; }
    const wchar_t* GetItemValueText() const override { return valueText_.c_str(); }
    const wchar_t* GetItemValueSampleText() const override { return sample_; }
    int IsDrawResourceUsageGraph() const override { return 1; }
    float GetResourceUsageGraphValue() const override { return usageRatio_; }

    bool IsCustomDraw() const override { return showIcon_.load(); }
    int GetItemWidth() const override { return 80; }

    int GetItemWidthEx(void* hDC) const override {
        HDC hdc = static_cast<HDC>(hDC);
        if (!hdc) return 80;
        SIZE value{}, sample{};
        const std::wstring text = ValueCopy();
        GetTextExtentPoint32W(hdc, text.c_str(), static_cast<int>(text.size()), &value);
        GetTextExtentPoint32W(hdc, L"100.0%", 6, &sample);
        return IconSizeFor(hdc) + kIconGap + std::max(value.cx, sample.cx) + 4;
    }

    void DrawItem(void* hDC, int x, int y, int w, int h, bool) override {
        HDC hdc = static_cast<HDC>(hDC);
        if (!hdc) return;

        const int icon = std::min(IconSizeFor(hdc), h);
        if (HICON handle = IconFor(icon)) {
            DrawIconEx(hdc, x, y + (h - icon) / 2, handle, icon, icon, 0, nullptr, DI_NORMAL);
        }

        const std::wstring text = ValueCopy();
        const float ratio = usageRatio_;
        const int prevMode = SetBkMode(hdc, TRANSPARENT);
        const COLORREF prevColor = GetTextColor(hdc);
        const COLORREF host = hostValueColor_.load();
        const COLORREF color = (host != CLR_INVALID) ? host : prevColor;
        SetTextColor(hdc, color);

        RECT area{ x + icon + kIconGap, y, x + w, y + h };
        DrawTextW(hdc, text.c_str(), -1, &area, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

        if (ratio > 0.0f) {
            RECT bar{ x, y + h - kBarHeight, x + static_cast<int>(w * std::min(ratio, 1.0f)), y + h };
            if (HBRUSH brush = CreateSolidBrush(color)) {
                FillRect(hdc, &bar, brush);
                DeleteObject(brush);
            }
        }

        SetTextColor(hdc, prevColor);
        SetBkMode(hdc, prevMode);
    }

    void SetSnapshot(const KiroUsageSnapshot& snap, bool hidePercent = false) {
        std::wstring text = FormatKiroValue(snap, hidePercent);
        std::lock_guard<std::mutex> lock(textMutex_);
        valueText_ = std::move(text);
        usageRatio_ = GetKiroUsageRatio(snap);
    }

    void SetShowIcon(bool show) { showIcon_.store(show); }
    void SetHostValueColor(COLORREF color) { hostValueColor_.store(color); }

private:
    std::wstring ValueCopy() const {
        std::lock_guard<std::mutex> lock(textMutex_);
        return valueText_;
    }

    // Loaded at the pixel size needed, so the 16 or 32 pixel image is scaled as little as possible.
    HICON IconFor(int size) const {
        if (iconSize_ != size) {
            if (icon_) DestroyIcon(icon_);
            icon_ = static_cast<HICON>(LoadImageW(
                reinterpret_cast<HINSTANCE>(&__ImageBase), MAKEINTRESOURCEW(IDI_KIRO_ICON),
                IMAGE_ICON, size, size, LR_DEFAULTCOLOR));
            iconSize_ = size;
        }
        return icon_;
    }

    const wchar_t* name_;
    const wchar_t* id_;
    const wchar_t* label_;
    const wchar_t* sample_;
    std::wstring valueText_ = L"--";
    float usageRatio_ = 0.0f;
    mutable std::mutex textMutex_;
    std::atomic<bool> showIcon_{ true };
    std::atomic<COLORREF> hostValueColor_{ CLR_INVALID };
    mutable HICON icon_ = nullptr;
    mutable int iconSize_ = 0;
};

class KiroUsagePlugin final : public ITMPlugin {
public:
    static KiroUsagePlugin& Instance() {
        static KiroUsagePlugin plugin;
        return plugin;
    }

    int GetAPIVersion() const override { return 8; }

    IPluginItem* GetItem(int index) override {
        return index == 0 ? &item_ : nullptr;
    }

    void DataRequired() override {
        const auto now = std::chrono::steady_clock::now();
        KiroUsageConfig config;
        unsigned long long generation = 0;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (fetchInProgress_) return;

            const int intervalSec = (config_.refreshInterval < 15) ? 15 : config_.refreshInterval;
            const auto minInterval = std::chrono::seconds(intervalSec);

            if (!forceRefresh_ && lastFetch_.time_since_epoch().count() != 0 && (now - lastFetch_) < minInterval) {
                return;
            }

            fetchInProgress_ = true;
            forceRefresh_ = false;
            lastFetch_ = now;
            config = config_;
            generation = configGeneration_;
        }

        std::thread([this, config, generation]() {
            KiroUsageSnapshot snapshot = fetcher_.Fetch(config);

            std::lock_guard<std::mutex> lock(mutex_);
            fetchInProgress_ = false;
            if (generation != configGeneration_) return;

            snapshot_ = std::move(snapshot);
            item_.SetSnapshot(snapshot_, hidePercent_);
            tooltip_ = BuildKiroTooltip(snapshot_);
        }).detach();
    }

    OptionReturn ShowOptionsDialog(void* parent) override {
        KiroUsageConfig config;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            config = config_;
        }

        if (!ShowKiroOptions(reinterpret_cast<HWND>(parent), &config)) {
            return OR_OPTION_UNCHANGED;
        }

        {
            std::lock_guard<std::mutex> lock(mutex_);
            config_ = std::move(config);
            ++configGeneration_;
            lastFetch_ = {};
            forceRefresh_ = true;
            snapshot_ = {};
            item_.SetShowIcon(config_.showIcon);
            item_.SetSnapshot(snapshot_, hidePercent_);
            tooltip_ = L"Kiro Usage: waiting for data...";
        }

        DataRequired();
        return OR_OPTION_CHANGED;
    }

    const wchar_t* GetInfo(PluginInfoIndex index) override {
        switch (index) {
        case TMI_NAME:        return L"Kiro Usage";
        case TMI_DESCRIPTION: return L"Displays Kiro credit quota and overage in TrafficMonitor.";
        case TMI_AUTHOR:      return L"TrafficMonitor Community";
        case TMI_COPYRIGHT:   return L"MIT License";
        case TMI_VERSION:     return KIRO_USAGE_VERSION_WIDE;
        case TMI_URL:         return L"https://github.com/ayush1920/TrafficMonitor_Kiro_Plugin";
        default:              return L"";
        }
    }

    const wchar_t* GetTooltipInfo() override {
        std::lock_guard<std::mutex> lock(mutex_);
        return tooltip_.c_str();
    }

    void* GetPluginIcon() override {
        if (!pluginIcon_) {
            pluginIcon_ = static_cast<HICON>(LoadImageW(
                reinterpret_cast<HINSTANCE>(&__ImageBase),
                MAKEINTRESOURCEW(IDI_KIRO_ICON),
                IMAGE_ICON, 0, 0, LR_DEFAULTCOLOR | LR_SHARED));
        }
        return pluginIcon_;
    }

    void OnExtenedInfo(ExtendedInfoIndex index, const wchar_t* data) override {
        if (index == EI_CONFIG_DIR && data && *data) {
            SetKiroConfigDirectory(data);
            std::lock_guard<std::mutex> lock(mutex_);
            config_ = LoadKiroConfig();
            item_.SetShowIcon(config_.showIcon);
            forceRefresh_ = true;
        } else if (index == EI_VALUE_TEXT_COLOR && data && *data) {
            item_.SetHostValueColor(static_cast<COLORREF>(wcstoul(data, nullptr, 10)));
        } else if (index == EI_TASKBAR_WND_NOT_SHOW_PERCENT && data) {
            bool hide = (*data == L'1' || _wcsicmp(data, L"true") == 0);
            std::lock_guard<std::mutex> lock(mutex_);
            hidePercent_ = hide;
            item_.SetSnapshot(snapshot_, hidePercent_);
        }
    }

    void OnInitialize(ITrafficMonitor* pApp) override {
        app_ = pApp;
    }

private:
    KiroUsagePlugin() {
        config_ = LoadKiroConfig();
        item_.SetShowIcon(config_.showIcon);
    }

    KiroUsageConfig config_;
    unsigned long long configGeneration_ = 0;
    KiroUsageFetcher fetcher_;
    bool hidePercent_ = false;

    KiroDisplayItem item_;

    mutable std::mutex mutex_;
    KiroUsageSnapshot snapshot_;
    std::wstring tooltip_ = L"Kiro Usage: waiting for data...";
    bool fetchInProgress_ = false;
    bool forceRefresh_ = true;
    std::chrono::steady_clock::time_point lastFetch_{};
    ITrafficMonitor* app_ = nullptr;
    HICON pluginIcon_ = nullptr;
};

}  // namespace

extern "C" __declspec(dllexport) ITMPlugin* TMPluginGetInstance() {
    return &KiroUsagePlugin::Instance();
}