#pragma once

#include <vector>
#include <mutex>
#include <algorithm>
#include <cstdint>

namespace audio {

class RingBuffer {
public:
    explicit RingBuffer(size_t capacity)
        : m_Buffer(capacity), m_Capacity(capacity), m_Head(0), m_Tail(0), m_Size(0) {}

    void Clear() {
        std::lock_guard<std::mutex> lock(m_Mutex);
        m_Head = 0;
        m_Tail = 0;
        m_Size = 0;
    }

    size_t Write(const float* data, size_t count) {
        std::lock_guard<std::mutex> lock(m_Mutex);
        size_t available = m_Capacity - m_Size;
        size_t toWrite = (std::min)(count, available);

        if (toWrite == 0) return 0;

        size_t firstPart = (std::min)(toWrite, m_Capacity - m_Tail);
        std::copy(data, data + firstPart, m_Buffer.data() + m_Tail);

        size_t secondPart = toWrite - firstPart;
        if (secondPart > 0) {
            std::copy(data + firstPart, data + toWrite, m_Buffer.data());
        }

        m_Tail = (m_Tail + toWrite) % m_Capacity;
        m_Size += toWrite;
        return toWrite;
    }

    size_t Read(float* outData, size_t count) {
        std::lock_guard<std::mutex> lock(m_Mutex);
        size_t toRead = (std::min)(count, m_Size);

        if (toRead == 0) return 0;

        size_t firstPart = (std::min)(toRead, m_Capacity - m_Head);
        std::copy(m_Buffer.data() + m_Head, m_Buffer.data() + m_Head + firstPart, outData);

        size_t secondPart = toRead - firstPart;
        if (secondPart > 0) {
            std::copy(m_Buffer.data(), m_Buffer.data() + secondPart, outData + firstPart);
        }

        m_Head = (m_Head + toRead) % m_Capacity;
        m_Size -= toRead;
        return toRead;
    }

    size_t AvailableRead() {
        std::lock_guard<std::mutex> lock(m_Mutex);
        return m_Size;
    }

    size_t AvailableWrite() {
        std::lock_guard<std::mutex> lock(m_Mutex);
        return m_Capacity - m_Size;
    }

    size_t Capacity() const {
        return m_Capacity;
    }

private:
    std::vector<float> m_Buffer;
    size_t m_Capacity;
    size_t m_Head;
    size_t m_Tail;
    size_t m_Size;
    std::mutex m_Mutex;
};

}
