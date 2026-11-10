#include "spot/voice/voice_stream.h"

#include <algorithm>
#include <cmath>

namespace Spot {

namespace {

constexpr double JitterSeconds = 0.05;
constexpr double ExpirySeconds = 0.25;

bool Newer(std::uint32_t value, std::uint32_t previous) {
    return static_cast<std::int32_t>(value - previous) > 0;
}

} // namespace

VoiceStream::VoiceStream(VoiceBackend& backend) : m_backend(backend) {
}

VoiceStream::~VoiceStream() {
    CloseAudio();
}

void VoiceStream::CloseAudio() {
    if (m_audio) {
        m_audio->Close();
        m_audio.reset();
    }
}

void VoiceStream::Reset() {
    CloseAudio();
    m_blocks.clear();
    m_stream = 0;
    m_hasSequence = false;
    m_hasVoice = false;
}

bool VoiceStream::Receive(const VoicePacket& packet, double now) {
    // Also validate callers constructing packets without ReadVoicePacket().
    if (!std::isfinite(now) || packet.format != m_backend.GetFormat() || packet.stream == 0 || packet.totalBytes == 0 ||
        packet.totalBytes > VoicePacket::MaxBlockBytes ||
        packet.parts != (packet.totalBytes + VoicePacket::FragmentBytes - 1) / VoicePacket::FragmentBytes ||
        packet.part >= packet.parts) {
        return false;
    }
    const std::size_t offset = packet.part * VoicePacket::FragmentBytes;
    if (packet.payload.size() != std::min(VoicePacket::FragmentBytes, packet.totalBytes - offset)) {
        return false;
    }
    if (m_stream != packet.stream) {
        if (m_stream != 0 && !Newer(packet.stream, m_stream)) {
            return false;
        }
        Reset();
        m_stream = packet.stream;
    }
    if (m_hasSequence && !Newer(packet.sequence, m_lastSequence)) {
        return false;
    }
    if (!m_blocks.empty()) {
        // Serial ordering is defined within half a counter's range. A small reorder window also prevents hostile
        // sequences spanning that range from violating the sort comparator's strict ordering.
        const auto gap = static_cast<std::int32_t>(packet.sequence - m_blocks.front().sequence);
        if (gap < -1024 || gap > 1024) {
            return false;
        }
    }
    auto found = std::ranges::find(m_blocks, packet.sequence, &Block::sequence);
    if (found == m_blocks.end()) {
        if (m_blocks.size() >= 8) {
            ++m_statistics.dropped;
            return false;
        }
        m_blocks.push_back({.sequence = packet.sequence,
                            .arrived = now,
                            .bytes = std::vector<std::byte>(packet.totalBytes),
                            .parts = packet.parts});
        found = m_blocks.end() - 1;
    }
    if (found->bytes.size() != packet.totalBytes || found->parts != packet.parts ||
        (found->received & (1u << packet.part)) != 0) {
        return false;
    }
    std::copy(packet.payload.begin(), packet.payload.end(), found->bytes.begin() + static_cast<std::ptrdiff_t>(offset));
    found->received |= 1u << packet.part;
    m_lastReceive = now;
    return true;
}

void VoiceStream::Update(double now) {
    if (!std::isfinite(now)) {
        return;
    }
    std::ranges::sort(m_blocks, [](const Block& a, const Block& b) { return Newer(b.sequence, a.sequence); });
    while (!m_blocks.empty()) {
        const Block& block = m_blocks.front();
        const double age = now - block.arrived;
        const bool complete = block.received == (1u << block.parts) - 1;
        if (age < JitterSeconds) {
            break;
        }
        // Incomplete blocks get their jitter window, then give way to newer audio rather than holding it up.
        const std::uint32_t rate = m_backend.GetSampleRate();
        m_samples.clear();
        const bool valid = complete && age <= ExpirySeconds && rate >= 11025 && rate <= 48000 &&
                           m_backend.Decode(block.bytes, m_samples) && !m_samples.empty() &&
                           m_samples.size() <= rate / 4 &&
                           std::ranges::all_of(m_samples, [](float value) { return std::isfinite(value); });
        m_lastSequence = block.sequence;
        m_hasSequence = true;
        if (valid) {
            // Never play queued speech half a second late. Replacing the queue discards stale decoded samples.
            if (m_audio && m_audio->GetBufferedFrames() + m_samples.size() > rate / 5) {
                CloseAudio();
                ++m_statistics.dropped;
            }
            if (!m_audio) {
                m_audio = std::make_shared<LiveAudio>(rate, 1, 0.25f);
            }
            m_audio->Write(m_samples);
            if (std::ranges::any_of(m_samples, [](float value) { return std::abs(value) > 0.001f; })) {
                m_lastVoice = now;
                m_hasVoice = true;
            }
            ++m_statistics.decoded;
        } else {
            ++m_statistics.dropped;
        }
        m_blocks.erase(m_blocks.begin());
    }
    if (m_audio && now - m_lastReceive > 0.5) {
        CloseAudio();
    }
}

} // namespace Spot
