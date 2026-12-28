#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <functional>
#include <memory>

namespace platform {

struct MediaControlCallbacks {
    std::function<void()> onPlay;
    std::function<void()> onPause;
    std::function<void()> onNext;
    std::function<void()> onPrevious;
    std::function<void()> onStop;
};

class MediaControls {
public:
    static MediaControls& Get() {
        static MediaControls instance;
        return instance;
    }

    bool Init(HWND hwnd, MediaControlCallbacks callbacks);
    void Update();
    void Shutdown();

private:
    MediaControls();
    ~MediaControls();
    MediaControls(const MediaControls&) = delete;
    MediaControls& operator=(const MediaControls&) = delete;

    struct Impl;
    std::unique_ptr<Impl> m_Impl;
};

}
