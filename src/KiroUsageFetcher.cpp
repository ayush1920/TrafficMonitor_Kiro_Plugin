#include "KiroUsageFetcher.h"
#include "JsonLite.h"

#include <Windows.h>
#include <winhttp.h>
#include <shlobj.h>

#include <regex>
#include <vector>

namespace {

std::wstring GetEnvVar(const wchar_t* name) {
    DWORD size = GetEnvironmentVariableW(name, nullptr, 0);
    if (!size) return {};
    std::vector<wchar_t> buffer(size);
    DWORD length = GetEnvironmentVariableW(name, buffer.data(), size);
    return length && length < size ? std::wstring(buffer.data(), length) : L"";
}

std::wstring GetHomePath() {
    auto profile = GetEnvVar(L"USERPROFILE");
    if (!profile.empty()) return profile;
    auto home = GetEnvVar(L"HOME");
    if (!home.empty()) return home;
    wchar_t path[MAX_PATH];
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_PROFILE, nullptr, 0, path))) {
        return path;
    }
    return {};
}

// Validates a profile ARN has the expected format and extracts the region
bool ParseProfileArn(const std::string& arn, std::string& region) {
    std::regex re(R"(^arn:aws:codewhisperer:([a-z]{2}(?:-[a-z]+-\d{1,2})):\d{12}:profile/[A-Za-z0-9_-]+$)");
    std::smatch m;
    if (std::regex_match(arn, m, re)) {
        region = m[1].str();
        return true;
    }
    return false;
}

}  // namespace

KiroUsageSnapshot KiroUsageFetcher::Fetch(const KiroUsageConfig& input) const {
    auto config = input;
    KiroUsageSnapshot snapshot;

    std::wstring normalizeError;
    if (!NormalizeKiroConfig(&config, &normalizeError)) {
        snapshot.errorMessage = normalizeError;
        return snapshot;
    }

    std::wstring tokenError;
    auto tokenInfo = ReadIdeToken(&tokenError);
    if (!tokenInfo.has_value()) {
        snapshot.errorMessage = tokenError.empty() ? L"Kiro IDE token not found. Sign in to Kiro first." : tokenError;
        return snapshot;
    }

    // Resolve profile ARN
    std::wstring profileError;
    std::string profileArn = tokenInfo->profileArn;
    if (profileArn.empty()) {
        profileArn = FindProfileArn(*tokenInfo, config, &profileError);
    }
    if (profileArn.empty()) {
        snapshot.errorMessage = profileError.empty() ? L"Could not find Kiro profile ARN" : profileError;
        return snapshot;
    }

    std::string region = RegionOf(profileArn);
    if (region.empty()) region = "us-east-1";

    // Build query: GET /Get-Usage-Limits?origin=KIRO_CLI&profileArn=...&resourceType=CREDIT&isEmailRequired=true
    std::wstring path = L"/Get-Usage-Limits?origin=KIRO_CLI&resourceType=CREDIT&isEmailRequired=true&profileArn=";
    // URL-encode the ARN
    std::wstring arnWide = Utf8ToWide(profileArn);
    for (wchar_t ch : arnWide) {
        if ((ch >= L'A' && ch <= L'Z') || (ch >= L'a' && ch <= L'z') || (ch >= L'0' && ch <= L'9') ||
            ch == L'-' || ch == L'_' || ch == L'.' || ch == L'~') {
            path += ch;
        } else {
            wchar_t buf[8];
            swprintf_s(buf, L"%%%02X", static_cast<unsigned char>(ch));
            path += buf;
        }
    }

    std::wstring host = L"management." + Utf8ToWide(region) + L".kiro.dev";

    std::wstring httpError;
    auto jsonBody = HttpRequest(host, path, tokenInfo->accessToken, tokenInfo->authMethod, config, nullptr, &httpError);
    if (!jsonBody.has_value()) {
        snapshot.errorMessage = httpError;
        return snapshot;
    }

    snapshot = ParseKiroUsageJson(*jsonBody, &httpError);
    if (!snapshot.success) {
        snapshot.errorMessage = httpError;
    }
    return snapshot;
}

std::optional<KiroUsageFetcher::TokenInfo> KiroUsageFetcher::ReadIdeToken(std::wstring* errorMessage) const {
    std::wstring home = GetHomePath();
    if (home.empty()) {
        if (errorMessage) *errorMessage = L"Cannot determine home directory";
        return std::nullopt;
    }

    std::wstring tokenPath = home + L"\\.aws\\sso\\cache\\kiro-auth-token.json";
    auto content = LoadFileUtf8(tokenPath, errorMessage);
    if (!content.has_value()) return std::nullopt;

    jsonlite::Parser parser(*content);
    auto root = parser.Parse();
    if (!root.has_value()) {
        if (errorMessage) *errorMessage = L"kiro-auth-token.json parse failed";
        return std::nullopt;
    }

    TokenInfo info;

    if (auto at = root->Find("accessToken"); at != nullptr) {
        if (auto s = at->AsString(); s.has_value()) info.accessToken = std::string(*s);
    }
    if (info.accessToken.empty()) {
        if (errorMessage) *errorMessage = L"kiro-auth-token.json has no accessToken. Sign in to Kiro.";
        return std::nullopt;
    }

    if (auto am = root->Find("authMethod"); am != nullptr) {
        if (auto s = am->AsString(); s.has_value()) info.authMethod = std::string(*s);
    }
    if (auto pa = root->Find("profileArn"); pa != nullptr) {
        if (auto s = pa->AsString(); s.has_value()) {
            std::string arn(*s);
            std::string region;
            if (ParseProfileArn(arn, region)) {
                info.profileArn = arn;
            }
        }
    }
    if (auto r = root->Find("region"); r != nullptr) {
        if (auto s = r->AsString(); s.has_value()) info.region = std::string(*s);
    }
    if (auto te = root->Find("tokenEndpoint"); te != nullptr) {
        if (auto s = te->AsString(); s.has_value()) info.tokenEndpoint = std::string(*s);
    }
    if (auto ci = root->Find("clientId"); ci != nullptr) {
        if (auto s = ci->AsString(); s.has_value()) info.clientId = std::string(*s);
    }

    return info;
}

std::string KiroUsageFetcher::FindProfileArn(const TokenInfo& token, const KiroUsageConfig& config, std::wstring* errorMessage) const {
    // Try us-east-1 and eu-central-1, same order as magpie
    for (const char* region : {"us-east-1", "eu-central-1"}) {
        std::wstring host = L"management." + Utf8ToWide(region) + L".kiro.dev";
        std::string body = "{}";
        std::wstring httpErr;
        auto resp = HttpRequest(host, L"/List-Available-Profiles", token.accessToken, token.authMethod, config, &body, &httpErr);
        if (!resp.has_value()) continue;

        jsonlite::Parser parser(*resp);
        auto root = parser.Parse();
        if (!root.has_value()) continue;

        auto profiles = root->Find("profiles");
        const jsonlite::Value::Array* profileArray = profiles ? profiles->AsArray() : nullptr;
        if (!profileArray) continue;

        for (const jsonlite::Value& p : *profileArray) {
            auto arnVal = p.Find("arn");
            if (!arnVal) continue;
            auto arnStr = arnVal->AsString();
            if (!arnStr.has_value()) continue;
            std::string arn(*arnStr);
            std::string arnRegion;
            if (ParseProfileArn(arn, arnRegion)) {
                return arn;
            }
        }
    }

    if (errorMessage) *errorMessage = L"No Kiro profile found in any region. Is the token expired?";
    return {};
}

std::string KiroUsageFetcher::RegionOf(const std::string& profileArn) const {
    std::string region;
    if (ParseProfileArn(profileArn, region)) return region;
    return "us-east-1";
}

std::optional<std::string> KiroUsageFetcher::HttpRequest(
    const std::wstring& host,
    const std::wstring& path,
    const std::string& token,
    const std::string& authMethod,
    const KiroUsageConfig& config,
    const std::string* postBody,
    std::wstring* errorMessage) const {

    if (errorMessage) errorMessage->clear();

    DWORD accessType = config.proxyMode == ProxyMode::Manual ? WINHTTP_ACCESS_TYPE_NAMED_PROXY :
        config.proxyMode == ProxyMode::Direct ? WINHTTP_ACCESS_TYPE_NO_PROXY : WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY;

    LPCWSTR proxyName = (config.proxyMode == ProxyMode::Manual && !config.proxyServer.empty())
        ? config.proxyServer.c_str() : WINHTTP_NO_PROXY_NAME;

    HINTERNET session = WinHttpOpen(L"TrafficMonitor-KiroUsage/1.0", accessType, proxyName, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session) {
        if (errorMessage) *errorMessage = L"WinHttpOpen failed";
        return std::nullopt;
    }

    HINTERNET connect = nullptr;
    HINTERNET request = nullptr;
    std::optional<std::string> responseBody;

    do {
        connect = WinHttpConnect(session, host.c_str(), INTERNET_DEFAULT_HTTPS_PORT, 0);
        if (!connect) {
            if (errorMessage) *errorMessage = L"WinHttpConnect failed for " + host;
            break;
        }

        const wchar_t* verb = postBody ? L"POST" : L"GET";
        request = WinHttpOpenRequest(connect, verb, path.c_str(), nullptr,
            WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
        if (!request) {
            if (errorMessage) *errorMessage = L"WinHttpOpenRequest failed";
            break;
        }

        // Headers: Authorization + TokenType for external_idp
        std::wstring authHeader = L"Authorization: Bearer " + Utf8ToWide(token);
        WinHttpAddRequestHeaders(request, authHeader.c_str(), static_cast<DWORD>(-1L), WINHTTP_ADDREQ_FLAG_ADD);
        WinHttpAddRequestHeaders(request, L"Accept: application/json", static_cast<DWORD>(-1L), WINHTTP_ADDREQ_FLAG_ADD);

        // Send TokenType header based on authMethod
        if (authMethod == "external_idp") {
            WinHttpAddRequestHeaders(request, L"TokenType: EXTERNAL_IDP", static_cast<DWORD>(-1L), WINHTTP_ADDREQ_FLAG_ADD);
        } else if (authMethod == "IdC") {
            WinHttpAddRequestHeaders(request, L"TokenType: SSO_OIDC", static_cast<DWORD>(-1L), WINHTTP_ADDREQ_FLAG_ADD);
        }
        // social and BuilderId tokens don't need a TokenType header

        if (postBody) {
            WinHttpAddRequestHeaders(request, L"Content-Type: application/json", static_cast<DWORD>(-1L), WINHTTP_ADDREQ_FLAG_ADD);
        }

        constexpr DWORD timeout = 15000;
        WinHttpSetTimeouts(request, timeout, timeout, timeout, timeout);

        LPVOID bodyData = postBody ? const_cast<char*>(postBody->data()) : WINHTTP_NO_REQUEST_DATA;
        DWORD bodyLen = postBody ? static_cast<DWORD>(postBody->size()) : 0;

        if (!WinHttpSendRequest(request, WINHTTP_NO_ADDITIONAL_HEADERS, 0, bodyData, bodyLen, bodyLen, 0)) {
            if (errorMessage) *errorMessage = L"WinHttpSendRequest failed";
            break;
        }

        if (!WinHttpReceiveResponse(request, nullptr)) {
            if (errorMessage) *errorMessage = L"WinHttpReceiveResponse failed";
            break;
        }

        DWORD statusCode = 0;
        DWORD statusSize = sizeof(statusCode);
        WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
            WINHTTP_HEADER_NAME_BY_INDEX, &statusCode, &statusSize, WINHTTP_NO_HEADER_INDEX);

        if (statusCode != 200) {
            if (errorMessage) {
                *errorMessage = L"HTTP " + std::to_wstring(statusCode);
                if (statusCode == 401) *errorMessage += L": Token expired. Sign in to Kiro again.";
                else if (statusCode == 403) *errorMessage += L": Forbidden. Token may be invalid.";
            }
            break;
        }

        std::string body;
        for (;;) {
            DWORD available = 0;
            if (!WinHttpQueryDataAvailable(request, &available)) break;
            if (available == 0) {
                responseBody = std::move(body);
                break;
            }
            std::string chunk(available, '\0');
            DWORD downloaded = 0;
            if (!WinHttpReadData(request, chunk.data(), available, &downloaded)) break;
            chunk.resize(downloaded);
            body.append(chunk);
        }
    } while (false);

    if (request) WinHttpCloseHandle(request);
    if (connect) WinHttpCloseHandle(connect);
    WinHttpCloseHandle(session);
    return responseBody;
}

std::optional<std::string> KiroUsageFetcher::LoadFileUtf8(const std::wstring& path, std::wstring* errorMessage) const {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        if (errorMessage) *errorMessage = L"Cannot open " + path;
        return std::nullopt;
    }

    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file, &size) || size.QuadPart < 0 || size.QuadPart > 8 * 1024 * 1024) {
        CloseHandle(file);
        if (errorMessage) *errorMessage = L"File too large or unreadable: " + path;
        return std::nullopt;
    }

    std::string contents(static_cast<size_t>(size.QuadPart), '\0');
    DWORD read = 0;
    const BOOL ok = contents.empty() || ReadFile(file, contents.data(), static_cast<DWORD>(contents.size()), &read, nullptr);
    CloseHandle(file);

    if (!ok || read != contents.size()) {
        if (errorMessage) *errorMessage = L"Failed reading: " + path;
        return std::nullopt;
    }

    // Strip UTF-8 BOM if present
    if (contents.size() >= 3 && contents[0] == '\xEF' && contents[1] == '\xBB' && contents[2] == '\xBF') {
        contents.erase(0, 3);
    }

    return contents;
}
