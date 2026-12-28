#include "MediaControls.hpp"
#include "../core/AppState.hpp"
#include "../core/Logger.hpp"

#include <roapi.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Media.h>
#include <winrt/Windows.Storage.Streams.h>
#include <SystemMediaTransportControlsInterop.h>

#include <chrono>
#include <mutex>
#include <string>
#include <vector>

namespace winrt_media   = winrt::Windows::Media;
namespace winrt_streams = winrt::Windows::Storage::Streams;
namespace winrt_found   = winrt::Windows::Foundation;

namespace platform {

enum class MediaCommand {
    Play,
    Pause,
    Next,
    Previous,
    Stop
};

struct MediaControls::Impl {
    bool initialized = false;
    MediaControlCallbacks callbacks;

    winrt_media::SystemMediaTransportControls smtc{ nullptr };
    winrt::event_token buttonToken{};

    std::mutex cmdMutex;
    std::vector<MediaCommand> pendingCommands;

    int64_t lastTrackId = -1;
    core::PlaybackStatus lastStatus = core::PlaybackStatus::Stopped;
    std::chrono::steady_clock::time_point lastTimelineUpdate = std::chrono::steady_clock::now();
};

MediaControls::MediaControls() : m_Impl(std::make_unique<Impl>()) {}
MediaControls::~MediaControls() { Shutdown(); }

bool MediaControls::Init(HWND hwnd, MediaControlCallbacks callbacks) {
    if (m_Impl->initialized) return true;
    m_Impl->callbacks = std::move(callbacks);

    try {

        HRESULT roHr = ::RoInitialize(RO_INIT_SINGLETHREADED);
        if (roHr == RPC_E_CHANGED_MODE) {
            roHr = ::RoInitialize(RO_INIT_MULTITHREADED);
        }
        if (FAILED(roHr) && roHr != S_FALSE) {
            core::Logger::Warn("RoInitialize returned 0x%08X", static_cast<unsigned int>(roHr));
        }

        auto interop = winrt::try_get_activation_factory<
            winrt_media::SystemMediaTransportControls,
            ISystemMediaTransportControlsInterop>();

        if (!interop) {
            core::Logger::Error("Failed to get ISystemMediaTransportControlsInterop activation factory.");
            return false;
        }

        winrt_media::SystemMediaTransportControls smtc{ nullptr };
        HRESULT hr = interop->GetForWindow(
            hwnd,
            winrt::guid_of<winrt_media::SystemMediaTransportControls>(),
            winrt::put_abi(smtc)
        );
        if (FAILED(hr) || !smtc) {
            core::Logger::Error("ISystemMediaTransportControlsInterop::GetForWindow failed: 0x%08X",
                                static_cast<unsigned int>(hr));
            return false;
        }

        smtc.IsEnabled(true);
        smtc.IsPlayEnabled(true);
        smtc.IsPauseEnabled(true);
        smtc.IsNextEnabled(true);
        smtc.IsPreviousEnabled(true);
        smtc.IsStopEnabled(true);
        smtc.PlaybackStatus(winrt_media::MediaPlaybackStatus::Closed);

        m_Impl->buttonToken = smtc.ButtonPressed(
            [this](winrt_media::SystemMediaTransportControls const&,
                   winrt_media::SystemMediaTransportControlsButtonPressedEventArgs const& args) {
                MediaCommand cmd;
                switch (args.Button()) {
                case winrt_media::SystemMediaTransportControlsButton::Play:
                    cmd = MediaCommand::Play;
                    break;
                case winrt_media::SystemMediaTransportControlsButton::Pause:
                    cmd = MediaCommand::Pause;
                    break;
                case winrt_media::SystemMediaTransportControlsButton::Next:
                    cmd = MediaCommand::Next;
                    break;
                case winrt_media::SystemMediaTransportControlsButton::Previous:
                    cmd = MediaCommand::Previous;
                    break;
                case winrt_media::SystemMediaTransportControlsButton::Stop:
                    cmd = MediaCommand::Stop;
                    break;
                default:
                    return;
                }

                std::lock_guard<std::mutex> lock(m_Impl->cmdMutex);
                m_Impl->pendingCommands.push_back(cmd);
            }
        );

        m_Impl->smtc = std::move(smtc);
        m_Impl->initialized = true;
        core::Logger::Info("Windows SMTC (System Media Transport Controls) initialized.");
        return true;
    } catch (const winrt::hresult_error& ex) {
        core::Logger::Error("Failed to initialize Windows SMTC: 0x%08X (%ls)",
                            ex.code().value, ex.message().c_str());
        return false;
    } catch (const std::exception& ex) {
        core::Logger::Error("Failed to initialize Windows SMTC: %s", ex.what());
        return false;
    }
}

void MediaControls::Update() {
    if (!m_Impl->initialized || !m_Impl->smtc) return;

    std::vector<MediaCommand> cmds;
    {
        std::lock_guard<std::mutex> lock(m_Impl->cmdMutex);
        if (!m_Impl->pendingCommands.empty()) {
            cmds.swap(m_Impl->pendingCommands);
        }
    }

    for (MediaCommand cmd : cmds) {
        switch (cmd) {
        case MediaCommand::Play:
            if (m_Impl->callbacks.onPlay) m_Impl->callbacks.onPlay();
            break;
        case MediaCommand::Pause:
            if (m_Impl->callbacks.onPause) m_Impl->callbacks.onPause();
            break;
        case MediaCommand::Next:
            if (m_Impl->callbacks.onNext) m_Impl->callbacks.onNext();
            break;
        case MediaCommand::Previous:
            if (m_Impl->callbacks.onPrevious) m_Impl->callbacks.onPrevious();
            break;
        case MediaCommand::Stop:
            if (m_Impl->callbacks.onStop) m_Impl->callbacks.onStop();
            break;
        }
    }

    auto& appState = core::AppState::Get();
    core::PlaybackStatus curStatus = appState.playbackStatus.load();
    core::TrackInfo curTrack       = appState.GetCurrentTrack();

    try {

        if (curStatus != m_Impl->lastStatus) {
            m_Impl->lastStatus = curStatus;
            switch (curStatus) {
            case core::PlaybackStatus::Playing:
                m_Impl->smtc.PlaybackStatus(winrt_media::MediaPlaybackStatus::Playing);
                break;
            case core::PlaybackStatus::Paused:
                m_Impl->smtc.PlaybackStatus(winrt_media::MediaPlaybackStatus::Paused);
                break;
            case core::PlaybackStatus::Buffering:
                m_Impl->smtc.PlaybackStatus(winrt_media::MediaPlaybackStatus::Changing);
                break;
            case core::PlaybackStatus::Stopped:
            case core::PlaybackStatus::Error:
            default:
                m_Impl->smtc.PlaybackStatus(winrt_media::MediaPlaybackStatus::Stopped);
                break;
            }
        }

        if (curTrack.id != 0 && curTrack.id != m_Impl->lastTrackId) {
            m_Impl->lastTrackId = curTrack.id;

            auto updater = m_Impl->smtc.DisplayUpdater();
            updater.Type(winrt_media::MediaPlaybackType::Music);

            auto music = updater.MusicProperties();
            music.Title(winrt::to_hstring(curTrack.title));
            music.Artist(winrt::to_hstring(curTrack.artist));

            if (!curTrack.artworkUrl.empty() && curTrack.artworkUrl.rfind("http", 0) == 0) {
                std::string artUrl = curTrack.artworkUrl;
                size_t pos = artUrl.find("-large.");
                if (pos != std::string::npos) {
                    artUrl.replace(pos, 7, "-t500x500.");
                }
                try {
                    winrt_found::Uri uri(winrt::to_hstring(artUrl));
                    updater.Thumbnail(winrt_streams::RandomAccessStreamReference::CreateFromUri(uri));
                } catch (...) {
                    updater.Thumbnail(nullptr);
                }
            } else {
                updater.Thumbnail(nullptr);
            }

            updater.Update();
        }

        if (curTrack.id != 0) {
            auto now = std::chrono::steady_clock::now();
            if (std::chrono::duration_cast<std::chrono::milliseconds>(now - m_Impl->lastTimelineUpdate).count() >= 1000) {
                m_Impl->lastTimelineUpdate = now;

                double posSec = appState.currentPositionSeconds.load();
                double durSec = appState.durationSeconds.load();
                if (durSec > 0.0) {
                    using namespace std::chrono;
                    winrt_media::SystemMediaTransportControlsTimelineProperties timeline;
                    timeline.StartTime(seconds(0));
                    timeline.MinSeekTime(seconds(0));
                    timeline.Position(duration_cast<winrt_found::TimeSpan>(duration<double>(posSec)));
                    timeline.MaxSeekTime(duration_cast<winrt_found::TimeSpan>(duration<double>(durSec)));
                    timeline.EndTime(duration_cast<winrt_found::TimeSpan>(duration<double>(durSec)));
                    m_Impl->smtc.UpdateTimelineProperties(timeline);
                }
            }
        }
    } catch (const winrt::hresult_error&) {

    }
}

void MediaControls::Shutdown() {
    if (!m_Impl->initialized) return;

    try {
        if (m_Impl->smtc) {
            m_Impl->smtc.ButtonPressed(m_Impl->buttonToken);
            m_Impl->smtc.IsEnabled(false);
            m_Impl->smtc = nullptr;
        }
    } catch (...) {
    }

    m_Impl->initialized = false;
}

}
