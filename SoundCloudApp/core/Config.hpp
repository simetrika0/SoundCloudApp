#pragma once

#include <string>

namespace core {

struct AppConfig {
    std::string appName = "SoundCloud Desktop Player";
    int windowWidth = 1200;
    int windowHeight = 750;

    std::string clientId = "";
    std::string clientSecret = "";
    std::string apiBaseUrl = "https://api-v2.soundcloud.com";

    float defaultVolume = 0.15f;
    size_t lruCacheCapacity = 60;
    size_t ringBufferSizeSamples = 48000 * 2 * 10;

    bool enableDiscordRpc = true;
    std::string discordAppId = "1575491359090024568";
};

class ConfigManager {
public:
    static AppConfig& Get() {
        static AppConfig config;
        return config;
    }
};

}
