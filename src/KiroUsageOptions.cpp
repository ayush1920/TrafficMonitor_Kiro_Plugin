#include "KiroUsageOptions.h"
#include "KiroUsageConfig.h"

#include <Windows.h>
#include <CommCtrl.h>
#include <string>

// Simple options dialog with proxy settings
bool ShowKiroOptions(HWND parent, KiroUsageConfig* config) {
    // For the initial release we use a simple MessageBox-based approach.
    // A full dialog resource can be added later.
    std::wstring msg = L"Kiro Usage Plugin Settings\n\n";
    msg += L"Current proxy mode: ";
    switch (config->proxyMode) {
        case ProxyMode::System: msg += L"System"; break;
        case ProxyMode::Manual: msg += L"Manual (" + config->proxyServer + L")"; break;
        default: msg += L"Direct"; break;
    }
    msg += L"\nRefresh interval: " + std::to_wstring(config->refreshInterval) + L"s";
    msg += L"\n\nThe plugin auto-detects the Kiro IDE token from:";
    msg += L"\n  %USERPROFILE%\\.aws\\sso\\cache\\kiro-auth-token.json";
    msg += L"\n\nEdit KiroUsage.ini in the plugin directory to configure proxy settings.";

    MessageBoxW(parent, msg.c_str(), L"Kiro Usage Options", MB_OK | MB_ICONINFORMATION);
    return false; // no changes made via dialog
}
