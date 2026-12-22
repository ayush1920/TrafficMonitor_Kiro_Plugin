#include "KiroUsageConfig.h"
#include "KiroUsageCore.h"

#include <Windows.h>

#include <cmath>
#include <iostream>
#include <string>

static int s_pass = 0;
static int s_fail = 0;

#define CHECK(cond, msg) do { \
    if (cond) { ++s_pass; } \
    else { ++s_fail; std::wcerr << L"FAIL: " << (msg) << L" at line " << __LINE__ << std::endl; } \
} while(0)

void TestParseBasicUsage() {
    const char* json = R"({
        "subscriptionInfo": {"subscriptionTitle": "KIRO PRO+", "overageCapability": "OVERAGE_CAPABLE"},
        "userInfo": {"email": "test@example.com"},
        "overageConfiguration": {"overageStatus": "ENABLED"},
        "nextDateReset": 1798761600.0,
        "usageBreakdownList": [{
            "currentUsageWithPrecision": 150.5,
            "usageLimitWithPrecision": 2000.0,
            "currentOveragesWithPrecision": 0.0,
            "overageCapWithPrecision": 5000.0,
            "overageRate": 0.04,
            "overageCharges": 0.0,
            "currency": "USD",
            "displayName": "Credit",
            "displayNamePlural": "Credits",
            "resourceType": "CREDIT"
        }]
    })";

    auto snap = ParseKiroUsageJson(json);
    CHECK(snap.success, L"parse should succeed");
    CHECK(snap.plan == L"KIRO PRO+", L"plan should be KIRO PRO+");
    CHECK(snap.email == L"test@example.com", L"email should match");
    CHECK(snap.overageEnabled, L"overage should be enabled");
    CHECK(snap.overageCapable, L"overage capable");
    CHECK(std::abs(snap.usedCredits - 150.5) < 0.01, L"used credits");
    CHECK(std::abs(snap.limitCredits - 2000.0) < 0.01, L"limit credits");
    CHECK(std::abs(snap.overageCap - 5000.0) < 0.01, L"overage cap");
    CHECK(std::abs(snap.overageRate - 0.04) < 0.001, L"overage rate");
    CHECK(snap.currency == L"USD", L"currency");
    CHECK(!snap.resetDate.empty(), L"reset date should be set");
}

void TestFormatValue() {
    KiroUsageSnapshot snap;
    snap.success = true;
    snap.usedCredits = 150.0;
    snap.limitCredits = 2000.0;

    auto val = FormatKiroValue(snap);
    CHECK(val.find(L"92.5%") != std::wstring::npos, L"should show 92.5% remaining");

    snap.overageEnabled = true;
    snap.overageCap = 5000.0;
    snap.overageUsed = 250.0;
    val = FormatKiroValue(snap);
    CHECK(val.find(L"Ov:5%") != std::wstring::npos, L"overage 250/5000 should show Ov:5%");

    snap.overageUsed = 20.0;
    CHECK(FormatKiroLines(snap).line2 == L"Ov:0.4%", L"fractions are kept: 20/5000 is 0.4%");

    KiroDisplayOptions amounts;
    amounts.showAmounts = true;
    snap.usedCredits = 400.0;
    snap.overageUsed = 0.0;
    const auto lines = FormatKiroLines(snap, amounts);
    CHECK(lines.line1 == L"80% (400/2000)", L"amounts shown next to percent");
    CHECK(lines.line2 == L"Ov:0% (0/5000)", L"overage amounts shown");

    KiroDisplayOptions down;
    down.overageRemaining = true;
    CHECK(FormatKiroLines(snap, down).line2 == L"Ov:100%", L"overage remaining counts down");
}

void TestFormatValueNoSuccess() {
    KiroUsageSnapshot snap;
    snap.success = false;
    CHECK(FormatKiroValue(snap) == L"--", L"should show -- when not success");
}

void TestUsageRatio() {
    KiroUsageSnapshot snap;
    snap.success = true;
    snap.usedCredits = 500.0;
    snap.limitCredits = 1000.0;
    float ratio = GetKiroUsageRatio(snap);
    CHECK(std::abs(ratio - 0.5f) < 0.01f, L"ratio should be 0.5 for 50% remaining");
}

void TestTooltip() {
    KiroUsageSnapshot snap;
    snap.success = true;
    snap.plan = L"KIRO PRO+";
    snap.email = L"test@example.com";
    snap.usedCredits = 100.0;
    snap.limitCredits = 2000.0;
    snap.overageEnabled = true;
    snap.overageCap = 5000.0;
    snap.overageUsed = 0.0;
    snap.overageRate = 0.04;
    snap.currency = L"USD";
    snap.resetDate = L"2027-01-01";

    auto tip = BuildKiroTooltip(snap);
    CHECK(tip.find(L"KIRO PRO+") != std::wstring::npos, L"tooltip should contain plan");
    CHECK(tip.find(L"test@example.com") != std::wstring::npos, L"tooltip should contain email");
    CHECK(tip.find(L"100.0") != std::wstring::npos, L"tooltip should contain used");
    CHECK(tip.find(L"2,000.0") != std::wstring::npos, L"tooltip should contain limit");
    CHECK(tip.find(L"Overages: ON") != std::wstring::npos, L"tooltip should show overage ON");
    CHECK(tip.find(L"2027-01-01") != std::wstring::npos, L"tooltip should contain reset date");
}

void TestParseEmpty() {
    std::wstring err;
    auto snap = ParseKiroUsageJson("{}", &err);
    CHECK(!snap.success, L"empty JSON should fail");
}

void TestParseMalformed() {
    std::wstring err;
    auto snap = ParseKiroUsageJson("not json", &err);
    CHECK(!snap.success, L"malformed should fail");
    CHECK(!err.empty(), L"error should be set");
}

void TestConfigShowIconRoundTrip() {
    wchar_t dir[MAX_PATH];
    GetTempPathW(MAX_PATH, dir);
    const std::wstring path = std::wstring(dir) + L"KiroUsageTests_" + std::to_wstring(GetCurrentProcessId()) + L".ini";

    KiroUsageConfig config;
    CHECK(config.showIcon, L"icon is on by default");

    config.showIcon = false;
    config.refreshInterval = 90;
    std::wstring error;
    CHECK(SaveKiroConfig(config, &error, path), L"save should succeed");

    KiroUsageConfig loaded = LoadKiroConfig(path);
    CHECK(!loaded.showIcon, L"show_icon=0 should load as off");
    CHECK(loaded.refreshInterval == 90, L"refresh interval round trip");

    config.showIcon = true;
    CHECK(SaveKiroConfig(config, &error, path), L"second save should succeed");
    CHECK(LoadKiroConfig(path).showIcon, L"show_icon=1 should load as on");

    DeleteFileW(path.c_str());
    CHECK(LoadKiroConfig(path).showIcon, L"missing file should leave the icon on");
}
int main() {
    TestParseBasicUsage();
    TestFormatValue();
    TestFormatValueNoSuccess();
    TestUsageRatio();
    TestTooltip();
    TestParseEmpty();
    TestParseMalformed();
    TestConfigShowIconRoundTrip();

    std::wcout << s_pass << L" passed, " << s_fail << L" failed" << std::endl;
    return s_fail > 0 ? 1 : 0;
}
