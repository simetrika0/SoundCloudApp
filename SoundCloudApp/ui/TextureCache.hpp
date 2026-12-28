#pragma once

#include <string>
#include <unordered_map>
#include <list>
#include <mutex>
#include <vector>
#include <thread>
#include <atomic>
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <gl/GL.h>

namespace ui {

struct DecodedImage {
    std::string url;
    int width = 0;
    int height = 0;
    std::vector<uint8_t> pixels;
};

class TextureCache {
public:
    explicit TextureCache(size_t capacity = 50);
    ~TextureCache();

    void Init();
    void Shutdown();

    void Update();

    GLuint GetTexture(const std::string& url);

private:
    void DownloadWorker(std::string url);
    void CreatePlaceholderTexture();
    void EvictOldest();

    size_t m_Capacity;
    GLuint m_PlaceholderTexture = 0;

    std::list<std::string> m_LruOrder;
    std::unordered_map<std::string, std::pair<GLuint, std::list<std::string>::iterator>> m_Cache;

    std::mutex m_QueueMutex;
    std::unordered_map<std::string, bool> m_PendingUrls;
    std::vector<DecodedImage> m_DecodedImagesToUpload;
};

}
