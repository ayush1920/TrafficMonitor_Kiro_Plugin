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

// Credits item: "80% Ov 0.4%" on one line, or just "80%" when the overage has its own item.
// Overage item: "Ov 0.4%". With both enabled in TrafficMonitor's Display Settings, the host stacks
// them in one column, so this works on every TrafficMonitor version (no double-row support needed).
// With the icon option on, the items draw themselves and the Kiro icon replaces the text label.
class KiroDisplayItem final : public IPluginItem {
public:
    enum class Role { Credits, Overage };

    KiroDisplayItem(Role role, const wchar_t* name, const wchar_t* id, const wchar_t* label, const wchar_t* sample)
        : role_(role), name_(name), id_(id), label_(label), sample_(sample) {}

    const wchar_t* GetItemName() const override { return name_; }
    const wchar_t* GetItemId() const override { return id_; }
    const wchar_t* GetItemLableText() const override { return label_; }
    const wchar_t* GetItemValueText() const override { return valueText_.c_str(); }
    const wchar_t* GetItemValueSampleText() const override { return sample_; }
    int IsDrawResourceUsageGraph() const override { return (role_ == Role::Credits && showBar_.load()) ? 1 : 0; }
    float GetResourceUsageGraphValue() const override { return usageRatio_; }

    bool IsCustomDraw() const override { return true; }
    int GetItemWidth() const override { return 80; }

    int GetItemWidthEx(void* hDC) const override {
        HDC hdc = static_cast<HDC>(hDC);
        if (!hdc) return 80;
        return TextIndent(hdc) + TextWidth(hdc, TextCopy()) + 4;
    }

    void DrawItem(void* hDC, int x, int y, int w, int h, bool) override {
        HDC hdc = static_cast<HDC>(hDC);
        if (!hdc) return;

        // The overage item has no icon but keeps the same indent so its text lines up under the credits.
        const int indent = TextIndent(hdc);
        if (role_ == Role::Credits && showIcon_.load()) {
            const int icon = std::min(IconSizeFor(hdc), h);
            if (HICON handle = IconFor(icon)) {
                DrawIconEx(hdc, x, y + (h - icon) / 2, handle, icon, icon, 0, nullptr, DI_NORMAL);
            }
        }

        const std::wstring text = TextCopy();
        const float ratio = usageRatio_;
        const int prevMode = SetBkMode(hdc, TRANSPARENT);
        const COLORREF prevColor = GetTextColor(hdc);
        const COLORREF host = hostValueColor_.load();
        const COLORREF color = (host != CLR_INVALID) ? host : prevColor;
        SetTextColor(hdc, color);

        RECT area{ x + indent, y, x + w, y + h };
        DrawTextW(hdc, text.c_str(), -1, &area, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

        if (role_ == Role::Credits && showBar_.load() && ratio > 0.0f) {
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
        const KiroDisplayText lines = FormatKiroLines(snap, opts);

        std::wstring text;
        if (role_ == Role::Overage) {
            text = lines.line2;
        } else if (config.twoLines || lines.line2.empty()) {
            text = lines.line1;
        } else {
            text = lines.line1 + L" " + lines.line2;
        }
        {
            std::lock_guard<std::mutex> lock(textMutex_);
            valueText_ = std::move(text);
            usageRatio_ = GetKiroUsageRatio(snap);
        }
        showIcon_.store(config.showIcon);
        showBar_.store(config.showBar);
    }

    void SetHostValueColor(COLORREF color) { hostValueColor_.store(color); }

private:
    int TextIndent(HDC hdc) const { return showIcon_.load() ? IconSizeFor(hdc) + kIconGap : 0; }

    static int TextWidth(HDC hdc, const std::wstring& s) {
        SIZE size{};
        GetTextExtentPoint32W(hdc, s.c_str(), static_cast<int>(s.size()), &size);
        return size.cx;
    }

    std::wstring TextCopy() const {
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

    Role role_;
    const wchar_t* name_;
    const wchar_t* id_;
    const wchar_t* label_;
    const wchar_t* sample_;
    std::wstring valueText_ = L"--";
    float usageRatio_ = 0.0f;
    mutable std::mutex textMutex_;
    std::atomic<bool> showIcon_{ true };
    std::atomic<bool> showBar_{ false };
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
        switch (index) {
        case 0: return &item_;
        case 1: return &overageItem_;
        default: return nullptr;
        }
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
            UpdateItems();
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
            UpdateItems();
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
            L"Overage Counts Down (remaining)", L"Overage As Its Own Item" };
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
        {
            std::lock_guard<std::mutex> lock(mutex_);
            switch (index) {
            case 1: config_.showOverage = !config_.showOverage; break;
            case 2: config_.showAmounts = !config_.showAmounts; break;
            case 3: config_.overageRemaining = !config_.overageRemaining; break;
            case 4: config_.twoLines = !config_.twoLines; break;
            default: return;
            }
            SaveKiroConfig(config_);
            UpdateItems();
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
            UpdateItems();
            forceRefresh_ = true;
        } else if (index == EI_VALUE_TEXT_COLOR && data && *data) {
            const COLORREF color = static_cast<COLORREF>(wcstoul(data, nullptr, 10));
            item_.SetHostValueColor(color);
            overageItem_.SetHostValueColor(color);
        } else if (index == EI_TASKBAR_WND_NOT_SHOW_PERCENT && data) {
            bool hide = (*data == L'1' || _wcsicmp(data, L"true") == 0);
            std::lock_guard<std::mutex> lock(mutex_);
            hidePercent_ = hide;
            UpdateItems();
        }
    }

    void OnInitialize(ITrafficMonitor* pApp) override {
        app_ = pApp;
    }

private:
    void UpdateItems() {
        item_.Update(snapshot_, config_, hidePercent_);
        overageItem_.Update(snapshot_, config_, hidePercent_);
    }

    KiroUsagePlugin() {
        config_ = LoadKiroConfig();
        UpdateItems();
    }

    KiroUsageConfig config_;
    unsigned long long configGeneration_ = 0;
    KiroUsageFetcher fetcher_;
    bool hidePercent_ = false;

    KiroDisplayItem item_{ KiroDisplayItem::Role::Credits, L"Kiro Credits Remaining",
                           L"kiro_credits_remaining", L"Kiro: ", L"100% Ov 100%" };
    KiroDisplayItem overageItem_{ KiroDisplayItem::Role::Overage, L"Kiro Overage",
                                  L"kiro_overage", L"Kiro Ov: ", L"Ov 100%" };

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