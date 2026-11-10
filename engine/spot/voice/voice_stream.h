#pragma once

#include "spot/audio/live_audio.h"
#include "spot/voice/voice_backend.h"
#include "spot/voice/voice_packet.h"

#include <cstdint>
#include <memory>
#include <vector>

namespace Spot {

struct VoiceStreamStatistics {
    std::uint64_t decoded = 0;
    std::uint64_t dropped = 0;
};

// One remote speaker, independent of scenes and transports. Reassembles bounded blocks, orders them per speaker,
// waits briefly for jitter, and skips incomplete/late blocks. Call Receive()/Update() on one thread with monotonic
// seconds, independent of simulation time. At most eight blocks and 250 ms of decoded audio wait at once.
class VoiceStream {
public:
    explicit VoiceStream(VoiceBackend& backend);
    ~VoiceStream();
    VoiceStream(const VoiceStream&) = delete;
    VoiceStream& operator=(const VoiceStream&) = delete;

    bool Receive(const VoicePacket& packet, double now);
    void Update(double now);
    // Closes current audio and forgets the stream, for leaving a room or changing context. Does not reset statistics.
    void Reset();
    // Play this once, and again when its identity changes (a new stream or recovery from excess latency).
    std::shared_ptr<LiveAudio> GetAudio() const { return m_audio; }
    bool IsSpeaking(double now) const { return m_hasVoice && now - m_lastVoice < 0.25; }
    const VoiceStreamStatistics& GetStatistics() const { return m_statistics; }
    std::size_t GetPendingBlocks() const { return m_blocks.size(); }

private:
    struct Block {
        std::uint32_t sequence = 0;
        double arrived = 0.0;
        std::vector<std::byte> bytes;
        std::uint32_t received = 0;
        std::uint8_t parts = 0;
    };

    void CloseAudio();
    VoiceBackend& m_backend;
    std::vector<Block> m_blocks;
    std::shared_ptr<LiveAudio> m_audio;
    std::vector<float> m_samples;
    std::uint32_t m_stream = 0;
    std::uint32_t m_lastSequence = 0;
    bool m_hasSequence = false;
    bool m_hasVoice = false;
    double m_lastVoice = 0.0;
    double m_lastReceive = 0.0;
    VoiceStreamStatistics m_statistics;
};

} // namespace Spot
