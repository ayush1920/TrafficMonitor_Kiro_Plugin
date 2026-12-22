#pragma once

#include <string>

struct KiroUsageSnapshot {
    bool success = false;
    std::wstring errorMessage;

    std::wstring plan;       // e.g. "KIRO PRO+"
    std::wstring email;
    std::wstring resetDate;  // e.g. "2027-01-01"

    // Plan credits
    double usedCredits = 0.0;
    double limitCredits = 0.0;

    // Overage
    bool overageEnabled = false;
    bool overageCapable = false;
    double overageUsed = 0.0;
    double overageCap = 0.0;
    double overageRate = 0.04;
    double overageCharges = 0.0;
    std::wstring currency = L"USD";
};

std::wstring Utf8ToWide(const std::string& input);
std::string WideToUtf8(const std::wstring& input);

KiroUsageSnapshot ParseKiroUsageJson(const std::string& jsonText, std::wstring* errorMessage = nullptr);

std::wstring FormatKiroValue(const KiroUsageSnapshot& snap, bool hidePercent = false);
float GetKiroUsageRatio(const KiroUsageSnapshot& snap);
std::wstring BuildKiroTooltip(const KiroUsageSnapshot& snap);
