#define MINIAUDIO_IMPLEMENTATION
#include "AudioEngine.hpp"
#include "../core/Logger.hpp"
#include <algorithm>
#include <cmath>

namespace audio {

AudioEngine::AudioEngine(size_t ringBufferCapacity)
    : m_RingBuffer(ringBufferCapacity) {}

AudioEngine::~AudioEngine() {
    Shutdown();
}

bool AudioEngine::Init() {
    ma_device_config deviceConfig = ma_device_config_init(ma_device_type_playback);
    deviceConfig.playback.format   = ma_format_f32;
    deviceConfig.playback.channels = GetChannels();
    deviceConfig.sampleRate        = GetSampleRate();
    deviceConfig.dataCallback      = MaDataCallback;
    deviceConfig.pUserData         = this;

    if (ma_device_init(nullptr, &deviceConfig, &m_Device) != MA_SUCCESS) {
        core::Logger::Error("Failed to initialize miniaudio playback device.");
        return false;
    }

    m_DeviceInitialized = true;
    core::Logger::Info("miniaudio playback device initialized (48kHz Stereo f32).");

    if (ma_device_start(&m_Device) != MA_SUCCESS) {
        core::Logger::Error("Failed to start miniaudio device.");
        return false;
    }

    return true;
}

void AudioEngine::Shutdown() {
    if (m_DeviceInitialized) {
        ma_device_stop(&m_Device);
        ma_device_uninit(&m_Device);
        m_DeviceInitialized = false;
    }
}

void AudioEngine::Play() {
    m_IsPlaying.store(true);
}

void AudioEngine::Pause() {
    m_IsPlaying.store(false);
}

void AudioEngine::Stop() {
    m_IsPlaying.store(false);
    m_RingBuffer.Clear();
}

void AudioEngine::SetVolume(float volume) {
    if (volume < 0.0f) volume = 0.0f;
    if (volume > 1.0f) volume = 1.0f;
    m_Volume.store(volume);
}

void AudioEngine::GetVisualizerData(std::array<float, kVisBands>& outBands, float& outBass, float& outPeak) const {
    for (size_t i = 0; i < kVisBands; ++i) {
        outBands[i] = m_VisBands[i].load(std::memory_order_relaxed);
    }
    outBass = m_VisBass.load(std::memory_order_relaxed);
    outPeak = m_VisPeak.load(std::memory_order_relaxed);
}

void AudioEngine::MaDataCallback(ma_device* pDevice, void* pOutput, const void* pInput, ma_uint32 frameCount) {
    AudioEngine* engine = static_cast<AudioEngine*>(pDevice->pUserData);
    if (!engine) return;

    float* out = static_cast<float*>(pOutput);
    size_t samplesNeeded = frameCount * engine->GetChannels();

    if (!engine->m_IsPlaying.load()) {
        std::fill(out, out + samplesNeeded, 0.0f);
        for (size_t b = 0; b < kVisBands; ++b) {
            float prev = engine->m_VisBands[b].load(std::memory_order_relaxed);
            engine->m_VisBands[b].store(prev * 0.85f, std::memory_order_relaxed);
        }
        engine->m_VisBass.store(engine->m_VisBass.load(std::memory_order_relaxed) * 0.85f, std::memory_order_relaxed);
        engine->m_VisPeak.store(engine->m_VisPeak.load(std::memory_order_relaxed) * 0.85f, std::memory_order_relaxed);
        return;
    }

    size_t samplesRead = engine->m_RingBuffer.Read(out, samplesNeeded);

    float vol = engine->m_Volume.load();
    size_t framesRead = samplesRead / 2;
    if (framesRead >= 32) {
        size_t n = (std::min)(framesRead, static_cast<size_t>(128));
        float sumSq = 0.0f;
        for (size_t i = 0; i < n; ++i) {
            float mono = 0.5f * (out[i * 2] + out[i * 2 + 1]);
            sumSq += mono * mono;
        }
        float rms = std::sqrt(sumSq / static_cast<float>(n));
        float volFactor = 0.45f + 0.55f * vol;
        float peakTarget = (std::min)(1.0f, rms * 2.6f * volFactor);
        float prevPeak = engine->m_VisPeak.load(std::memory_order_relaxed);
        engine->m_VisPeak.store(prevPeak * 0.65f + peakTarget * 0.35f, std::memory_order_relaxed);

        constexpr float kSampleRate = 48000.0f;
        constexpr float kTwoPi = 6.28318530718f;
        float bassSum = 0.0f;
        for (size_t b = 0; b < kVisBands; ++b) {
            float ratio = static_cast<float>(b) / static_cast<float>(kVisBands - 1);
            float freq = 55.0f * std::pow(200.0f, ratio);
            float omega = kTwoPi * freq / kSampleRate;
            float coeff = 2.0f * std::cos(omega);

            float q0 = 0.0f, q1 = 0.0f, q2 = 0.0f;
            for (size_t i = 0; i < n; ++i) {
                float mono = 0.5f * (out[i * 2] + out[i * 2 + 1]);
                q0 = coeff * q1 - q2 + mono;
                q2 = q1;
                q1 = q0;
            }
            float magSq = q1 * q1 + q2 * q2 - q1 * q2 * coeff;
            float mag = (magSq > 0.0f) ? (std::sqrt(magSq) / static_cast<float>(n)) : 0.0f;

            float boost = 3.2f + ratio * 4.5f;
            float target = (std::min)(1.0f, mag * boost * volFactor);
            float prev = engine->m_VisBands[b].load(std::memory_order_relaxed);
            float smoothed = (target > prev) ? (prev * 0.35f + target * 0.65f)
                                             : (prev * 0.80f + target * 0.20f);
            engine->m_VisBands[b].store(smoothed, std::memory_order_relaxed);
            if (b < 4) bassSum += smoothed;
        }
        engine->m_VisBass.store(bassSum * 0.25f, std::memory_order_relaxed);
    }

    for (size_t i = 0; i < samplesRead; ++i) {
        out[i] *= vol;
    }

    if (samplesRead < samplesNeeded) {
        std::fill(out + samplesRead, out + samplesNeeded, 0.0f);
    }
}

}
