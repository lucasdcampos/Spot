#include <spot.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <memory>

TEST_CASE("Session media travels independently of scene replication and game messages", "[network][media]") {
    Spot::LoopbackNetwork network;
    auto host = std::make_unique<Spot::NetHost>(network.CreateTransport(),
                                                Spot::NetHostConfig{.channels = Spot::NetworkSession::ChannelCount});
    REQUIRE(host->Listen(17800, 1));
    Spot::NetworkSession server(std::move(host));
    auto guest = std::make_unique<Spot::NetHost>(network.CreateTransport(),
                                                 Spot::NetHostConfig{.channels = Spot::NetworkSession::ChannelCount});
    REQUIRE(guest->Connect({"localhost", 17800}) != Spot::NetPeerId::Invalid);
    Spot::NetworkSession client(std::move(guest));
    for (int index = 0; index < 10; ++index) {
        server.Update();
        client.Update();
    }
    REQUIRE(client.IsConnected());
    int received = 0;
    const std::array bytes{std::byte{3}, std::byte{9}};
    auto connection = server.OnMediaReceived.Connect([&](Spot::NetPeerId from, std::span<const std::byte> media) {
        CHECK(server.GetHost().IsConnected(from));
        REQUIRE(media.size() == bytes.size());
        CHECK(std::ranges::equal(media, bytes));
        ++received;
    });
    CHECK(client.SendMedia(client.GetServerPeer(), bytes));
    CHECK_FALSE(client.SendMedia(client.GetServerPeer(), {}));
    CHECK_FALSE(client.SendMedia(client.GetServerPeer(), std::vector<std::byte>(1101)));
    CHECK_FALSE(client.SendMedia(Spot::NetPeerId::Invalid, bytes));
    client.Update();
    server.Update();
    CHECK(received == 1);
    // Even a peer bypassing SendMedia cannot deliver oversized media to application callbacks.
    client.GetHost().Send(client.GetServerPeer(), Spot::NetworkSession::MediaChannel, std::vector<std::byte>(1101),
                          Spot::NetDelivery::Unreliable);
    client.Update();
    server.Update();
    CHECK(received == 1);
}
