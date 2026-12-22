#include "KiroUsageOptions.h"
#include "resource.h"

#include <string>
#include <vector>

extern "C" IMAGE_DOS_HEADER __ImageBase;

namespace {

std::wstring ReadEdit(HWND dialog, int id) {
    HWND edit = GetDlgItem(dialog, id);
    if (!edit) return {};
    int len = GetWindowTextLengthW(edit);
    std::vector<wchar_t> text(static_cast<size_t>(len) + 1);
    GetWindowTextW(edit, text.data(), static_cast<int>(text.size()));
    return text.data();
}

INT_PTR CALLBACK OptionsProc(HWND dialog, UINT message, WPARAM wparam, LPARAM lparam) {
    auto* config = reinterpret_cast<KiroUsageConfig*>(GetWindowLongPtrW(dialog, DWLP_USER));

    if (message == WM_INITDIALOG) {
        config = reinterpret_cast<KiroUsageConfig*>(lparam);
        SetWindowLongPtrW(dialog, DWLP_USER, lparam);

        CheckDlgButton(dialog, IDC_SHOW_ICON, config->showIcon ? BST_CHECKED : BST_UNCHECKED);
        CheckDlgButton(dialog, IDC_SHOW_OVERAGE, config->showOverage ? BST_CHECKED : BST_UNCHECKED);
        CheckDlgButton(dialog, IDC_SHOW_AMOUNTS, config->showAmounts ? BST_CHECKED : BST_UNCHECKED);
        CheckDlgButton(dialog, IDC_OVERAGE_REMAINING, config->overageRemaining ? BST_CHECKED : BST_UNCHECKED);
        CheckDlgButton(dialog, IDC_SHOW_BAR, config->showBar ? BST_CHECKED : BST_UNCHECKED);
        CheckDlgButton(dialog, IDC_TWO_LINES, config->twoLines ? BST_CHECKED : BST_UNCHECKED);
        SetDlgItemTextW(dialog, IDC_PROXY_SERVER, config->proxyServer.c_str());
        SetDlgItemTextW(dialog, IDC_REFRESH_INTERVAL, std::to_wstring(config->refreshInterval).c_str());

        // Order matches enum ProxyMode: 0 = System, 1 = Direct, 2 = Manual
        SendDlgItemMessageW(dialog, IDC_PROXY_MODE, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"System proxy (auto-detect / PAC)"));
        SendDlgItemMessageW(dialog, IDC_PROXY_MODE, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Direct connection (no proxy)"));
        SendDlgItemMessageW(dialog, IDC_PROXY_MODE, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Manual HTTP proxy"));

        int sel = static_cast<int>(config->proxyMode);
        if (sel < 0 || sel > 2) sel = 1;
        SendDlgItemMessageW(dialog, IDC_PROXY_MODE, CB_SETCURSEL, sel, 0);
        EnableWindow(GetDlgItem(dialog, IDC_PROXY_SERVER), config->proxyMode == ProxyMode::Manual);
        return TRUE;
    }

    if (message == WM_COMMAND) {
        switch (LOWORD(wparam)) {
        case IDC_PROXY_MODE:
            if (HIWORD(wparam) == CBN_SELCHANGE) {
                int cur = static_cast<int>(SendDlgItemMessageW(dialog, IDC_PROXY_MODE, CB_GETCURSEL, 0, 0));
                EnableWindow(GetDlgItem(dialog, IDC_PROXY_SERVER), cur == 2);
            }
            return TRUE;

        case IDOK: {
            auto next = *config;
            next.showIcon = IsDlgButtonChecked(dialog, IDC_SHOW_ICON) == BST_CHECKED;
            next.showOverage = IsDlgButtonChecked(dialog, IDC_SHOW_OVERAGE) == BST_CHECKED;
            next.showAmounts = IsDlgButtonChecked(dialog, IDC_SHOW_AMOUNTS) == BST_CHECKED;
            next.overageRemaining = IsDlgButtonChecked(dialog, IDC_OVERAGE_REMAINING) == BST_CHECKED;
            next.showBar = IsDlgButtonChecked(dialog, IDC_SHOW_BAR) == BST_CHECKED;
            next.twoLines = IsDlgButtonChecked(dialog, IDC_TWO_LINES) == BST_CHECKED;
            next.proxyServer = ReadEdit(dialog, IDC_PROXY_SERVER);

            int cur = static_cast<int>(SendDlgItemMessageW(dialog, IDC_PROXY_MODE, CB_GETCURSEL, 0, 0));
            next.proxyMode = (cur >= 0 && cur <= 2) ? static_cast<ProxyMode>(cur) : ProxyMode::Direct;

            try {
                next.refreshInterval = std::stoi(ReadEdit(dialog, IDC_REFRESH_INTERVAL));
            } catch (...) {
                next.refreshInterval = 60;
            }

            std::wstring error;
            if (!NormalizeKiroConfig(&next, &error) || !SaveKiroConfig(next, &error)) {
                MessageBoxW(dialog, error.c_str(), L"Kiro Usage", MB_OK | MB_ICONERROR);
                return TRUE;
            }

            *config = std::move(next);
            EndDialog(dialog, IDOK);
            return TRUE;
        }

        case IDCANCEL:
            EndDialog(dialog, IDCANCEL);
            return TRUE;
        }
    }

    if (message == WM_CLOSE) {
        EndDialog(dialog, IDCANCEL);
        return TRUE;
    }

    return FALSE;
}

}  // namespace

bool ShowKiroOptions(HWND parent, KiroUsageConfig* config) {
    const auto result = DialogBoxParamW(
        reinterpret_cast<HMODULE>(&__ImageBase),
        MAKEINTRESOURCEW(IDD_OPTIONS),
        parent,
        OptionsProc,
        reinterpret_cast<LPARAM>(config));

    if (result == -1) {
        MessageBoxW(parent, L"Failed to display the Kiro Usage options dialog.", L"Kiro Usage", MB_OK | MB_ICONERROR);
    }
    return result == IDOK;
}