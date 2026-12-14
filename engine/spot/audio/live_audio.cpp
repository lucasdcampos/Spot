#include "spot/audio/live_audio.h"

#include <algorithm>

namespace Spot {

namespace {

// Per frame while nothing comes: the last sample falls to a thousandth in about 7 milliseconds at 48 kHz, too fast to
// be heard as a tail and slow enough not to click.
constexpr float SilenceDecay = 0.98f;

} // namespace

LiveAudio::LiveAudio(std::uint32_t sampleRate, std::uint32_t channelCount, float bufferSeconds)
    : m_sampleRate(std::max(sampleRate, 1u)) {
    const auto frames = static_cast<std::size_t>(std::max(bufferSeconds, 0.0f) * static_cast<float>(m_sampleRate));
    m_frames.Resize(std::max<std::size_t>(frames, 256), std::clamp(channelCount, 1u, 2u));
}

std::size_t LiveAudio::Write(std::span<const float> samples) {
    return IsClosed() ? 0 : m_frames.Write(samples) * m_frames.GetChannelCount();
}

void LiveAudio::Close() {
    m_closed.store(true, std::memory_order_release);
}

bool LiveAudio::ReadFrame(std::array<float, 2>& frame) {
    if (m_frames.Read(frame)) {
        m_last = frame;
        return true;
    }
    if (IsFinished()) {
        return false;
    }
    m_last[0] *= SilenceDecay;
    m_last[1] *= SilenceDecay;
    frame = m_last;
    return true;
}

bool LiveAudio::IsFinished() const {
    // Closed is read before the count, so frames written just before closing are never missed.
    return m_closed.load(std::memory_order_acquire) && m_frames.IsEmpty();
}

} // namespace Spot
