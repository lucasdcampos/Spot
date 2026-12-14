#pragma once

// Engine-internal: the frames a playback reads, written by one thread and read by the audio thread, each from its
// side and without locks, as LiveAudio and SoundStream need.

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace Spot::Detail {

class FrameRing {
public:
    // Holds that many frames of mono or stereo samples, interleaved. Called before either thread uses it.
    void Resize(std::size_t frames, std::uint32_t channels) {
        m_capacity = frames;
        m_channels = channels;
        m_samples.assign(frames * channels, 0.0f);
    }

    std::uint32_t GetChannelCount() const { return m_channels; }
    // Frames written and not read yet.
    std::size_t GetBufferedFrames() const {
        const std::uint64_t read = m_read.load(std::memory_order_acquire);
        return static_cast<std::size_t>(m_written.load(std::memory_order_acquire) - read);
    }
    // For the reader: whether every frame written was read.
    bool IsEmpty() const { return m_read.load(std::memory_order_relaxed) == m_written.load(std::memory_order_acquire); }

    // For the writer: the frames that fit now.
    std::size_t GetFreeFrames() const {
        const std::uint64_t written = m_written.load(std::memory_order_relaxed);
        return static_cast<std::size_t>(m_capacity - (written - m_read.load(std::memory_order_acquire)));
    }
    // Appends as many of the interleaved frames as fit, and returns how many.
    std::size_t Write(std::span<const float> samples) {
        const std::uint64_t written = m_written.load(std::memory_order_relaxed);
        const std::size_t frames = std::min(samples.size() / m_channels, GetFreeFrames());
        for (std::size_t frame = 0; frame < frames; ++frame) {
            const std::size_t slot = static_cast<std::size_t>((written + frame) % m_capacity);
            std::copy_n(samples.begin() + static_cast<std::ptrdiff_t>(frame * m_channels), m_channels,
                        m_samples.begin() + static_cast<std::ptrdiff_t>(slot * m_channels));
        }
        m_written.store(written + frames, std::memory_order_release);
        return frames;
    }

    // For the reader: the next frame, as left and right, a mono one in both; false, taking nothing, when it is empty.
    bool Read(std::array<float, 2>& frame) {
        const std::uint64_t read = m_read.load(std::memory_order_relaxed);
        if (read == m_written.load(std::memory_order_acquire)) {
            return false;
        }
        const std::size_t slot = static_cast<std::size_t>(read % m_capacity);
        frame[0] = m_samples[slot * m_channels];
        frame[1] = m_channels == 2 ? m_samples[slot * m_channels + 1] : frame[0];
        m_read.store(read + 1, std::memory_order_release);
        return true;
    }

private:
    std::size_t m_capacity = 0;
    std::uint32_t m_channels = 1;
    std::vector<float> m_samples;
    // Frames written and read since the start; their difference is what the ring holds.
    std::atomic<std::uint64_t> m_written = 0;
    std::atomic<std::uint64_t> m_read = 0;
};

} // namespace Spot::Detail
