#include "KiroUsageConfig.h"

#include <Windows.h>
#include <winhttp.h>
#include <cwctype>
#include <vector>

extern "C" IMAGE_DOS_HEADER __ImageBase;

namespace {

std::wstring s_configDirectory;

std::wstring Trim(const std::wstring& text) {
    const auto first = text.find_first_not_of(L" \t\r\n");
    return first == std::wstring::npos ? L"" : text.substr(first, text.find_last_not_of(L" \t\r\n") - first + 1);
}

std::wstring ReadValue(const std::wstring& path, const wchar_t* key, const wchar_t* fallback = L"") {
    std::vector<wchar_t> buffer(32768);
    GetPrivateProfileStringW(L"KiroUsage", key, fallback, buffer.data(), static_cast<DWORD>(buffer.size()), path.c_str());
    return buffer.data();
}

int ReadIntValue(const std::wstring& path, const wchar_t* key, int fallback) {
    return GetPrivateProfileIntW(L"KiroUsage", key, fallback, path.c_str());
}

}  // namespace

void SetKiroConfigDirectory(const std::wstring& dir) {
    s_configDirectory = dir;
    if (!s_configDirectory.empty() && s_configDirectory.back() != L'\\' && s_configDirectory.back() != L'/') {
        s_configDirectory += L'\\';
    }
}

std::wstring ResolveKiroConfigPath() {
    if (!s_configDirectory.empty()) {
        return s_configDirectory + L"KiroUsage.ini";
    }
    std::vector<wchar_t> buffer(32768);
    const DWORD length = GetModuleFileNameW(reinterpret_cast<HMODULE>(&__ImageBase), buffer.data(), static_cast<DWORD>(buffer.size()));
    const std::wstring module(buffer.data(), length);
    return module.substr(0, module.find_last_of(L"\\/") + 1) + L"KiroUsage.ini";
}

KiroUsageConfig LoadKiroConfig(const std::wstring& path) {
    KiroUsageConfig config;
    config.proxyServer = ReadValue(path, L"proxy_server");
    config.refreshInterval = ReadIntValue(path, L"refresh_interval", 60);
    if (config.refreshInterval < 15) config.refreshInterval = 15;
    config.showIcon = ReadIntValue(path, L"show_icon", 1) != 0;
    config.showOverage = ReadIntValue(path, L"show_overage", 1) != 0;
    config.showAmounts = ReadIntValue(path, L"show_amounts", 0) != 0;
    config.showBar = ReadIntValue(path, L"show_bar", 0) != 0;
    config.twoLines = ReadIntValue(path, L"two_lines", 0) != 0;
    config.overageRemaining = ReadIntValue(path, L"overage_remaining", 0) != 0;

    const auto mode = ReadValue(path, L"proxy_mode", L"direct");
    if (mode == L"system") config.proxyMode = ProxyMode::System;
    else if (mode == L"manual") config.proxyMode = ProxyMode::Manual;
    else config.proxyMode = ProxyMode::Direct;

    return config;
}

bool NormalizeKiroConfig(KiroUsageConfig* config, std::wstring* error) {
    if (error) error->clear();
    config->proxyServer = Trim(config->proxyServer);
    if (config->refreshInterval < 15) config->refreshInterval = 15;
    if (config->proxyMode != ProxyMode::Manual) return true;

    std::wstring url = config->proxyServer;
    if (url.find(L"://") == std::wstring::npos) url = L"http://" + url;

    URL_COMPONENTS parts{};
    parts.dwStructSize = sizeof(parts);
    parts.dwHostNameLength = parts.dwUserNameLength = parts.dwPasswordLength =
        parts.dwUrlPathLength = parts.dwExtraInfoLength = static_cast<DWORD>(-1);

    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &parts) || parts.nScheme != INTERNET_SCHEME_HTTP ||
        !parts.dwHostNameLength || !parts.nPort) {
        if (error) *error = L"Please enter a valid HTTP proxy address (e.g. 127.0.0.1:7890).";
        return false;
    }

    std::wstring host(parts.lpszHostName, parts.dwHostNameLength);
    if (host.find(L':') != std::wstring::npos && host.front() != L'[') host = L"[" + host + L"]";
    config->proxyServer = host + L":" + std::to_wstring(parts.nPort);
    return true;
}

bool SaveKiroConfig(const KiroUsageConfig& input, std::wstring* error, const std::wstring& path) {
    auto config = input;
    if (!NormalizeKiroConfig(&config, error)) return false;

    const wchar_t* mode = config.proxyMode == ProxyMode::Manual ? L"manual" :
        config.proxyMode == ProxyMode::System ? L"system" : L"direct";

    std::wstring text = L"\ufeff[KiroUsage]\r\n";
    text += L"proxy_mode=" + std::wstring(mode) + L"\r\n";
    text += L"proxy_server=" + config.proxyServer + L"\r\n";
    text += L"refresh_interval=" + std::to_wstring(config.refreshInterval) + L"\r\n";
    text += std::wstring(L"show_icon=") + (config.showIcon ? L"1" : L"0") + L"\r\n";
    text += std::wstring(L"show_overage=") + (config.showOverage ? L"1" : L"0") + L"\r\n";
    text += std::wstring(L"show_amounts=") + (config.showAmounts ? L"1" : L"0") + L"\r\n";
    text += std::wstring(L"show_bar=") + (config.showBar ? L"1" : L"0") + L"\r\n";
    text += std::wstring(L"two_lines=") + (config.twoLines ? L"1" : L"0") + L"\r\n";
    text += std::wstring(L"overage_remaining=") + (config.overageRemaining ? L"1" : L"0") + L"\r\n";

    const auto temporary = path + L".tmp";
    HANDLE file = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        if (error) *error = L"Failed to save configuration: " + path;
        return false;
    }

    DWORD written = 0;
    const DWORD size = static_cast<DWORD>(text.size() * sizeof(wchar_t));
    const bool saved = WriteFile(file, text.data(), size, &written, nullptr) && written == size;
    CloseHandle(file);

    if (!saved || !MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(temporary.c_str());
        if (error) *error = L"Configuration write failed: " + path;
        return false;
    }

    WritePrivateProfileStringW(nullptr, nullptr, nullptr, path.c_str());
    return true;
}
