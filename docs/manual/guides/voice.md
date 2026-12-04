# Voice chat

Include `<spot/voice.h>` to build voice chat around a platform or codec of your choice. The engine does not link a
store SDK. Supply a `VoiceBackend` implementing capture of complete compressed blocks and decoding to mono float
samples. A backend may use `AudioCapture` for its microphone or capture directly through a platform's voice API.

Start capture when the player presses push-to-talk. Poll `ReadCapture()` every frame, including the short tail
after `StopCapture()`, until `IsCapturing()` becomes false. On leaving, discard that tail. Advertise the backend's
format id before exchanging voice; participants with different formats cannot decode one another.

`MakeVoicePackets()` frames compressed blocks for unreliable transport. Give each speaker a stable application id,
each room/map a context and each capture a new, increasing nonzero stream number. Increment sequence per block.
Never split a compressed block and send each piece to the decoder separately: `VoiceStream` reassembles fragments.

After validating a packet's authenticated sender, context, format, permissions and age, pass it to that speaker's
`VoiceStream::Receive(packet, realTime)`. Call `Update(realTime)` each frame, using monotonic seconds independent of
simulation time. When `GetAudio()` changes, stop the previous playback and play the new `LiveAudio` through your
`AudioDevice`. Set its bus, volume and pan as for sounds. `AudioSource::PlayLive()` also lets an entity follow the
scene's listener and own cleanup for a live stream. Stop/release streams when speakers or contexts disappear.

With engine sessions, `SendMedia(peer, bytes)` sends on an independent unreliable channel and `OnMediaReceived`
provides the received bytes. Other transports work too. The game decides routing: for proximity chat, the server
can forward compressed fragments only to listeners in range, while each listener applies spatial gain and pan.
Keep microphone controls, mute, admission and rate limits in the game. A dedicated relay need not decode voice or
open any audio device.
