#include "HlsDecoder.hpp"
#include "../core/Logger.hpp"
#include "../core/AppState.hpp"
#include <chrono>

namespace audio {

HlsDecoder::HlsDecoder(RingBuffer& ringBuffer)
    : m_RingBuffer(ringBuffer) {}

HlsDecoder::~HlsDecoder() {
    Stop();
}

int HlsDecoder::ReadPacketFromMemory(void* opaque, uint8_t* buf, int buf_size) {
    HlsDecoder* self = static_cast<HlsDecoder*>(opaque);
    std::unique_lock<std::mutex> lock(self->m_DataMutex);
    while (self->m_MemBuffer.position >= self->m_MemBuffer.size) {
        if (self->m_StreamComplete.load() || self->m_StopRequested.load())
            return AVERROR_EOF;
        self->m_DataCv.wait_for(lock, std::chrono::milliseconds(50));
    }
    size_t available = self->m_MemBuffer.size - self->m_MemBuffer.position;
    size_t toCopy = (std::min)((size_t)buf_size, available);
    memcpy(buf, self->m_MemBuffer.data + self->m_MemBuffer.position, toCopy);
    self->m_MemBuffer.position += toCopy;
    return (int)toCopy;
}

int64_t HlsDecoder::SeekInMemory(void* opaque, int64_t offset, int whence) {
    HlsDecoder* self = static_cast<HlsDecoder*>(opaque);
    std::lock_guard<std::mutex> lock(self->m_DataMutex);
    MemoryBuffer& mem = self->m_MemBuffer;

    if (whence == AVSEEK_SIZE)
        return (int64_t)mem.size;

    int64_t newPos;
    if (whence == SEEK_SET)      newPos = offset;
    else if (whence == SEEK_CUR) newPos = (int64_t)mem.position + offset;
    else if (whence == SEEK_END) newPos = (int64_t)mem.size + offset;
    else return -1;

    if (newPos < 0 || newPos >(int64_t)mem.size) return -1;
    mem.position = (size_t)newPos;
    return newPos;
}

bool HlsDecoder::StartStreamFromMemory(const std::vector<uint8_t>& audioData, double durationSeconds) {
    Stop();

    {
        std::lock_guard<std::mutex> lock(m_DataMutex);
        m_StreamData = audioData;
        m_MemBuffer.data = m_StreamData.data();
        m_MemBuffer.size = m_StreamData.size();
        m_MemBuffer.position = 0;
    }

    m_Duration = durationSeconds;
    m_CurrentPosition.store(0.0);
    m_StopRequested.store(false);
    m_SeekRequested.store(false);
    m_StreamComplete.store(false);
    m_Finished.store(false);
    m_IsRunning.store(true);

    m_DecodeThread = std::thread(&HlsDecoder::DecodeLoop, this);
    return true;
}

void HlsDecoder::AppendChunk(const std::vector<uint8_t>& chunkData) {
    std::lock_guard<std::mutex> lock(m_DataMutex);
    size_t oldPos = m_MemBuffer.position;
    m_StreamData.insert(m_StreamData.end(), chunkData.begin(), chunkData.end());
    m_MemBuffer.data = m_StreamData.data();
    m_MemBuffer.size = m_StreamData.size();
    m_MemBuffer.position = oldPos;
    m_DataCv.notify_all();
}

void HlsDecoder::Stop() {
    m_StopRequested.store(true);
    if (m_DecodeThread.joinable()) {
        m_DecodeThread.join();
    }
    m_IsRunning.store(false);
    m_RingBuffer.Clear();
}

void HlsDecoder::Seek(double targetSeconds) {
    m_SeekTarget.store(targetSeconds);
    m_SeekRequested.store(true);
}

void HlsDecoder::DecodeLoop() {
    core::Logger::Info("FFmpeg RAM stream decoder started.");

    constexpr size_t avioBufferSize = 32768;
    uint8_t* avioBuffer = (uint8_t*)av_malloc(avioBufferSize);
    if (!avioBuffer) {
        core::Logger::Error("Failed to allocate AVIO buffer.");
        m_IsRunning.store(false);
        return;
    }

    AVIOContext* avioCtx = avio_alloc_context(
        avioBuffer, avioBufferSize, 0, this,
        ReadPacketFromMemory, nullptr, SeekInMemory
    );

    if (!avioCtx) {
        av_free(avioBuffer);
        core::Logger::Error("Failed to allocate AVIOContext.");
        m_IsRunning.store(false);
        return;
    }

    AVFormatContext* fmtCtx = avformat_alloc_context();
    AVDictionary* opts = nullptr;
    av_dict_set(&opts, "probesize", "65536", 0);
    av_dict_set(&opts, "analyzeduration", "500000", 0);
    fmtCtx->probesize = 65536;
    fmtCtx->max_analyze_duration = 500000;
    fmtCtx->pb = avioCtx;
    fmtCtx->flags |= AVFMT_FLAG_CUSTOM_IO;

    if (avformat_open_input(&fmtCtx, nullptr, nullptr, &opts) < 0) {
        av_dict_free(&opts);
        core::Logger::Error("avformat_open_input failed on memory stream.");
        av_free(avioCtx->buffer);
        avio_context_free(&avioCtx);
        m_IsRunning.store(false);
        return;
    }
    av_dict_free(&opts);

    if (avformat_find_stream_info(fmtCtx, nullptr) < 0) {
        core::Logger::Error("avformat_find_stream_info failed.");
        avformat_close_input(&fmtCtx);
        av_free(avioCtx->buffer);
        avio_context_free(&avioCtx);
        m_IsRunning.store(false);
        return;
    }

    int audioStreamIdx = av_find_best_stream(fmtCtx, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
    if (audioStreamIdx < 0) {
        core::Logger::Error("No audio stream found in memory container.");
        avformat_close_input(&fmtCtx);
        av_free(avioCtx->buffer);
        avio_context_free(&avioCtx);
        m_IsRunning.store(false);
        return;
    }

    AVStream* audioStream = fmtCtx->streams[audioStreamIdx];
    const AVCodec* codec = avcodec_find_decoder(audioStream->codecpar->codec_id);
    if (!codec) {
        core::Logger::Error("Decoder not found for audio codec.");
        avformat_close_input(&fmtCtx);
        av_free(avioCtx->buffer);
        avio_context_free(&avioCtx);
        m_IsRunning.store(false);
        return;
    }

    AVCodecContext* codecCtx = avcodec_alloc_context3(codec);
    avcodec_parameters_to_context(codecCtx, audioStream->codecpar);

    if (avcodec_open2(codecCtx, codec, nullptr) < 0) {
        core::Logger::Error("Could not open audio codec.");
        avcodec_free_context(&codecCtx);
        avformat_close_input(&fmtCtx);
        av_free(avioCtx->buffer);
        avio_context_free(&avioCtx);
        m_IsRunning.store(false);
        return;
    }

    AVChannelLayout outLayout = AV_CHANNEL_LAYOUT_STEREO;
    SwrContext* swr = nullptr;
    swr_alloc_set_opts2(
        &swr,
        &outLayout, AV_SAMPLE_FMT_FLT, 48000,
        &codecCtx->ch_layout, codecCtx->sample_fmt, codecCtx->sample_rate,
        0, nullptr
    );

    if (!swr || swr_init(swr) < 0) {
        core::Logger::Error("Failed to initialize libswresample SwrContext.");
        avcodec_free_context(&codecCtx);
        avformat_close_input(&fmtCtx);
        av_free(avioCtx->buffer);
        avio_context_free(&avioCtx);
        m_IsRunning.store(false);
        return;
    }

    AVPacket* packet = av_packet_alloc();
    AVFrame* frame = av_frame_alloc();

    int64_t startTs = (audioStream->start_time != AV_NOPTS_VALUE) ? audioStream->start_time : 0;
    double timeBaseSec = av_q2d(audioStream->time_base);
    double skipUntilSec = -1.0;

    core::AppState::Get().playbackStatus.store(core::PlaybackStatus::Playing);

    while (!m_StopRequested.load()) {

        if (m_SeekRequested.load()) {
            m_SeekRequested.store(false);
            double target = m_SeekTarget.load();
            if (target < 0.0) target = 0.0;
            int64_t targetTs = startTs + static_cast<int64_t>(target / timeBaseSec);
            if (avformat_seek_file(fmtCtx, audioStreamIdx, INT64_MIN, targetTs, targetTs, AVSEEK_FLAG_BACKWARD) < 0) {
                av_seek_frame(fmtCtx, audioStreamIdx, targetTs, AVSEEK_FLAG_BACKWARD);
            }
            avcodec_flush_buffers(codecCtx);
            m_RingBuffer.Clear();
            m_CurrentPosition.store(target);
            skipUntilSec = target;
        }

        if (skipUntilSec < 0.0 && m_RingBuffer.AvailableWrite() < 48000 * 2) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            continue;
        }

        int ret = av_read_frame(fmtCtx, packet);
        if (ret < 0) {

            if (ret == AVERROR_EOF) {
                skipUntilSec = -1.0;

                if (m_RingBuffer.AvailableRead() == 0) {
                    core::AppState::Get().playbackStatus.store(core::PlaybackStatus::Stopped);
                    m_Finished.store(true);
                    break;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
                continue;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            continue;
        }

        if (packet->stream_index == audioStreamIdx) {
            if (avcodec_send_packet(codecCtx, packet) >= 0) {
                while (avcodec_receive_frame(codecCtx, frame) >= 0) {
                    double ptsSec = m_CurrentPosition.load();
                    if (frame->pts != AV_NOPTS_VALUE) {
                        ptsSec = (frame->pts - startTs) * timeBaseSec;
                        if (ptsSec < 0.0) ptsSec = 0.0;
                    }

                    if (skipUntilSec >= 0.0) {
                        if (ptsSec + 0.02 < skipUntilSec) {
                            continue;
                        }
                        skipUntilSec = -1.0;
                    }

                    m_CurrentPosition.store(ptsSec);

                    int maxOutSamples = static_cast<int>(av_rescale_rnd(
                        swr_get_delay(swr, codecCtx->sample_rate) + frame->nb_samples,
                        48000, codecCtx->sample_rate, AV_ROUND_UP
                    ));

                    std::vector<float> resampledData(maxOutSamples * 2);
                    uint8_t* outData[1] = { reinterpret_cast<uint8_t*>(resampledData.data()) };

                    int converted = swr_convert(
                        swr, outData, maxOutSamples,
                        (const uint8_t**)frame->data, frame->nb_samples
                    );

                    if (converted > 0) {
                        m_RingBuffer.Write(resampledData.data(), converted * 2);
                        m_CurrentPosition.store(ptsSec + converted / 48000.0);
                    }
                }
            }
        }
        av_packet_unref(packet);
    }

    av_frame_free(&frame);
    av_packet_free(&packet);
    swr_free(&swr);
    avcodec_free_context(&codecCtx);
    avformat_close_input(&fmtCtx);
    av_free(avioCtx->buffer);
    avio_context_free(&avioCtx);

    m_IsRunning.store(false);
    core::Logger::Info("FFmpeg RAM stream decoder terminated.");
}

}
