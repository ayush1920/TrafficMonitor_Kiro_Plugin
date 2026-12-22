#pragma once

#include <string>

enum class ProxyMode { System = 0, Direct = 1, Manual = 2 };

struct KiroUsageConfig {
    ProxyMode proxyMode = ProxyMode::Direct;
    std::wstring proxyServer;
    int refreshInterval = 60;
    bool showIcon = true;
    bool showOverage = true;
    bool showAmounts = false;
    bool twoLines = false;
    bool showBar = false;
    bool overageRemaining = false;
};

void SetKiroConfigDirectory(const std::wstring& dir);
std::wstring ResolveKiroConfigPath();
KiroUsageConfig LoadKiroConfig(const std::wstring& path = ResolveKiroConfigPath());
bool SaveKiroConfig(const KiroUsageConfig& config, std::wstring* error = nullptr,
                    const std::wstring& path = ResolveKiroConfigPath());
bool NormalizeKiroConfig(KiroUsageConfig* config, std::wstring* error = nullptr);
