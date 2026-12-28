#pragma once

#include "RingBuffer.hpp"
#include <miniaudio.h>
#include <array>
#include <memory>
#include <atomic>

namespace audio {

class AudioEngine {
public:
    AudioEngine(size_t ringBufferCapacity = 48000 * 2 * 10);
    ~AudioEngine();

    bool Init();
    void Shutdown();

    void Play();
    void Pause();
    void Stop();

    void SetVolume(float volume);
    float GetVolume() const { return m_Volume.load(); }

    RingBuffer& GetRingBuffer() { return m_RingBuffer; }

    uint32_t GetSampleRate() const { return 48000; }
    uint32_t GetChannels() const { return 2; }

    bool IsPlaying() const { return m_IsPlaying.load(); }

    static constexpr size_t kVisBands = 24;
    void GetVisualizerData(std::array<float, kVisBands>& outBands, float& outBass, float& outPeak) const;

private:
    static void MaDataCallback(ma_device* pDevice, void* pOutput, const void* pInput, ma_uint32 frameCount);

    ma_device m_Device;
    bool m_DeviceInitialized = false;
    std::atomic<bool> m_IsPlaying{ false };
    std::atomic<float> m_Volume{ 0.15f };

    std::array<std::atomic<float>, kVisBands> m_VisBands{};
    std::atomic<float> m_VisBass{ 0.0f };
    std::atomic<float> m_VisPeak{ 0.0f };

    RingBuffer m_RingBuffer;
};

}
