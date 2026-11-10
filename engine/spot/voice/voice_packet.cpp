#include "spot/voice/voice_packet.h"

#include <algorithm>

namespace Spot {

namespace {

void Write32(std::vector<std::byte>& bytes, std::uint32_t value) {
    for (int shift = 0; shift < 32; shift += 8) {
        bytes.push_back(static_cast<std::byte>((value >> shift) & 255));
    }
}

std::uint32_t Read32(std::span<const std::byte> bytes, std::size_t offset) {
    std::uint32_t value = 0;
    for (int index = 0; index < 4; ++index) {
        value |= std::to_integer<std::uint32_t>(bytes[offset + static_cast<std::size_t>(index)]) << (index * 8);
    }
    return value;
}

} // namespace

std::optional<VoicePacket> ReadVoicePacket(std::span<const std::byte> bytes) {
    if (bytes.size() <= VoicePacket::HeaderBytes || bytes.size() > VoicePacket::MaxPacketBytes ||
        bytes[0] != std::byte{1}) {
        return std::nullopt;
    }
    VoicePacket packet{.context = Read32(bytes, 1),
                       .speaker = Read32(bytes, 5),
                       .format = Read32(bytes, 9),
                       .stream = Read32(bytes, 13),
                       .sequence = Read32(bytes, 17),
                       .time = Read32(bytes, 21),
                       .totalBytes = static_cast<std::uint16_t>(std::to_integer<unsigned>(bytes[25]) |
                                                                (std::to_integer<unsigned>(bytes[26]) << 8)),
                       .part = std::to_integer<std::uint8_t>(bytes[27]),
                       .parts = std::to_integer<std::uint8_t>(bytes[28]),
                       .payload = bytes.subspan(VoicePacket::HeaderBytes)};
    if (packet.format == 0 || packet.stream == 0 || packet.totalBytes == 0 ||
        packet.totalBytes > VoicePacket::MaxBlockBytes || packet.part >= packet.parts ||
        packet.parts != (packet.totalBytes + VoicePacket::FragmentBytes - 1) / VoicePacket::FragmentBytes) {
        return std::nullopt;
    }
    const std::size_t offset = packet.part * VoicePacket::FragmentBytes;
    if (packet.payload.size() != std::min(VoicePacket::FragmentBytes, packet.totalBytes - offset)) {
        return std::nullopt;
    }
    return packet;
}

std::vector<std::vector<std::byte>> MakeVoicePackets(const VoicePacket& metadata, std::span<const std::byte> block) {
    if (block.empty() || block.size() > VoicePacket::MaxBlockBytes || metadata.format == 0 || metadata.stream == 0) {
        return {};
    }
    const auto parts =
        static_cast<std::uint8_t>((block.size() + VoicePacket::FragmentBytes - 1) / VoicePacket::FragmentBytes);
    std::vector<std::vector<std::byte>> packets;
    packets.reserve(parts);
    for (std::uint8_t part = 0; part < parts; ++part) {
        auto& bytes = packets.emplace_back();
        bytes.reserve(VoicePacket::MaxPacketBytes);
        bytes.push_back(std::byte{1});
        Write32(bytes, metadata.context);
        Write32(bytes, metadata.speaker);
        Write32(bytes, metadata.format);
        Write32(bytes, metadata.stream);
        Write32(bytes, metadata.sequence);
        Write32(bytes, metadata.time);
        bytes.push_back(static_cast<std::byte>(block.size() & 255));
        bytes.push_back(static_cast<std::byte>((block.size() >> 8) & 255));
        bytes.push_back(static_cast<std::byte>(part));
        bytes.push_back(static_cast<std::byte>(parts));
        const std::size_t offset = part * VoicePacket::FragmentBytes;
        const auto payload = block.subspan(offset, std::min(VoicePacket::FragmentBytes, block.size() - offset));
        bytes.insert(bytes.end(), payload.begin(), payload.end());
    }
    return packets;
}

} // namespace Spot
