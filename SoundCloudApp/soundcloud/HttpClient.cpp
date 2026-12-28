#include "HttpClient.hpp"
#include "../core/Logger.hpp"

namespace soundcloud {

bool HttpClient::s_GlobalInitialized = false;

void HttpClient::GlobalInit() {
    if (!s_GlobalInitialized) {
        curl_global_init(CURL_GLOBAL_DEFAULT);
        s_GlobalInitialized = true;
        core::Logger::Info("libcurl globally initialized (Windows Schannel).");
    }
}

void HttpClient::GlobalCleanup() {
    if (s_GlobalInitialized) {
        curl_global_cleanup();
        s_GlobalInitialized = false;
    }
}

HttpClient::HttpClient() {
    m_Curl = curl_easy_init();
}

HttpClient::~HttpClient() {
    if (m_Curl) {
        curl_easy_cleanup(m_Curl);
        m_Curl = nullptr;
    }
}

size_t HttpClient::WriteCallback(void* contents, size_t size, size_t nmemb, void* userp) {
    size_t totalSize = size * nmemb;
    std::vector<uint8_t>* buffer = static_cast<std::vector<uint8_t>*>(userp);
    if (!buffer) return 0;

    const uint8_t* byteContents = static_cast<const uint8_t*>(contents);
    buffer->insert(buffer->end(), byteContents, byteContents + totalSize);
    return totalSize;
}

HttpResponse HttpClient::Get(const std::string& url, long timeoutSeconds) {
    HttpResponse response;
    if (!m_Curl) {
        m_Curl = curl_easy_init();
    }
    if (!m_Curl) {
        response.errorMessage = "Failed to create CURL handle";
        return response;
    }

    curl_easy_reset(m_Curl);

    std::vector<uint8_t> bodyBuffer;

    curl_easy_setopt(m_Curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(m_Curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(m_Curl, CURLOPT_TIMEOUT, timeoutSeconds);
    curl_easy_setopt(m_Curl, CURLOPT_CONNECTTIMEOUT, 10L);
    curl_easy_setopt(m_Curl, CURLOPT_USERAGENT, "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/120.0.0.0 Safari/537.36");
    curl_easy_setopt(m_Curl, CURLOPT_WRITEFUNCTION, WriteCallback);
    curl_easy_setopt(m_Curl, CURLOPT_WRITEDATA, &bodyBuffer);
    curl_easy_setopt(m_Curl, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(m_Curl, CURLOPT_SSL_VERIFYHOST, 2L);

    struct curl_slist* headers = nullptr;
    headers = curl_slist_append(headers, "Origin: https://soundcloud.com");
    headers = curl_slist_append(headers, "Referer: https://soundcloud.com/");
    headers = curl_slist_append(headers, "Accept: */*");
    curl_easy_setopt(m_Curl, CURLOPT_HTTPHEADER, headers);

    CURLcode res = curl_easy_perform(m_Curl);
    curl_slist_free_all(headers);

    if (res != CURLE_OK) {
        response.errorMessage = curl_easy_strerror(res);
        response.success = false;
        core::Logger::Warn("HTTP GET failed: %s (%s)", url.c_str(), response.errorMessage.c_str());
        return response;
    }

    long httpCode = 0;
    curl_easy_getinfo(m_Curl, CURLINFO_RESPONSE_CODE, &httpCode);
    response.statusCode = static_cast<int>(httpCode);
    response.success = (response.statusCode >= 200 && response.statusCode < 300);
    response.data = std::move(bodyBuffer);
    response.text.assign(response.data.begin(), response.data.end());

    if (!response.success && response.errorMessage.empty()) {
        response.errorMessage = "HTTP " + std::to_string(response.statusCode);
    }

    return response;
}

}
