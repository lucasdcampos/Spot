#pragma once

#include "spot/core/ids/asset_id.h"
#include "spot/core/ids/asset_ref.h"
#include "spot/core/ids/entity_id.h"
#include "spot/net/net_archive.h"
#include "spot/net/net_messages.h"
#include "spot/scene/net/network_object.h"
#include "spot/scene/net/network_session.h"
#include "spot/scene/scene_system.h"
#include "spot/scene/signal.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <unordered_map>
#include <vector>

namespace Spot {

class Entity;
class Prefab;
class Replicated;
class Scene;

struct NetworkSystemConfig {
    float sendRate = 30.0f;
    // Max bytes of object state per snapshot; overflow waits for next snapshot by priority.
    std::size_t snapshotBudget = 4000;
    // Interpolation delay bounds in seconds; if maxInterpolationDelay <= interpolationDelay, delay is fixed.
    float interpolationDelay = 0.1f;
    float maxInterpolationDelay = 0.5f;
    // Defaults to the running application's asset manager.
    std::function<AssetRef<Prefab>(AssetId)> loadPrefab;
};

class NetworkSystem final : public SceneSystem, public NetEntityMapper {
public:
    explicit NetworkSystem(std::shared_ptr<NetworkSession> session, NetworkSystemConfig config = {});
    ~NetworkSystem() override;

    NetworkSession* GetSession() const { return m_session.get(); }
    void SetSession(std::shared_ptr<NetworkSession> session);
    const NetworkSystemConfig& GetConfig() const { return m_config; }
    bool IsServer() const { return !m_session || m_session->IsServer(); }
    bool IsClient() const { return m_session && !m_session->IsServer(); }

    bool IsPeerReady(NetPeerId peer) const;
    std::vector<NetPeerId> GetReadyPeers() const;
    Signal<NetPeerId> OnPeerReady;
    bool IsSynchronized() const { return m_synchronized; }
    void TellSceneAgain();

    // Server only: assigns ownership to a client, or back to the server with Invalid.
    void SetOwner(NetworkObject& object, NetPeerId owner);
    // Server only: sets a client's interest-priority focus entity.
    void SetFocus(NetPeerId peer, EntityId entity);
    // Server only: teleports an owner-authoritative object and discards earlier in-flight owner states.
    void Place(NetworkObject& object);

    NetworkObject* FindObject(NetworkId id) const;
    Entity* FindEntity(NetworkId id) const;

    template <NetMessage T>
    void SendToServer(NetworkObject& object, T message, NetDelivery delivery = NetDelivery::Reliable) {
        if (IsClient()) {
            SendObjectMessage(m_session->GetServerPeer(), object, Encode(message), delivery);
        }
    }
    template <NetMessage T>
    void SendToOwner(NetworkObject& object, T message, NetDelivery delivery = NetDelivery::Reliable) {
        if (IsServer() && object.GetOwner() != NetPeerId::Invalid) {
            SendObjectMessage(object.GetOwner(), object, Encode(message), delivery);
        }
    }
    template <NetMessage T>
    void SendToClients(NetworkObject& object, T message, NetDelivery delivery = NetDelivery::Reliable) {
        if (IsServer()) {
            const std::vector<std::byte> data = Encode(message);
            for (const NetPeerId peer : GetReadyPeers()) {
                SendObjectMessage(peer, object, data, delivery);
            }
        }
    }
    template <NetMessage T>
    void OnObjectMessage(std::function<void(NetworkObject& object, NetPeerId from, T& message)> handler) {
        m_objectMessages.On<T>([this, handler = std::move(handler)](NetPeerId from, T& message) {
            if (m_dispatching) {
                handler(*m_dispatching, from, message);
            }
        });
    }

    double GetShownTime() const;
    double GetShownDelay() const;
    double GetShownDelay(NetPeerId owner) const;

    std::uint64_t ToWire(EntityId entity) const override;
    EntityId FromWire(std::uint64_t id) const override;

    struct Statistics {
        std::size_t objects = 0;
        std::size_t snapshotsSent = 0;
        std::size_t snapshotsReceived = 0;
        std::size_t lastSnapshotBytes = 0;
        std::size_t shownObjects = 0;
        std::size_t lateObjects = 0;
    };
    const Statistics& GetStatistics() const { return m_statistics; }

protected:
    void OnComponentAdded(Component& component) override;
    void OnComponentRemoved(Component& component) override;
    void OnEntityDestroyed(Entity& entity) override;
    void OnBeforeFixedSteps(float deltaTime) override;
    void OnLateUpdate(float deltaTime) override;

private:
    friend class NetworkSession;
    friend class NetworkModule;
    struct Object;
    struct Peer;
    struct State;

    template <NetMessage T>
    std::vector<std::byte> Encode(T& message) const {
        BitWriter writer;
        WriteNetMessage(writer, message, this);
        return writer.TakeBytes();
    }
    void SendObjectMessage(NetPeerId peer, NetworkObject& object, std::span<const std::byte> message,
                           NetDelivery delivery);

    void Bind();
    void TellScene();
    void Reset();
    void Receive(NetPeerId peer, std::uint8_t channel, std::span<const std::byte> data);
    void PeerDisconnected(NetPeerId peer);

    void ServerRegisterAdded();
    void ServerSend(float deltaTime);
    void ServerReceiveAck(NetPeerId peer, BitReader& reader);
    void ServerReceiveOwnerState(NetPeerId peer, BitReader& reader);
    void ClientReceiveSceneObjects(BitReader& reader);
    void ClientReceivePlacement(BitReader& reader);
    void ClientReceiveSnapshot(BitReader& reader);
    void ClientResolveReferences();
    void ClientSend(float deltaTime);

    std::vector<std::byte> WriteState(NetworkObject& object, bool fromOwner = false);
    const std::vector<Replicated*>& GetParts(NetworkObject& object);
    double ClampShownDelay(double delay) const;
    double GetStateTime();
    void ReadState(NetworkObject& object, std::span<const std::byte> state, double time, bool fromOwner = false);
    void ApplyAuthority(NetworkObject& object);
    void Forget(NetworkObject& object);

    std::shared_ptr<NetworkSession> m_session;
    NetworkSystemConfig m_config;
    std::unique_ptr<State> m_state;
    NetMessageHandlers m_objectMessages;
    NetworkObject* m_dispatching = nullptr;
    bool m_bound = false;
    bool m_synchronized = false;
    bool m_announced = false;
    Statistics m_statistics;
};

namespace Network {

NetworkSystem* Get(const Scene& scene);
bool IsServer(const Scene& scene);
bool IsClient(const Scene& scene);
// True when offline, on the server (unless owner-authoritative for a client), or on the client for its owned/local entities.
bool HasAuthority(const Entity& entity);
// Returns the entity's NetworkObject or its nearest ancestor's.
NetworkObject* GetObject(const Entity& entity);

} // namespace Network

} // namespace Spot
