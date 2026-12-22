#pragma once

#include "KiroUsageConfig.h"
#include "KiroUsageCore.h"

#include <optional>
#include <string>

class KiroUsageFetcher {
public:
    KiroUsageSnapshot Fetch(const KiroUsageConfig& config = {}) const;

private:
    struct TokenInfo {
        std::string accessToken;
        std::string authMethod;    // "external_idp", "social", "IdC"
        std::string profileArn;
        std::string region;
        std::string tokenEndpoint;
        std::string clientId;
    };

    std::optional<TokenInfo> ReadIdeToken(std::wstring* errorMessage) const;
    std::string FindProfileArn(const TokenInfo& token, const KiroUsageConfig& config, std::wstring* errorMessage) const;
    std::string RegionOf(const std::string& profileArn) const;

    std::optional<std::string> HttpRequest(
        const std::wstring& host,
        const std::wstring& path,
        const std::string& token,
        const std::string& authMethod,
        const KiroUsageConfig& config,
        const std::string* postBody,
        std::wstring* errorMessage) const;

    std::optional<std::string> LoadFileUtf8(const std::wstring& path, std::wstring* errorMessage) const;
};
