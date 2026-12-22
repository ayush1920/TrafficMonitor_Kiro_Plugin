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

// Two rows fit only when the cell is at least 1.5x the glyph height (and 24 px). Half-height
// cells, such as horizontal arrangement or 125%-150% DPI, lay the text out on one row instead.
bool CanStackTwoRows(HDC hdc, int h) {
    if (h <= 0) return true;
    SIZE ref{};
    GetTextExtentPoint32W(hdc, L"0", 1, &ref);
    const int fontH = ref.cy > 0 ? ref.cy : 16;
    return h >= std::max(24, (fontH * 3 + 1) / 2);
}

// Single display item. Single line: "80% Ov 0.4%". Two lines: credits on top, overage below.
// With the icon option on, the item draws itself and the Kiro icon replaces the text label.
// With it off (and one line), TrafficMonitor draws the label (editable in its Display Text settings).
class KiroDisplayItem final : public IPluginItem {
public:
    KiroDisplayItem()
        : name_(L"Kiro Credits Remaining")
        , id_(L"kiro_credits_remaining")
        , label_(L"Kiro: ")
        , sample_(L"100% Ov 100%") {}

    const wchar_t* GetItemName() const override { return name_; }
    const wchar_t* GetItemId() const override { return id_; }
    const wchar_t* GetItemLableText() const override { return label_; }
    const wchar_t* GetItemValueText() const override { return valueText_.c_str(); }
    const wchar_t* GetItemValueSampleText() const override { return sample_; }
    int IsDrawResourceUsageGraph() const override { return showBar_.load() ? 1 : 0; }
    float GetResourceUsageGraphValue() const override { return usageRatio_; }

    bool IsCustomDraw() const override { return true; }
    // Read by TrafficMonitor on every layout pass (about once a second), so toggling needs no restart.
    // Two rows are claimed only when there is an overage line to put on the second row.
    int IsDoubleLineExclusive() const override { return WantsTwoRows() ? 1 : 0; }
    int GetItemWidth() const override { return 80; }

    int GetItemWidthEx(void* hDC) const override {
        HDC hdc = static_cast<HDC>(hDC);
        if (!hdc) return 80;
        const KiroDisplayText text = TextCopy();
        const bool two = WantsTwoRows() && CanStackTwoRows(hdc, lastDrawH_.load());
        int widest = TextWidth(hdc, two ? text.line1 : Combined(text));
        if (two) widest = std::max(widest, TextWidth(hdc, text.line2));
        const int iconPart = showIcon_.load() ? IconSizeFor(hdc) + kIconGap : 0;
        return iconPart + widest + 4;
    }

    void DrawItem(void* hDC, int x, int y, int w, int h, bool) override {
        HDC hdc = static_cast<HDC>(hDC);
        if (!hdc) return;
        if (h > 0) lastDrawH_.store(h);

        int textX = x;
        if (showIcon_.load()) {
            const int icon = std::min(IconSizeFor(hdc), h);
            if (HICON handle = IconFor(icon)) {
                DrawIconEx(hdc, x, y + (h - icon) / 2, handle, icon, icon, 0, nullptr, DI_NORMAL);
            }
            textX = x + icon + kIconGap;
        }

        const KiroDisplayText text = TextCopy();
        const float ratio = usageRatio_;
        const int prevMode = SetBkMode(hdc, TRANSPARENT);
        const COLORREF prevColor = GetTextColor(hdc);
        const COLORREF host = hostValueColor_.load();
        const COLORREF color = (host != CLR_INVALID) ? host : prevColor;
        SetTextColor(hdc, color);

        const UINT flags = DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX;
        if (WantsTwoRows() && CanStackTwoRows(hdc, h)) {
            RECT top{ textX, y, x + w, y + h / 2 };
            RECT bottom{ textX, y + h / 2, x + w, y + h };
            DrawTextW(hdc, text.line1.c_str(), -1, &top, flags);
            DrawTextW(hdc, text.line2.c_str(), -1, &bottom, flags);
        } else {
            RECT area{ textX, y, x + w, y + h };
            const std::wstring one = Combined(text);
            DrawTextW(hdc, one.c_str(), -1, &area, flags);
        }

        if (showBar_.load() && ratio > 0.0f) {
            RECT bar{ x, y + h - kBarHeight, x + static_cast<int>(w * std::min(ratio, 1.0f)), y + h };
            if (HBRUSH brush = CreateSolidBrush(color)) {
                FillRect(hdc, &bar, brush);
                DeleteObject(brush);
            }
        }

        SetTextColor(hdc, prevColor);
        SetBkMode(hdc, prevMode);
    }

    void Update(const KiroUsageSnapshot& snap, const KiroUsageConfig& config, bool hidePercent) {
        KiroDisplayOptions opts;
        opts.hidePercent = hidePercent;
        opts.showOverage = config.showOverage;
        opts.showAmounts = config.showAmounts;
        opts.overageRemaining = config.overageRemaining;
        KiroDisplayText text = FormatKiroLines(snap, opts);
        {
            std::lock_guard<std::mutex> lock(textMutex_);
            text_ = std::move(text);
            valueText_ = Combined(text_);
            usageRatio_ = GetKiroUsageRatio(snap);
        }
        showIcon_.store(config.showIcon);
        twoLines_.store(config.twoLines);
        showBar_.store(config.showBar);
        hasOverageLine_.store(!text_.line2.empty());
    }

    void SetHostValueColor(COLORREF color) { hostValueColor_.store(color); }

private:
    bool WantsTwoRows() const { return twoLines_.load() && hasOverageLine_.load(); }

    static std::wstring Combined(const KiroDisplayText& t) {
        return t.line2.empty() ? t.line1 : t.line1 + L" " + t.line2;
    }

    static int TextWidth(HDC hdc, const std::wstring& s) {
        SIZE size{};
        GetTextExtentPoint32W(hdc, s.c_str(), static_cast<int>(s.size()), &size);
        return size.cx;
    }

    KiroDisplayText TextCopy() const {
        std::lock_guard<std::mutex> lock(textMutex_);
        return text_;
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
    KiroDisplayText text_{ L"--", L"" };
    float usageRatio_ = 0.0f;
    mutable std::mutex textMutex_;
    std::atomic<bool> showIcon_{ true };
    std::atomic<bool> twoLines_{ false };
    std::atomic<bool> showBar_{ false };
    std::atomic<bool> hasOverageLine_{ false };
    std::atomic<int> lastDrawH_{ 0 };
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
            item_.Update(snapshot_, config_, hidePercent_);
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
            item_.Update(snapshot_, config_, hidePercent_);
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

    // Right-click menu entries, listed under the plugin name like the Antigravity plugin's.
    int GetCommandCount() override { return 5; }

    const wchar_t* GetCommandName(int index) override {
        static const wchar_t* names[] = {
            L"Refresh Quota Now", L"Show Overage", L"Show Amounts (used/limit)",
            L"Overage Counts Down (remaining)", L"Two Lines" };
        return (index >= 0 && index < 5) ? names[index] : nullptr;
    }

    int IsCommandChecked(int index) override {
        std::lock_guard<std::mutex> lock(mutex_);
        switch (index) {
        case 1: return config_.showOverage;
        case 2: return config_.showAmounts;
        case 3: return config_.overageRemaining;
        case 4: return config_.twoLines;
        default: return 0;
        }
    }

    void OnPluginCommand(int index, void*, void*) override {
        if (index == 0) {
            {
                std::lock_guard<std::mutex> lock(mutex_);
                forceRefresh_ = true;
            }
            DataRequired();
            return;
        }
        std::lock_guard<std::mutex> lock(mutex_);
        switch (index) {
        case 1: config_.showOverage = !config_.showOverage; break;
        case 2: config_.showAmounts = !config_.showAmounts; break;
        case 3: config_.overageRemaining = !config_.overageRemaining; break;
        case 4:
            config_.twoLines = !config_.twoLines;
            break;
        default: return;
        }
        SaveKiroConfig(config_);
        item_.Update(snapshot_, config_, hidePercent_);
        RefreshHostWindows();
    }

    // Repaint the taskbar and main window so the new layout shows without waiting for the next tick.
    void RefreshHostWindows() {
        if (!app_) return;
        for (void* handle : { app_->GetTaskbarWindowHwnd(), app_->GetMainWindowHwnd() }) {
            HWND wnd = static_cast<HWND>(handle);
            if (wnd && IsWindow(wnd)) InvalidateRect(wnd, nullptr, FALSE);
        }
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
            item_.Update(snapshot_, config_, hidePercent_);
            forceRefresh_ = true;
        } else if (index == EI_VALUE_TEXT_COLOR && data && *data) {
            item_.SetHostValueColor(static_cast<COLORREF>(wcstoul(data, nullptr, 10)));
        } else if (index == EI_TASKBAR_WND_NOT_SHOW_PERCENT && data) {
            bool hide = (*data == L'1' || _wcsicmp(data, L"true") == 0);
            std::lock_guard<std::mutex> lock(mutex_);
            hidePercent_ = hide;
            item_.Update(snapshot_, config_, hidePercent_);
        }
    }

    void OnInitialize(ITrafficMonitor* pApp) override {
        app_ = pApp;
    }

private:
    KiroUsagePlugin() {
        config_ = LoadKiroConfig();
        item_.Update(snapshot_, config_, hidePercent_);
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