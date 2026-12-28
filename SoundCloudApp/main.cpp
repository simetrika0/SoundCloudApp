#include <windows.h>
#include <iostream>
#include "core/Logger.hpp"
#include "core/Config.hpp"
#include "platform/Window.hpp"
#include "platform/ImGuiManager.hpp"
#include "audio/RingBuffer.hpp"
#include "audio/AudioEngine.hpp"
#include "audio/HlsDecoder.hpp"
#include "soundcloud/HttpClient.hpp"
#include "soundcloud/SoundCloudClient.hpp"
#include "ui/TextureCache.hpp"
#include "ui/UIManager.hpp"
#include "platform/DiscordRpc.hpp"
#include "platform/MediaControls.hpp"

int main(int argc, char* argv[]) {

    core::Logger::Init();
    core::Logger::Info("==================================================");
    core::Logger::Info("Starting SoundCloud Desktop Player");
    core::Logger::Info("==================================================");

    soundcloud::HttpClient::GlobalInit();

    core::AppState::Get().LoadSettings();
    core::AppState::Get().LoadLikedSongs();

    if (core::AppState::Get().IsHideConsole()) {
        HWND consoleHwnd = GetConsoleWindow();
        if (consoleHwnd) {
            ShowWindow(consoleHwnd, SW_HIDE);
        }
    }

    const auto& config = core::ConfigManager::Get();

    platform::Window window(L"SoundCloud Desktop", config.windowWidth, config.windowHeight);
    if (!window.Init()) {
        core::Logger::Error("Failed to initialize window and graphics context.");
        soundcloud::HttpClient::GlobalCleanup();
        return 1;
    }

    platform::ImGuiManager imgui;
    if (!imgui.Init(window)) {
        core::Logger::Error("Failed to initialize Dear ImGui.");
        window.Shutdown();
        soundcloud::HttpClient::GlobalCleanup();
        return 1;
    }

    audio::AudioEngine audioEngine(config.ringBufferSizeSamples);
    if (!audioEngine.Init()) {
        core::Logger::Error("Failed to initialize audio engine.");
        imgui.Shutdown();
        window.Shutdown();
        soundcloud::HttpClient::GlobalCleanup();
        return 1;
    }

    audio::HlsDecoder hlsDecoder(audioEngine.GetRingBuffer());

    soundcloud::SoundCloudClient soundCloudClient(hlsDecoder, audioEngine);

    ui::TextureCache textureCache(config.lruCacheCapacity);
    textureCache.Init();

    ui::UIManager uiManager(textureCache, audioEngine, hlsDecoder, soundCloudClient, window);

    if (core::AppState::Get().IsDiscordEnabled() && !config.discordAppId.empty()) {
        platform::DiscordRpc::Get().Init(config.discordAppId);
    }

    platform::MediaControlCallbacks mediaCallbacks;
    mediaCallbacks.onPlay = [&]() {
        if (core::AppState::Get().GetCurrentTrack().id != 0) {
            audioEngine.Play();
            core::AppState::Get().playbackStatus.store(core::PlaybackStatus::Playing);
            platform::DiscordRpc::Get().ForceUpdate();
        }
    };
    mediaCallbacks.onPause = [&]() {
        audioEngine.Pause();
        core::AppState::Get().playbackStatus.store(core::PlaybackStatus::Paused);
        platform::DiscordRpc::Get().ForceUpdate();
    };
    mediaCallbacks.onNext = [&]() {
        soundCloudClient.PlayNextTrack();
    };
    mediaCallbacks.onPrevious = [&]() {
        soundCloudClient.PlayPreviousTrack();
    };
    mediaCallbacks.onStop = [&]() {
        hlsDecoder.Stop();
        audioEngine.Stop();
        core::AppState::Get().playbackStatus.store(core::PlaybackStatus::Stopped);
        platform::DiscordRpc::Get().ForceUpdate();
    };
    platform::MediaControls::Get().Init(window.GetHwnd(), std::move(mediaCallbacks));

    core::Logger::Info("All subsystems successfully initialized. Entering main event loop.");

    soundCloudClient.SearchTracksAsync("Chillout");

    while (window.ProcessMessages()) {

        platform::DiscordRpc::Get().Update();
        platform::MediaControls::Get().Update();

        textureCache.Update();

        imgui.BeginFrame();

        uiManager.Render();

        imgui.EndFrame();
        imgui.Render();

        window.Swap();

        Sleep(1);
    }

    core::Logger::Info("Shutting down application components...");

    platform::MediaControls::Get().Shutdown();
    platform::DiscordRpc::Get().Shutdown();
    hlsDecoder.Stop();
    audioEngine.Shutdown();
    textureCache.Shutdown();
    imgui.Shutdown();
    window.Shutdown();
    soundcloud::HttpClient::GlobalCleanup();

    core::Logger::Info("SoundCloud Desktop Player exited cleanly.");
    return 0;
}
