#include "KiroUsageCore.h"
#include "JsonLite.h"

#include <Windows.h>
#include <algorithm>
#include <cmath>
#include <ctime>
#include <iomanip>
#include <sstream>

namespace {

double ReadAmount(const jsonlite::Value* item, const char* precisionKey, const char* fallbackKey) {
    if (!item) return 0.0;
    if (auto p = item->Find(precisionKey); p != nullptr) {
        if (auto n = p->AsNumber(); n.has_value()) return *n;
    }
    if (auto f = item->Find(fallbackKey); f != nullptr) {
        if (auto n = f->AsNumber(); n.has_value()) return *n;
    }
    return 0.0;
}

std::wstring FormatNum(double val) {
    std::wostringstream ss;
    ss << std::fixed << std::setprecision(1) << val;
    std::wstring s = ss.str();
    // Add thousands separators
    auto dot = s.find(L'.');
    std::wstring intPart = s.substr(0, dot);
    std::wstring fracPart = dot != std::wstring::npos ? s.substr(dot) : L"";
    int n = static_cast<int>(intPart.length()) - 3;
    while (n > 0) {
        intPart.insert(n, L",");
        n -= 3;
    }
    return intPart + fracPart;
}

}  // namespace

std::wstring Utf8ToWide(const std::string& input) {
    if (input.empty()) return {};
    const int size = MultiByteToWideChar(CP_UTF8, 0, input.data(), static_cast<int>(input.size()), nullptr, 0);
    if (size <= 0) return {};
    std::wstring output(static_cast<size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, input.data(), static_cast<int>(input.size()), output.data(), size);
    return output;
}

std::string WideToUtf8(const std::wstring& input) {
    if (input.empty()) return {};
    const int size = WideCharToMultiByte(CP_UTF8, 0, input.data(), static_cast<int>(input.size()), nullptr, 0, nullptr, nullptr);
    if (size <= 0) return {};
    std::string output(static_cast<size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, input.data(), static_cast<int>(input.size()), output.data(), size, nullptr, nullptr);
    return output;
}

KiroUsageSnapshot ParseKiroUsageJson(const std::string& jsonText, std::wstring* errorMessage) {
    if (errorMessage) errorMessage->clear();

    KiroUsageSnapshot snap;
    jsonlite::Parser parser(jsonText);
    auto root = parser.Parse();
    if (!root.has_value()) {
        if (errorMessage) *errorMessage = L"JSON parse failed: " + Utf8ToWide(parser.Error());
        return snap;
    }

    // Subscription info
    if (auto sub = root->Find("subscriptionInfo"); sub != nullptr) {
        if (auto t = sub->Find("subscriptionTitle"); t != nullptr) {
            if (auto s = t->AsString(); s.has_value()) snap.plan = Utf8ToWide(std::string(*s));
        }
        if (auto c = sub->Find("overageCapability"); c != nullptr) {
            if (auto s = c->AsString(); s.has_value()) snap.overageCapable = (std::string(*s) == "OVERAGE_CAPABLE");
        }
    }

    // User info
    if (auto usr = root->Find("userInfo"); usr != nullptr) {
        if (auto e = usr->Find("email"); e != nullptr) {
            if (auto s = e->AsString(); s.has_value()) snap.email = Utf8ToWide(std::string(*s));
        }
    }

    // Overage configuration
    if (auto oc = root->Find("overageConfiguration"); oc != nullptr) {
        if (auto s = oc->Find("overageStatus"); s != nullptr) {
            if (auto sv = s->AsString(); sv.has_value()) snap.overageEnabled = (std::string(*sv) == "ENABLED");
        }
    }

    // Reset date
    if (auto rd = root->Find("nextDateReset"); rd != nullptr) {
        if (auto n = rd->AsNumber(); n.has_value() && *n > 0) {
            time_t epoch = static_cast<time_t>(*n);
            struct tm utc {};
            gmtime_s(&utc, &epoch);
            wchar_t buf[32];
            wcsftime(buf, sizeof(buf) / sizeof(buf[0]), L"%Y-%m-%d", &utc);
            snap.resetDate = buf;
        }
    }

    // Usage breakdown
    auto breakdowns = root->Find("usageBreakdownList");
    const jsonlite::Value::Array* breakdownArray = breakdowns ? breakdowns->AsArray() : nullptr;
    if (!breakdownArray) {
        if (errorMessage) *errorMessage = L"No usageBreakdownList in response";
        return snap;
    }

    // We read the first entry (the account's credits)
    const jsonlite::Value* first = breakdownArray->empty() ? nullptr : &(*breakdownArray)[0];
    if (first) {
        snap.usedCredits = ReadAmount(first, "currentUsageWithPrecision", "currentUsage");
        snap.limitCredits = ReadAmount(first, "usageLimitWithPrecision", "usageLimit");
        snap.overageUsed = ReadAmount(first, "currentOveragesWithPrecision", "currentOverages");
        snap.overageCap = ReadAmount(first, "overageCapWithPrecision", "overageCap");

        if (auto r = first->Find("overageRate"); r != nullptr) {
            if (auto n = r->AsNumber(); n.has_value()) snap.overageRate = *n;
        }
        if (auto c = first->Find("overageCharges"); c != nullptr) {
            if (auto n = c->AsNumber(); n.has_value()) snap.overageCharges = *n;
        }
        if (auto c = first->Find("currency"); c != nullptr) {
            if (auto s = c->AsString(); s.has_value()) snap.currency = Utf8ToWide(std::string(*s));
        }
    }

    snap.success = true;
    return snap;
}

namespace {

// Up to 2 decimals, trailing zeros dropped, never rounded to a whole number: 0.4, 80, 144.69
std::wstring FormatExact(double val) {
    std::wostringstream ss;
    ss << std::fixed << std::setprecision(2) << val;
    std::wstring s = ss.str();
    while (!s.empty() && s.back() == L'0') s.pop_back();
    if (!s.empty() && s.back() == L'.') s.pop_back();
    return s;
}

}  // namespace

KiroDisplayText FormatKiroLines(const KiroUsageSnapshot& snap, const KiroDisplayOptions& opts) {
    KiroDisplayText out;
    if (!snap.success) {
        out.line1 = L"--";
        return out;
    }

    const wchar_t* percent = opts.hidePercent ? L"" : L"%";

    double pct = snap.limitCredits > 0 ? (snap.usedCredits / snap.limitCredits) * 100.0 : 0.0;
    pct = std::clamp(pct, 0.0, 999.9);
    const double remaining = 100.0 - std::min(pct, 100.0);

    out.line1 = FormatExact(remaining) + percent;
    if (opts.showAmounts) out.line1 += L" (" + FormatExact(snap.usedCredits) + L"/" + FormatExact(snap.limitCredits) + L")";

    if (opts.showOverage && snap.overageEnabled && snap.overageCap > 0) {
        double overPct = std::clamp((snap.overageUsed / snap.overageCap) * 100.0, 0.0, 999.0);
        if (opts.overageRemaining) overPct = std::max(0.0, 100.0 - overPct);

        out.line2 = L"Ov " + FormatExact(overPct) + percent;
        if (opts.showAmounts) out.line2 += L" (" + FormatExact(snap.overageUsed) + L"/" + FormatExact(snap.overageCap) + L")";
    }
    return out;
}

std::wstring FormatKiroValue(const KiroUsageSnapshot& snap, const KiroDisplayOptions& opts) {
    const KiroDisplayText text = FormatKiroLines(snap, opts);
    return text.line2.empty() ? text.line1 : text.line1 + L"  " + text.line2;
}
float GetKiroUsageRatio(const KiroUsageSnapshot& snap) {
    if (!snap.success || snap.limitCredits <= 0) return 0.0f;
    double remaining = 1.0 - (snap.usedCredits / snap.limitCredits);
    return static_cast<float>(std::clamp(remaining, 0.0, 1.0));
}

std::wstring BuildKiroTooltip(const KiroUsageSnapshot& snap) {
    std::wostringstream ss;
    ss << L"Kiro Usage";
    if (!snap.plan.empty()) ss << L" (" << snap.plan << L")";

    if (!snap.success) {
        ss << L"\nError: " << (snap.errorMessage.empty() ? L"Waiting for data..." : snap.errorMessage);
        return ss.str();
    }

    if (!snap.email.empty()) ss << L"\nAccount: " << snap.email;

    ss << L"\nCredits: " << FormatNum(snap.usedCredits) << L" / " << FormatNum(snap.limitCredits);
    if (snap.limitCredits > 0) {
        double pct = (snap.usedCredits / snap.limitCredits) * 100.0;
        ss << L" (" << std::fixed << std::setprecision(1) << pct << L"% used)";
    }

    ss << L"\nOverages: " << (snap.overageEnabled ? L"ON" : L"OFF");
    if (snap.overageEnabled && snap.overageCap > 0) {
        ss << L" (" << FormatNum(snap.overageUsed) << L" / " << FormatNum(snap.overageCap) << L" cap)";
    }
    if (snap.overageCharges > 0) {
        ss << L"\nOverage charges: " << snap.currency << L" " << std::fixed << std::setprecision(2) << snap.overageCharges;
    }
    ss << L"\nRate: " << snap.currency << L" " << std::fixed << std::setprecision(4) << snap.overageRate << L" per credit";

    if (!snap.resetDate.empty()) ss << L"\nResets: " << snap.resetDate << L" UTC";

    return ss.str();
}
