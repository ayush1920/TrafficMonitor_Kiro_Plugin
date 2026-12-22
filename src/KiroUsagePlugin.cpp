#include "KiroUsageConfig.h"
#include "KiroUsageCore.h"
#include "KiroUsageFetcher.h"
#include "KiroUsageOptions.h"
#include "KiroUsageVersion.h"
#include "PluginInterface.h"
#include "resource.h"

#include <chrono>
#include <mutex>
#include <string>
#include <thread>

extern "C" IMAGE_DOS_HEADER __ImageBase;

namespace {

// Single display item: "Kiro: 93.2%" in the taskbar, full details on hover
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

    void SetSnapshot(const KiroUsageSnapshot& snap, bool hidePercent = false) {
        valueText_ = FormatKiroValue(snap, hidePercent);
        usageRatio_ = GetKiroUsageRatio(snap);
    }

private:
    const wchar_t* name_;
    const wchar_t* id_;
    const wchar_t* label_;
    const wchar_t* sample_;
    std::wstring valueText_ = L"--";
    float usageRatio_ = 0.0f;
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
            forceRefresh_ = true;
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
