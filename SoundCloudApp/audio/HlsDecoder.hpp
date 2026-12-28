#pragma once

#include "RingBuffer.hpp"
#include <string>
#include <vector>
#include <thread>
#include <atomic>
#include <mutex>
#include <condition_variable>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavformat/avio.h>
#include <libswresample/swresample.h>
#include <libavutil/opt.h>
}

namespace audio {

struct MemoryBuffer {
    const uint8_t* data = nullptr;
    size_t size = 0;
    size_t position = 0;
};

class HlsDecoder {
public:
    explicit HlsDecoder(RingBuffer& ringBuffer);
    ~HlsDecoder();

    bool StartStreamFromMemory(const std::vector<uint8_t>& audioData, double durationSeconds);

    void AppendChunk(const std::vector<uint8_t>& chunkData);

    void Stop();
    void Seek(double targetSeconds);

    bool IsDecoding() const { return m_IsRunning.load(); }
    double GetCurrentTimeSeconds() const { return m_CurrentPosition.load(); }
    double GetPlaybackPosition() {
        double pos = m_CurrentPosition.load() - double(m_RingBuffer.AvailableRead()) / (48000.0 * 2.0);
        return pos < 0.0 ? 0.0 : pos;
    }
    bool ConsumeFinished() { return m_Finished.exchange(false); }
    void MarkStreamComplete() { m_StreamComplete.store(true); m_DataCv.notify_all(); }
private:
    void DecodeLoop();

    static int ReadPacketFromMemory(void* opaque, uint8_t* buf, int buf_size);
    static int64_t SeekInMemory(void* opaque, int64_t offset, int whence);

    RingBuffer& m_RingBuffer;
    std::thread m_DecodeThread;
    std::atomic<bool> m_IsRunning{ false };
    std::atomic<bool> m_StopRequested{ false };
    std::atomic<bool> m_SeekRequested{ false };
    std::atomic<double> m_SeekTarget{ 0.0 };
    std::atomic<double> m_CurrentPosition{ 0.0 };
    double m_Duration = 0.0;
    std::atomic<bool> m_Finished{ false };
    std::atomic<bool> m_StreamComplete{ false };
    std::condition_variable m_DataCv;
    std::vector<uint8_t> m_StreamData;
    std::mutex m_DataMutex;
    MemoryBuffer m_MemBuffer;
};

}
