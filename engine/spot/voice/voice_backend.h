#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace Spot {

// A platform's voice implementation. Capture may include compression, as on game stores, or use AudioCapture and
// a codec. It never transmits data. Calls, including decoding, belong to one application thread, never the mixer.
class VoiceBackend {
public:
    virtual ~VoiceBackend() = default;
    // Nonzero identifier of the compressed format and its version; only matching implementations interoperate.
    virtual std::uint32_t GetFormat() const = 0;
    // Mono float samples returned by Decode(), from 11025 to 48000 Hz.
    virtual std::uint32_t GetSampleRate() const = 0;
    virtual bool StartCapture() = 0;
    // Stop may leave a short tail. Continue ReadCapture() until IsCapturing() becomes false, unless abandoning it.
    virtual void StopCapture() = 0;
    virtual bool IsCapturing() const = 0;
    // One complete compressed block, or false without one. Never split a block before giving it to Decode().
    virtual bool ReadCapture(std::vector<std::byte>& block) = 0;
    // Refuses corrupt input. The caller bounds compressed and decoded sizes before playback.
    virtual bool Decode(std::span<const std::byte> block, std::vector<float>& samples) = 0;
};

} // namespace Spot
