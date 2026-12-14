#include <spot/voice.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <limits>

namespace {

class TestVoice final : public Spot::VoiceBackend {
public:
    std::vector<int> decoded;
    bool invalid = false;

    std::uint32_t GetFormat() const override { return 42; }

    std::uint32_t GetSampleRate() const override { return 48000; }

    bool StartCapture() override { return true; }

    void StopCapture() override {}

    bool IsCapturing() const override { return false; }

    bool ReadCapture(std::vector<std::byte>&) override { return false; }

    bool Decode(std::span<const std::byte> block, std::vector<float>& samples) override {
        decoded.push_back(std::to_integer<int>(block[0]));
        samples.assign(960, invalid ? std::numeric_limits<float>::quiet_NaN() : 0.25f);
        return true;
    }
};

auto Packets(std::uint32_t sequence, std::size_t size = 1, std::uint32_t stream = 1) {
    return Spot::MakeVoicePackets({.context = 9, .speaker = 7, .format = 42, .stream = stream, .sequence = sequence},
                                  std::vector<std::byte>(size, static_cast<std::byte>(sequence & 255)));
}

void Receive(Spot::VoiceStream& stream, const std::vector<std::byte>& bytes, double now) {
    const auto packet = Spot::ReadVoicePacket(bytes);
    REQUIRE(packet);
    REQUIRE(stream.Receive(*packet, now));
}

} // namespace

TEST_CASE("Voice packets bound and validate every fragment", "[voice]") {
    const auto packets = Packets(3, Spot::VoicePacket::MaxBlockBytes);
    REQUIRE(packets.size() == 17);
    std::size_t total = 0;
    for (std::size_t index = 0; index < packets.size(); ++index) {
        REQUIRE(packets[index].size() <= Spot::VoicePacket::MaxPacketBytes);
        const auto packet = Spot::ReadVoicePacket(packets[index]);
        REQUIRE(packet);
        CHECK(packet->context == 9);
        CHECK(packet->speaker == 7);
        CHECK(packet->sequence == 3);
        CHECK(packet->part == index);
        total += packet->payload.size();
    }
    CHECK(total == Spot::VoicePacket::MaxBlockBytes);
    CHECK(Packets(0, Spot::VoicePacket::MaxBlockBytes + 1).empty());
    CHECK(Packets(0, 0).empty());
    for (std::size_t size = 0; size < packets[0].size(); ++size) {
        CHECK_FALSE(Spot::ReadVoicePacket(std::span(packets[0]).first(size)));
    }
    auto bad = packets[0];
    bad[0] = std::byte{2};
    CHECK_FALSE(Spot::ReadVoicePacket(bad));
    bad = packets[0];
    bad[28] = std::byte{255};
    CHECK_FALSE(Spot::ReadVoicePacket(bad));
    bad = packets[0];
    bad[27] = std::byte{17};
    CHECK_FALSE(Spot::ReadVoicePacket(bad));
}

TEST_CASE("Voice streams reassemble and reorder independently of packet arrival", "[voice]") {
    TestVoice backend;
    Spot::VoiceStream stream(backend);
    const auto later = Packets(11, 2200);
    Receive(stream, later[2], 1.0);
    Receive(stream, later[0], 1.0);
    CHECK_FALSE(stream.Receive(*Spot::ReadVoicePacket(later[0]), 1.0));
    Receive(stream, later[1], 1.0);
    Receive(stream, Packets(10)[0], 1.01);
    stream.Update(1.02);
    CHECK(backend.decoded.empty());
    stream.Update(1.07);
    CHECK(backend.decoded == std::vector<int>{10, 11});
    REQUIRE(stream.GetAudio());
    CHECK(stream.GetAudio()->GetBufferedFrames() == 1920);
    CHECK(stream.IsSpeaking(1.07));
    CHECK_FALSE(stream.Receive(*Spot::ReadVoicePacket(later[0]), 1.08));
    stream.Update(1.6);
    CHECK_FALSE(stream.GetAudio());
    CHECK_FALSE(stream.IsSpeaking(1.6));
}

TEST_CASE("Missing and expired voice never block newer speech", "[voice]") {
    TestVoice backend;
    Spot::VoiceStream stream(backend);
    Receive(stream, Packets(1, 1100)[0], 1.0);
    Receive(stream, Packets(2)[0], 1.01);
    stream.Update(1.07);
    CHECK(backend.decoded == std::vector<int>{2});
    CHECK(stream.GetStatistics().dropped == 1);
    Receive(stream, Packets(3)[0], 2.0);
    stream.Update(2.3);
    CHECK(backend.decoded == std::vector<int>{2});
    CHECK(stream.GetStatistics().dropped == 2);
}

TEST_CASE("Voice streams bound incomplete input and reject previous capture sessions", "[voice]") {
    TestVoice backend;
    Spot::VoiceStream stream(backend);
    for (std::uint32_t sequence = 0; sequence < 8; ++sequence) {
        Receive(stream, Packets(sequence, 1100)[0], 1.0);
    }
    CHECK_FALSE(stream.Receive(*Spot::ReadVoicePacket(Packets(8)[0]), 1.0));
    CHECK(stream.GetPendingBlocks() == 8);
    Receive(stream, Packets(0, 1, 2)[0], 1.01);
    CHECK(stream.GetPendingBlocks() == 1);
    CHECK_FALSE(stream.Receive(*Spot::ReadVoicePacket(Packets(9, 1, 1)[0]), 1.02));
    stream.Update(1.07);
    CHECK(backend.decoded == std::vector<int>{0});
    stream.Reset();
    CHECK_FALSE(stream.GetAudio());
    CHECK(stream.GetPendingBlocks() == 0);
}

TEST_CASE("Voice streams handle sequence wrap and refuse nonfinite audio", "[voice]") {
    TestVoice backend;
    Spot::VoiceStream stream(backend);
    Receive(stream, Packets(std::numeric_limits<std::uint32_t>::max())[0], 1.0);
    Receive(stream, Packets(0)[0], 1.0);
    stream.Update(1.06);
    CHECK(backend.decoded == std::vector<int>{255, 0});
    backend.invalid = true;
    Receive(stream, Packets(1)[0], 1.1);
    stream.Update(1.16);
    CHECK(stream.GetStatistics().dropped == 1);
    CHECK(stream.GetStatistics().decoded == 2);
}
