#pragma once

#include "spot/audio/live_audio.h"
#include "spot/audio/playback.h"
#include "spot/audio/sound.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Spot {

namespace Detail {
class AudioOutput;
class Mixer;
} // namespace Detail

struct AudioConfig {
    bool enabled = true;
    // Opens no hardware output; caller pulls interleaved stereo via Render() (for tests/offline).
    bool manualMix = false;
};

// Thread-safe audio playback and bus mixing. Stays usable as a no-op if no output device is available.
class AudioDevice {
public:
    explicit AudioDevice(const AudioConfig& config = {});
    ~AudioDevice();

    AudioDevice(const AudioDevice&) = delete;
    AudioDevice& operator=(const AudioDevice&) = delete;

    bool HasOutput() const;
    // Pulls interleaved stereo frames at GetSampleRate() when manualMix is true.
    void Render(std::span<float> output);
    std::string_view GetBackendName() const;
    std::uint32_t GetSampleRate() const;

    SoundInstance Play(std::shared_ptr<const Sound> sound, const PlayParams& params = {});
    SoundInstance Play(std::shared_ptr<LiveAudio> live, const PlayParams& params = {});
    SoundInstance Play(std::nullptr_t, const PlayParams& = {}) { return {}; }
    void Stop(SoundInstance instance, float fadeOut = 0.0f);
    void StopAll();

    int GetMaxVoices() const;
    void SetMaxVoices(int count);
    int GetVoiceCount() const;

    bool IsPlaying(SoundInstance instance) const;
    bool IsPaused(SoundInstance instance) const;
    void SetPaused(SoundInstance instance, bool paused);

    void SetVolume(SoundInstance instance, float volume);
    void SetPan(SoundInstance instance, float pan);
    void SetPitch(SoundInstance instance, float pitch);

    float GetMasterVolume() const;
    void SetMasterVolume(float volume);

    // Up to 32 buses total (including Master).
    std::optional<AudioBusId> AddBus(std::string_view name, AudioBusId parent = AudioBusId::Master);
    // Reparents children and voices to the bus's parent; Master cannot be removed.
    bool RemoveBus(AudioBusId bus);
    bool HasBus(AudioBusId bus) const;
    std::optional<AudioBusId> FindBus(std::string_view name) const;
    std::vector<AudioBusId> GetBuses() const;
    std::string GetBusName(AudioBusId bus) const;
    void SetBusName(AudioBusId bus, std::string_view name);
    std::optional<AudioBusId> GetBusParent(AudioBusId bus) const;
    bool SetBusParent(AudioBusId bus, AudioBusId parent);
    float GetBusVolume(AudioBusId bus) const;
    void SetBusVolume(AudioBusId bus, float volume);
    bool IsBusMuted(AudioBusId bus) const;
    void SetBusMuted(AudioBusId bus, bool muted);
    bool IsBusSolo(AudioBusId bus) const;
    void SetBusSolo(AudioBusId bus, bool solo);
    AudioPeak GetBusPeak(AudioBusId bus) const;

private:
    // Declared before the output, so the output stops pulling from the mixer before the mixer is destroyed.
    std::unique_ptr<Detail::Mixer> m_mixer;
    std::unique_ptr<Detail::AudioOutput> m_output;
    bool m_manualMix = false;
};

} // namespace Spot
