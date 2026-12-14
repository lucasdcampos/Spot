#include "spot/audio/sound_stream.h"

#include <algorithm>
#include <utility>

namespace Spot::Detail {

namespace {

constexpr std::size_t ChunkFrames = 1024;

} // namespace

SoundStream::SoundStream(std::shared_ptr<const Sound> sound, bool loop)
    : m_sound(std::move(sound)), m_decoder(SoundDecoder::Open(m_sound->GetEncodedData())), m_loop(loop) {
    if (!m_decoder) {
        return;
    }
    const std::uint32_t channels = m_decoder->GetChannelCount();
    m_frames.Resize(
        std::max(static_cast<std::size_t>(BufferSeconds * static_cast<float>(m_decoder->GetSampleRate())), ChunkFrames),
        channels);
    m_scratch.resize(ChunkFrames * channels);
}

void SoundStream::Fill() {
    if (!m_decoder) {
        return;
    }
    const std::uint32_t channels = m_frames.GetChannelCount();
    while (!m_ended.load(std::memory_order_relaxed)) {
        const std::size_t wanted = std::min(ChunkFrames, m_frames.GetFreeFrames());
        if (wanted == 0) {
            return;
        }
        const std::span<float> chunk = std::span(m_scratch).first(wanted * channels);
        std::size_t decoded = m_decoder->Decode(chunk);
        if (decoded == 0) {
            // A looping sound goes on from its start; a decoder that cannot rewind, or a sound with no frames, ends.
            if (!m_loop || !m_decoder->Rewind() || (decoded = m_decoder->Decode(chunk)) == 0) {
                m_ended.store(true, std::memory_order_release);
                return;
            }
        }
        m_frames.Write(chunk.first(decoded * channels));
    }
}

bool SoundStream::ReadFrame(std::array<float, 2>& frame) {
    return m_frames.Read(frame);
}

bool SoundStream::IsFinished() const {
    // The end is read before the count, so frames written just before it are never missed.
    return m_ended.load(std::memory_order_acquire) && m_frames.IsEmpty();
}

} // namespace Spot::Detail
