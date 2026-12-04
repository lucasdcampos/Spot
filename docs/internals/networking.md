# Networking

Sessions also offer bounded raw unreliable media through `SendMedia()` and `OnMediaReceived`, on a fifth channel
independent of messages and replication. Packets are limited to 1,100 bytes. Applications validate and route their
contents; the generic [voice layer](voice.md) supplies voice framing and playback without depending on sessions.

Multiplayer in two parts: `net/` moves bytes between machines and knows nothing of scenes; `scene/net/` keeps a
scene's entities in sync between a server and its clients. Neither knows players, pawns, game modes or lobbies,
which games build on them. Where to start: [`examples/networking`](../../examples/networking/main.cpp), a server and a
client in one process, and `tests/network_tests.cpp`.

## Transport (`net/`)

`NetTransport` (`net/net_transport.h`) is the contract of the backends: open a port, connect, send on a channel with
a `NetDelivery` (`Reliable`, in order; `Unreliable`; `Sequenced`, never older after newer), disconnect, and poll
events. `CreateNetTransport()` makes the platform's, ENet over UDP, in `net/enet/`; it is the only file that includes
ENet, and ENet 1.3 speaks IPv4 only, and packets are limited to 1 MB, what a client can have a server hold. ENet's packet throttle is kept open for every peer: it drops unreliable packets
at the sender whenever round trips rise above their recent low, as they do on Wi-Fi, and replication limits what it
sends by its own budgets. Both ends compress packets with ENet's range coder, and a peer is taken as gone after 15 to 30
seconds without an answer, as a machine loading a map does not answer. `NetDatagramSocket` sends single packets without connections, for discovery.

- **Loopback** (`LoopbackNetwork`): transports and sockets of one process that reach one another by port, delivering
  at the receiver's next poll, in order and without loss. The tests run servers and clients through it, with no
  sockets. Sockets sharing a port get distinct hosts (`loopback1`, `loopback2`…), as machines would.
- **Conditions** (`ConditionedNetTransport`): wraps any transport and delays, drops and duplicates what this end
  sends, by `NetConditions`. Reliable messages are only delayed, keeping their order, and sequenced ones never pass a
  newer one. Its clock and seed can be given, so tests are repeatable.

`NetHost` (`net/net_host.h`) is what games use: a server (`Listen()`) or a client (`Connect()`) over a transport. It
keeps the transport's channel 0 for a handshake and shifts the game's channels after it. A client introduces itself
with a hello and the `NetHostConfig::protocol`; the server refuses another protocol, or whatever its `onConnecting`
refuses, sending the reason before disconnecting, so the client's `Disconnected` event says why. A server tells only
of clients it accepted; a client always learns how its attempt ended. Connections that do not introduce themselves
within `handshakeTimeout` are dropped.

Data is written with `BitWriter` and read with `BitReader` (`net/bit_stream.h`), which fails instead of reading past
the end, so a packet is checked once after it is read. `NetQuantize` writes ranged floats, angles and rotations
(smallest three) in fewer bits. `NetArchiveWriter` and `NetArchiveReader` are `Archive` backends that write fields
in order, without names and exactly, or in `FieldOptions::netBits` bits, so messages and replicated state are described as saved data is. The reader
fails on values that are not numbers, NaN or infinite, so what a machine sends cannot spread them through another's
physics; what must be infinite does not cross. Entity ids differ between machines, so a `NetEntityMapper` turns them
into ids both know.

Messages (`net/net_messages.h`) are structs with a `NetName` and a `Serialize(Archive&)`; their id on the wire is the
FNV-1a hash of the name. `NetMessageHandlers` calls the handler of each type and refuses unknown or truncated ones.

`NetRateLimit` says how often a peer may have something done, for what a server does for each message clients can send
as fast as they like.

`NetDiscovery` broadcasts a query on a port; every `NetDiscoveryResponder` of the same protocol listening there answers
with what the game gives it, such as a server's name and port.

## Replication (`scene/net/`)

`NetworkSession` owns a `NetHost` with `ChannelCount` channels: the game's messages on channel 0
(`GetMessages()`, `Send()`), then reliable replication, snapshots (sequenced) and unreliable replication. It outlives
scenes and tells of peers joining and leaving. The server's clock (`GetTime()`) is what objects are shown by; clients
follow the time of snapshots as they arrive: quickly toward earlier arrivals, slowly toward later ones, so late packets
do not pull it back and what is shown `interpolationDelay` before it has states on both sides. It does not use the
transport's round trip, which ENet estimates from reliable traffic only, starting from half a second: with that, clients
showed objects past their last state for many seconds, extrapolating and snapping back.

`NetworkSystem` binds one scene to a session, which it keeps alive; `SetSession(nullptr)` lets go of it and the scene
plays alone, its objects back as they were. With no system, or a released one, every `Network::` query answers as for
a game alone: the scene is the server's and has authority over everything. Gameplay code asks
`Network::HasAuthority(entity)` and runs the same with and without a session.

### Objects

A `NetworkObject` makes its entity, and what is below it down to the next `NetworkObject`, one replicated object. Its
state is its `NetworkTransform`, if any, and its `Replicated` components, each written by `Replicate(Archive&)` into a
blob of its own with its size, so a component that reads differently skips only itself. Those parts are found once,
and again only after components were added or removed in the scene, rather than by walking the object's tree for
every state written or read.

- **Objects of the scene's file** are matched by the id they were saved with (`Entity::GetSavedId()`), which every
  machine that loads that file gives them; `Scene::LoadFromString()` sets it, and nothing else does. When a client is
  ready, the server sends it the saved ids of the scene objects that still exist, and the client destroys the others.
- **Objects made since** must be prefab instances whose root has a `NetworkObject`. The server spawns the root and
  numbers the objects below it in depth-first order; the client instantiates the same prefab
  (`NetworkSystemConfig::loadPrefab`, or the application's assets) and gives its objects the ids in the same order.
  A prefab instance put below a replicated object, as a lamp on a prop, is spawned as an object of its own with that
  object as its parent, which the client puts it below. An object made without a prefab is not replicated, with a
  warning.

The server assigns `NetworkId`s at bind time and when objects are added, registering added trees at the next snapshot
so that their children exist.

### Snapshots

Snapshots, and the states owners send, carry the time their state was made at: the session's time when the frame's
fixed steps began, less what they left for the next frame (`Scene::GetFixedTimeLeft()`). Stamped with the clock when
sent, the fixed-step remainder and frames of two or three steps became jitter in what others showed.

Every `1 / sendRate` seconds the server writes each object's state once, a body at rest only every eighth time, and, for
each ready client, sends what differs from what that client acknowledged, and was not sent to it so lately that its
acknowledgement could not have come: spawn information until a snapshot holding it is acknowledged, the
owner flag, and the state. Changes are taken by an accumulated priority (`NetworkObject::priority`, lower and sent less often, down to an eighth,
beyond `relevanceRadius` from the client's focus, `SetFocus()`), never-seen objects first, until `snapshotBudget` bytes;
the rest wait. A child is sent only once its root is known to the client. Despawns go in every snapshot until one
holding them is acknowledged: by saved id for scene objects, by network id for spawned ones.

Clients acknowledge the latest snapshot with a mask of the 32 before it, unreliably, after each one they receive; the
server keeps 64 snapshots per client to match acknowledgements to what they held. Nothing is resent by the
transport: state that was lost differs from what was acknowledged, so it goes again.

Each object counts the changes of its state, and each peer remembers the count it acknowledged, rather than a copy of
the state. A hold returning to an older acknowledged value must be sent until a snapshot after that change is
acknowledged too: the client may have seen an intermediate value whose acknowledgement was lost.

A client that loses more than 5% of what it is sent gets less of `snapshotBudget`, down to a quarter, which comes back
slowly once the loss ends.

Clients register all spawns in a snapshot before reading replicated fields, so references to later entries resolve
regardless of send order. If the budget splits the objects across snapshots, the client retains the latest state
whose entity references remain unresolved and reapplies it when those objects arrive. A newer state replaces this
pending state, and despawning removes it; retries preserve the original transform sample time.

`NetworkTransform` writes the world position (bits from `range` and `precision`) and rotation (15 bits per component).
Machines without authority keep the states and show the object at `GetShownTime()`, `GetShownDelay()` in the
past, between the two states around it. That delay is at least `interpolationDelay`, and grows, up to
`maxInterpolationDelay`, with the time between states and the peak of how late they arrived over the last second: a
server whose frames are slow, as one rendering a large map beside a client on the same computer, sends snapshots tens
of milliseconds apart, and a fixed delay left almost every object past its last state, stopped and then jumping. It
rises at once with a late state and falls as quickly a second after the hitch, what is shown then moving at most half
again as fast as time; it used to fall over seconds, leaving everything shown far back after one hitch. Past the last
state an object carries on for `maxExtrapolation` seconds, and farther than `teleportDistance` in one step it jumps. A
new object starts at its first state. Bodies of objects this machine has no authority over are made kinematic, and
restored when it gets authority.

An object a client decides can still be put somewhere by the server, as when the game respawns a player's character:
`Place()` sends that client, reliably, where the object is on the server and a count of placements, which the client's
states then carry; the server ignores states with an older count, sent before the client heard of it, and shows the
object where it put it until newer ones come. The client puts it there even before it hears that it decides it. What
else the game changes, as the velocity, it tells the client itself. `NetworkObject::IsDecidedByClient()` tells
whether a client decides an object: on the server any client, on clients this one. Player-controlled characters
can be decided by their players' machines, along with the vehicles they drive, props they push and the hits of their shots.

As authority over a body changes hands, the machine taking it starts it where its newest state, carried on as it was
going, puts it now (`NetworkTransform::ShowNewest()`), not where it was shown, in the past, which the others would see
it jump back to; and with the velocity it was moving at (`GetShownVelocity()`), so a car a player gets out of at speed
rolls on.

### Authority and messages

`NetworkAuthority::Server` objects are decided by the server. `Owner` objects are decided by the client that owns
them (`SetOwner()`), which sends where they are at the send rate, with the `Replicated` parts that say they are decided
by their owner (`IsDecidedByOwner()`, as a driven car's wheels); the rest of their state stays the server's, which that
client still reads from snapshots, as who rides them. The server reads the owner's state only from that client. The
owner stamps it with its own estimate of the server's clock; the server moves those times to when the earliest of them
arrive (following earlier arrivals at once, later ones slowly), so their spacing is the owner's and only the way's
jitter is lateness, and shows the object as far back as that client's states need (`GetShownDelay(peer)`, adapting as
clients do). It forwards the owner's transform in its snapshots as it came, with its time, rather than as it showed
it, so the other clients move the object as the owner did, interpolated once; they show everything far enough back
for those states too. An object at rest is sent twice more and then every half second, as long as another one's state
goes each time. When a client leaves, what it owned goes back to the server.

The server may change an object's authority while the game runs, setting `authority` before `SetOwner()`, so a client
decides an object for a while, as a prop its player pushes. Snapshots tell each client, in two bits, whether it owns an
object and whether it also decides it; a client that decides an object is still placed once where the server had it,
as when it is given the object in the snapshot that spawns it.

Messages about an object go with its network id: `SendToServer()`, `SendToOwner()` and `SendToClients()`, reliable or
not, to the handler `OnObjectMessage<T>()` registered for the type, with the object and the sender. A server ignores
those of clients not ready; a client drops those of objects it does not know.

### Applications

`NetworkModule` hosts (`Host()`) or joins (`Join()`) a session over the platform's transport, wrapped in the
conditions the `net.lag`, `net.jitter` and `net.loss` console settings give, and binds the application's scene to it
each frame. The server sends each client the scene asset it runs (`Scene::GetSourceAsset()`, set by
`InstantiateScene()`), when it joins and whenever the scene changes, starting the same one anew included, with a count
of the scenes it ran (`NetworkSession::GetSceneGeneration()`); a client loads it, and its system tells the server which
scene it runs, once for each, once connected: the server replicates only to clients running its scene, and that start of
it. A client asked for the scene it came with keeps it, as it would be loaded the same. `Leave()` tells
the other machines and lets the scene play alone. The profiler counts replicated objects and snapshot bytes.

With `stats` on, the statistics overlay shows the session, measured over each second: the round trip, jitter, loss
and ENet's throttle (the share of unreliable packets it lets out; below 100% it drops snapshots itself), worst of the
clients on a server; snapshots a second and the longest wait between frames that brought (or sent) them, which shows
a slow or stalled server; bytes each way; objects, how far back clients show them (on a server, what clients decide),
and the share of moving objects
shown past their last state, waiting for the next (`NetworkSystem::Statistics::lateObjects`), with the peak of a
frame.

A dedicated server needs no screen: `WindowConfig::headless` with graphics disabled, and without the audio module.

Runtime prefab registration treats an independently attached prefab as another spawn, with its own prefab parts
and a parent network id. Collecting the parent's parts stops at that prefab boundary, including when both trees
were restored before one replication update. Scene-file registration still traverses the full hierarchy so its
saved object ids continue to match on every machine.
