#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>
#include "TextureCache.hpp"
#include "../soundcloud/HttpClient.hpp"
#include "../core/AppState.hpp"
#include "../core/Logger.hpp"

namespace ui {

TextureCache::TextureCache(size_t capacity)
    : m_Capacity(capacity) {}

TextureCache::~TextureCache() {
    Shutdown();
}

void TextureCache::Init() {
    CreatePlaceholderTexture();
    core::Logger::Info("TextureCache initialized (LRU capacity: %zu).", m_Capacity);
}

void TextureCache::Shutdown() {
    for (auto& pair : m_Cache) {
        if (pair.second.first != 0 && pair.second.first != m_PlaceholderTexture) {
            glDeleteTextures(1, &pair.second.first);
        }
    }
    m_Cache.clear();
    m_LruOrder.clear();

    if (m_PlaceholderTexture) {
        glDeleteTextures(1, &m_PlaceholderTexture);
        m_PlaceholderTexture = 0;
    }
}

void TextureCache::CreatePlaceholderTexture() {

    uint32_t placeholderPixels[4] = {
        0xFF333333, 0xFF444444,
        0xFF444444, 0xFF333333
    };

    glGenTextures(1, &m_PlaceholderTexture);
    glBindTexture(GL_TEXTURE_2D, m_PlaceholderTexture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 2, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, placeholderPixels);
    glBindTexture(GL_TEXTURE_2D, 0);
}

GLuint TextureCache::GetTexture(const std::string& url) {
    if (url.empty()) {
        return m_PlaceholderTexture;
    }

    auto it = m_Cache.find(url);
    if (it != m_Cache.end()) {

        m_LruOrder.erase(it->second.second);
        m_LruOrder.push_front(url);
        it->second.second = m_LruOrder.begin();
        return it->second.first;
    }

    {
        std::lock_guard<std::mutex> lock(m_QueueMutex);
        if (m_PendingUrls.find(url) == m_PendingUrls.end()) {
            m_PendingUrls[url] = true;

            std::thread([this, url]() {
                this->DownloadWorker(url);
            }).detach();
        }
    }

    return m_PlaceholderTexture;
}

void TextureCache::DownloadWorker(std::string url) {
    std::vector<uint8_t> imageBytes;

    if (!core::AppState::Get().TryReadOfflineArtwork(url, imageBytes)) {
        soundcloud::HttpClient client;
        auto resp = client.Get(url, 10);
        if (!resp.success || resp.data.empty()) {
            std::lock_guard<std::mutex> lock(m_QueueMutex);
            m_PendingUrls.erase(url);
            return;
        }
        imageBytes = std::move(resp.data);
    }

    int width = 0, height = 0, channels = 0;
    stbi_uc* decoded = stbi_load_from_memory(
        imageBytes.data(), (int)imageBytes.size(),
        &width, &height, &channels, 4
    );

    if (!decoded) {
        std::lock_guard<std::mutex> lock(m_QueueMutex);
        m_PendingUrls.erase(url);
        return;
    }

    DecodedImage img;
    img.url = url;
    img.width = width;
    img.height = height;
    img.pixels.assign(decoded, decoded + (width * height * 4));
    stbi_image_free(decoded);

    {
        std::lock_guard<std::mutex> lock(m_QueueMutex);
        m_DecodedImagesToUpload.push_back(std::move(img));
        m_PendingUrls.erase(url);
    }
}

void TextureCache::Update() {
    std::vector<DecodedImage> imagesToUpload;
    {
        std::lock_guard<std::mutex> lock(m_QueueMutex);
        if (!m_DecodedImagesToUpload.empty()) {
            imagesToUpload.swap(m_DecodedImagesToUpload);
        }
    }

    if (imagesToUpload.empty()) return;

    for (const auto& img : imagesToUpload) {
        if (m_Cache.size() >= m_Capacity) {
            EvictOldest();
        }

        GLuint texId = 0;
        glGenTextures(1, &texId);
        glBindTexture(GL_TEXTURE_2D, texId);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP);

        glTexImage2D(
            GL_TEXTURE_2D, 0, GL_RGBA,
            img.width, img.height, 0,
            GL_RGBA, GL_UNSIGNED_BYTE, img.pixels.data()
        );
        glBindTexture(GL_TEXTURE_2D, 0);

        m_LruOrder.push_front(img.url);
        m_Cache[img.url] = { texId, m_LruOrder.begin() };
    }
}

void TextureCache::EvictOldest() {
    if (m_LruOrder.empty()) return;

    std::string oldestUrl = m_LruOrder.back();
    m_LruOrder.pop_back();

    auto it = m_Cache.find(oldestUrl);
    if (it != m_Cache.end()) {
        if (it->second.first != 0 && it->second.first != m_PlaceholderTexture) {
            glDeleteTextures(1, &it->second.first);
        }
        m_Cache.erase(it);
    }
}

}
