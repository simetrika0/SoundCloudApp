#pragma once

#include <string>
#include <vector>
#include <cstdint>
#include <curl/curl.h>

namespace soundcloud {

struct HttpResponse {
    int statusCode = 0;
    std::string text;
    std::vector<uint8_t> data;
    bool success = false;
    std::string errorMessage;
};

class HttpClient {
public:
    HttpClient();
    ~HttpClient();

    static void GlobalInit();
    static void GlobalCleanup();

    HttpResponse Get(const std::string& url, long timeoutSeconds = 15);

private:
    static size_t WriteCallback(void* contents, size_t size, size_t nmemb, void* userp);

    CURL* m_Curl = nullptr;
    static bool s_GlobalInitialized;
};

}
