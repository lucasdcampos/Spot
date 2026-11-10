# Voice

Game-side integration is described in the [voice chat guide](../manual/guides/voice.md).

`spot/voice.h` is independent of applications, scenes, networking and platform SDKs. A game supplies a `VoiceBackend`
that captures complete compressed blocks and decodes them to mono float samples. Capture and compression may be one
platform operation; no PCM encoder interface is imposed on store APIs. Backends own their device selection and error
handling. Their format id includes a version and must be negotiated before exchanging media.

`MakeVoicePackets()` splits a block of at most 16 KiB into datagrams of at most 1,029 bytes. `ReadVoicePacket()` checks
the version, ids, exact fragment lengths and counts before exposing payload views. Context, speaker and millisecond
time are application metadata: the engine cannot authenticate them. The relay must check the real connection's
identity, context, permissions, format, clock and rate before forwarding. Neither raw PCM nor SDK types cross this API.

One `VoiceStream` per speaker reassembles at most eight pending blocks, orders serial numbers across wrapping,
waits 50 ms for jitter and discards missing, malformed or more than 250 ms old queued blocks. A capture's new stream
id prevents old tails from reviving after push-to-talk restarts. Only finite decoded audio of bounded duration is
accepted. A `LiveAudio` queue receives the samples; overflow replaces it instead of accumulating stale speech.
The owner stops/restarts its playback when `GetAudio()` changes and releases it when its speaker or context leaves.
Silence expires idle audio, freeing mixer voices. Processing uses the caller's monotonic real clock, not scene time.

`NetworkSession::SendMedia()`/`OnMediaReceived` carry bounded raw unreliable media on a dedicated fifth channel,
independent of replication and typed messages. They work without a scene and over any `NetTransport`. Media uses
unreliable delivery, with reordering per stream: a shared sequenced channel would incorrectly drop other speakers'
audio. Applications remain responsible for admission, routing, muting, spatial gain and bandwidth budgets.

The headless voice tests use a fake codec and manual audio; media tests use loopback sessions without a scene.
