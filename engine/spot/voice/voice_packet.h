#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace Spot {

// One fragment of a voice block. Context and speaker are opaque application ids; the relay must authenticate them.
// Stream changes whenever capture restarts. Sequence increases per complete block, with wrapping serial arithmetic.
struct VoicePacket {
    static constexpr std::size_t MaxBlockBytes = 16384;
    static constexpr std::size_t FragmentBytes = 1000;
    static constexpr std::size_t HeaderBytes = 29;
    static constexpr std::size_t MaxPacketBytes = HeaderBytes + FragmentBytes;

    std::uint32_t context = 0;
    std::uint32_t speaker = 0;
    std::uint32_t format = 0;
    std::uint32_t stream = 0;
    std::uint32_t sequence = 0;
    // Optional application clock, in milliseconds with wrapping arithmetic; relays may reject stale media.
    std::uint32_t time = 0;
    std::uint16_t totalBytes = 0;
    std::uint8_t part = 0;
    std::uint8_t parts = 0;
    std::span<const std::byte> payload;
};

// Strictly validates version, sizes, fragment count and offsets before returning a view into the input.
std::optional<VoicePacket> ReadVoicePacket(std::span<const std::byte> bytes);
// Empty for an empty/oversized block or a zero format/stream. The metadata's fragmentation fields are ignored.
std::vector<std::vector<std::byte>> MakeVoicePackets(const VoicePacket& metadata, std::span<const std::byte> block);

} // namespace Spot
