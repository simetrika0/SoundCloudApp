#include "DiscordRpc.hpp"
#include "../core/Logger.hpp"
#include <nlohmann/json.hpp>
#include <ctime>

using json = nlohmann::json;

namespace platform {

DiscordRpc::DiscordRpc() = default;

DiscordRpc::~DiscordRpc() {
    Shutdown();
}

void DiscordRpc::Init(const std::string& applicationId) {
    m_ApplicationId = applicationId;
    m_LastTrackId = -1;
    m_LastStatus = core::PlaybackStatus::Stopped;
    m_LastUpdateTime = {};
    m_LastReconnectAttempt = {};

    if (m_ApplicationId.empty()) {
        core::Logger::Warn("Discord RPC: Application ID is empty. Rich Presence disabled.");
        return;
    }

    if (ConnectPipe()) {
        SendHandshake();
    }
}

void DiscordRpc::Shutdown() {
    if (m_Connected) {
        ClearActivity();
        DisconnectPipe();
    }
    m_LastTrackId = -1;
    m_LastStatus = core::PlaybackStatus::Stopped;
}

void DiscordRpc::SetApplicationId(const std::string& appId) {
    if (m_ApplicationId != appId || !m_Connected) {
        Shutdown();
        Init(appId);
    }
}

bool DiscordRpc::ConnectPipe() {
    if (m_PipeHandle != INVALID_HANDLE_VALUE) {
        CloseHandle(m_PipeHandle);
        m_PipeHandle = INVALID_HANDLE_VALUE;
    }

    m_Connected = false;

    for (int i = 0; i < 10; ++i) {
        std::wstring pipePath = L"\\\\.\\pipe\\discord-ipc-" + std::to_wstring(i);
        m_PipeHandle = CreateFileW(
            pipePath.c_str(),
            GENERIC_READ | GENERIC_WRITE,
            0,
            nullptr,
            OPEN_EXISTING,
            0,
            nullptr
        );

        if (m_PipeHandle == INVALID_HANDLE_VALUE && GetLastError() == ERROR_PIPE_BUSY) {
            if (WaitNamedPipeW(pipePath.c_str(), 250)) {
                m_PipeHandle = CreateFileW(
                    pipePath.c_str(),
                    GENERIC_READ | GENERIC_WRITE,
                    0,
                    nullptr,
                    OPEN_EXISTING,
                    0,
                    nullptr
                );
            }
        }

        if (m_PipeHandle != INVALID_HANDLE_VALUE) {
            core::Logger::Info("Connected to Discord Named Pipe: %ls", pipePath.c_str());
            m_Connected = true;
            return true;
        }
    }

    return false;
}

void DiscordRpc::DisconnectPipe() {
    if (m_PipeHandle != INVALID_HANDLE_VALUE) {
        CloseHandle(m_PipeHandle);
        m_PipeHandle = INVALID_HANDLE_VALUE;
    }
    m_Connected = false;
}

bool DiscordRpc::SendPacket(uint32_t opcode, const std::string& jsonPayload) {
    if (m_PipeHandle == INVALID_HANDLE_VALUE) return false;

    uint32_t length = static_cast<uint32_t>(jsonPayload.size());
    std::vector<uint8_t> buffer(8 + length);

    buffer[0] = static_cast<uint8_t>(opcode & 0xFF);
    buffer[1] = static_cast<uint8_t>((opcode >> 8) & 0xFF);
    buffer[2] = static_cast<uint8_t>((opcode >> 16) & 0xFF);
    buffer[3] = static_cast<uint8_t>((opcode >> 24) & 0xFF);

    buffer[4] = static_cast<uint8_t>(length & 0xFF);
    buffer[5] = static_cast<uint8_t>((length >> 8) & 0xFF);
    buffer[6] = static_cast<uint8_t>((length >> 16) & 0xFF);
    buffer[7] = static_cast<uint8_t>((length >> 24) & 0xFF);

    std::memcpy(buffer.data() + 8, jsonPayload.data(), length);

    DWORD bytesWritten = 0;
    BOOL res = WriteFile(m_PipeHandle, buffer.data(), static_cast<DWORD>(buffer.size()), &bytesWritten, nullptr);

    if (!res || bytesWritten != buffer.size()) {
        core::Logger::Warn("Failed to send packet to Discord pipe (Error: %lu). Disconnecting.", GetLastError());
        DisconnectPipe();
        return false;
    }

    return true;
}

bool DiscordRpc::ReadPacket(uint32_t& outOpcode, std::string& outPayload) {
    if (m_PipeHandle == INVALID_HANDLE_VALUE) return false;

    DWORD bytesAvail = 0;
    if (!PeekNamedPipe(m_PipeHandle, nullptr, 0, nullptr, &bytesAvail, nullptr)) {
        DWORD err = GetLastError();
        if (err == ERROR_BROKEN_PIPE || err == ERROR_PIPE_NOT_CONNECTED || err == ERROR_INVALID_HANDLE) {
            core::Logger::Warn("Discord pipe disconnected (Error: %lu).", err);
            DisconnectPipe();
        }
        return false;
    }
    if (bytesAvail < 8) {
        return false;
    }

    uint8_t header[8];
    DWORD bytesRead = 0;
    if (!ReadFile(m_PipeHandle, header, 8, &bytesRead, nullptr) || bytesRead < 8) {
        return false;
    }

    outOpcode = header[0] | (header[1] << 8) | (header[2] << 16) | (header[3] << 24);
    uint32_t length = header[4] | (header[5] << 8) | (header[6] << 16) | (header[7] << 24);

    if (length > 0) {
        std::vector<char> buf(length);
        DWORD readData = 0;
        if (ReadFile(m_PipeHandle, buf.data(), length, &readData, nullptr)) {
            outPayload.assign(buf.data(), readData);
        }
    } else {
        outPayload.clear();
    }

    return true;
}

void DiscordRpc::SendHandshake() {
    json handshake = {
        {"v", 1},
        {"client_id", m_ApplicationId}
    };
    SendPacket(0, handshake.dump());

    Sleep(50);
    uint32_t op = 0;
    std::string resp;
    if (ReadPacket(op, resp)) {
        try {
            json j = json::parse(resp);
            if (j.contains("evt") && j["evt"] == "READY") {
                core::Logger::Info("Discord RPC Handshake successful (User: %s)",
                    j.value("data", json::object()).value("user", json::object()).value("username", "Unknown").c_str());
            } else if (j.contains("code") && j.value("code", 0) == 4000) {
                core::Logger::Warn("Discord RPC: Invalid Client ID (%s). Please set a valid Application ID in Config.hpp.", m_ApplicationId.c_str());
            }
        } catch (...) {}
    }
}

void DiscordRpc::ForceUpdate() {
    if (!core::AppState::Get().IsDiscordEnabled()) return;
    if (!m_Connected) {
        if (m_ApplicationId.empty()) return;
        if (ConnectPipe()) {
            SendHandshake();
        }
    }
    if (m_Connected) {
        auto currentTrack = core::AppState::Get().GetCurrentTrack();
        auto currentStatus = core::AppState::Get().playbackStatus.load();
        m_LastTrackId = currentTrack.id;
        m_LastStatus = currentStatus;
        m_LastUpdateTime = std::chrono::steady_clock::now();
        SendActivity();
    }
}

void DiscordRpc::Update() {
    if (!core::AppState::Get().IsDiscordEnabled()) return;
    auto now = std::chrono::steady_clock::now();

    if (!m_Connected) {
        auto reElapsed = std::chrono::duration_cast<std::chrono::seconds>(now - m_LastReconnectAttempt).count();
        if (reElapsed >= 3 && !m_ApplicationId.empty()) {
            m_LastReconnectAttempt = now;
            if (ConnectPipe()) {
                SendHandshake();
                if (m_Connected) {
                    m_LastTrackId = -1;
                }
            }
        }
        return;
    }

    uint32_t inOp = 0;
    std::string inPayload;
    while (ReadPacket(inOp, inPayload)) {
        if (!inPayload.empty()) {
            try {
                json resp = json::parse(inPayload, nullptr, false);
                if (resp.is_object()) {
                    if (resp.contains("evt") && !resp["evt"].is_null() && resp["evt"] == "ERROR") {
                        core::Logger::Error("Discord RPC error: %s", inPayload.c_str());
                    }
                }
            } catch (...) {}
        }
    }

    auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - m_LastUpdateTime).count();
    auto currentTrack = core::AppState::Get().GetCurrentTrack();
    auto currentStatus = core::AppState::Get().playbackStatus.load();
    bool nowOffline = core::AppState::Get().isOffline.load();
    bool cameOnline = (m_WasOffline && !nowOffline);
    m_WasOffline = nowOffline;

    if (currentStatus == core::PlaybackStatus::Buffering) {
        return;
    }

    bool trackChanged = (currentTrack.id != m_LastTrackId);
    bool statusChanged = (currentStatus != m_LastStatus);
    bool permalinkChanged = (currentTrack.permalinkUrl != m_LastPermalinkUrl);

    if (trackChanged || statusChanged || permalinkChanged || cameOnline) {
        m_LastTrackId = currentTrack.id;
        m_LastStatus = currentStatus;
        m_LastPermalinkUrl = currentTrack.permalinkUrl;
        m_PendingSend = true;
    }

    if ((m_PendingSend && elapsed >= 5000) || elapsed >= 30000) {
        m_PendingSend = false;
        m_LastUpdateTime = now;
        SendActivity();
    }
}

void DiscordRpc::SendActivity() {
    if (!m_Connected) return;

    auto track = core::AppState::Get().GetCurrentTrack();
    auto status = core::AppState::Get().playbackStatus.load();
    double currentPos = core::AppState::Get().currentPositionSeconds.load();
    double duration = core::AppState::Get().durationSeconds.load();

    json activity = json::object();

    if (track.id == 0 || status == core::PlaybackStatus::Stopped) {

        activity["type"] = 2;
        activity["details"] = "Browsing Tracks";
        activity["state"] = "Idling";
        activity["assets"] = {
            {"large_image", "small_logo"},
            {"large_text", "SoundCloud Desktop Player"}
        };
    } else {
        std::string details = track.title.empty() ? std::string("SoundCloud Track") : track.title;
        std::string state = "by " + (track.artist.empty() ? std::string("Unknown Artist") : track.artist);

        if (details.length() < 2) details += " ";
        if (details.length() > 127) details = details.substr(0, 124) + "...";
        if (state.length() > 127) state = state.substr(0, 124) + "...";

        activity["type"] = 2;
        activity["details"] = details;
        activity["state"] = state;

        json buttons = json::array();
        if (!track.permalinkUrl.empty() && track.permalinkUrl.rfind("http", 0) == 0) {
            buttons.push_back({
                { "label", "Listen" },
                { "url", track.permalinkUrl }
            });
        }
        buttons.push_back({
            { "label", "Download SoundCloudApp" },
            { "url", "https://github.com/simetrika0/SoundCloudApp" }
        });
        activity["buttons"] = buttons;

        std::string artwork = (!track.artworkUrl.empty() && track.artworkUrl.rfind("http", 0) == 0)
            ? track.artworkUrl
            : std::string("small_logo");

        if (status == core::PlaybackStatus::Playing) {
            int64_t unixNow = static_cast<int64_t>(std::time(nullptr));
            if (currentPos < 0.0) currentPos = 0.0;
            int64_t startTs = unixNow - static_cast<int64_t>(currentPos);
            json ts = {{"start", startTs}};
            if (duration > 0.0) {
                ts["end"] = startTs + static_cast<int64_t>(duration);
            }
            activity["timestamps"] = ts;

            activity["assets"] = {
                {"large_image", artwork},
                {"large_text", "SoundCloud"},
                {"small_image", "https://img.icons8.com/color/48/play--v1.png"},
                {"small_text", "Playing"}
            };
        } else if (status == core::PlaybackStatus::Paused) {

            activity["state"] = state + " (Paused)";
            activity["assets"] = {
                {"large_image", artwork},
                {"large_text", "SoundCloud"},
                {"small_image", "https://img.icons8.com/color/48/pause--v1.png"},
                {"small_text", "Paused"}
            };
        } else if (status == core::PlaybackStatus::Buffering) {
            activity["state"] = state + " (Buffering...)";
            activity["assets"] = {
                {"large_image", artwork},
                {"large_text", "SoundCloud"}
            };
        }
    }

    json frame = {
        {"cmd", "SET_ACTIVITY"},
        {"args", {
            {"pid", static_cast<int>(GetCurrentProcessId())},
            {"activity", activity}
        }},
        {"nonce", std::to_string(m_NonceCounter++)}
    };
    std::string payload = frame.dump(-1, ' ', false, json::error_handler_t::replace);
    SendPacket(1, payload);
}

void DiscordRpc::ClearActivity() {
    if (!m_Connected) return;

    json frame = {
        {"cmd", "SET_ACTIVITY"},
        {"args", {
            {"pid", static_cast<int>(GetCurrentProcessId())},
            {"activity", nullptr}
        }},
        {"nonce", std::to_string(m_NonceCounter++)}
    };

    SendPacket(1, frame.dump());
}

}
