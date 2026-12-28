#pragma once

#include <string>
#include <chrono>
#include <windows.h>
#include "../core/AppState.hpp"

namespace platform {

class DiscordRpc {
public:
    static DiscordRpc& Get() {
        static DiscordRpc instance;
        return instance;
    }

    void Init(const std::string& applicationId);
    void Shutdown();

    void Update();

    void ForceUpdate();

    bool IsConnected() const { return m_Connected; }
    void SetApplicationId(const std::string& appId);
    std::string GetApplicationId() const { return m_ApplicationId; }

private:
    DiscordRpc();
    ~DiscordRpc();

    bool ConnectPipe();
    void DisconnectPipe();

    bool SendPacket(uint32_t opcode, const std::string& jsonPayload);
    bool ReadPacket(uint32_t& outOpcode, std::string& outPayload);

    void SendHandshake();
    void SendActivity();
    void ClearActivity();

    std::string m_ApplicationId;
    HANDLE m_PipeHandle = INVALID_HANDLE_VALUE;
    bool m_Connected = false;

    std::chrono::steady_clock::time_point m_LastUpdateTime{};
    std::chrono::steady_clock::time_point m_LastReconnectAttempt{};
    int64_t m_LastTrackId = -1;
    std::string m_LastPermalinkUrl;
    core::PlaybackStatus m_LastStatus = core::PlaybackStatus::Stopped;
    bool m_WasOffline = false;
    bool m_PendingSend = false;
    uint64_t m_NonceCounter = 1;
};

}
