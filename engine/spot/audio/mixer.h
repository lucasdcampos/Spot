#pragma once

#include "spot/audio/frame_source.h"
#include "spot/audio/live_audio.h"
#include "spot/audio/playback.h"
#include "spot/audio/sound.h"
#include "spot/audio/sound_stream.h"
#include "spot/core/memory/spsc_queue.h"

#include <array>
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace Spot::Detail {

// Lock-free on the audio thread: game-side calls push changes via SpscQueue and Mix() returns ended voice ids for
// the game side to release. Streamed sounds decode ahead on a background thread (or via UpdateStreams() in tests).
class Mixer {
public:
    static constexpr std::size_t MaxBuses = 32;

    explicit Mixer(std::uint32_t sampleRate, bool streamThread = true);
    ~Mixer();

    Mixer(const Mixer&) = delete;
    Mixer& operator=(const Mixer&) = delete;

    std::uint32_t GetSampleRate() const { return m_sampleRate; }

    // Short fade to prevent clicks when stopping, pausing, or ramping volume/pan.
    static constexpr float ClickFadeSeconds = 0.005f;
    static constexpr int DefaultMaxVoices = 64;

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

    void UpdateStreams();

    // Audio thread entry point: never allocates or frees.
    void Mix(std::span<float> output);

private:
    static constexpr std::size_t ChunkFrames = 256;
    static constexpr std::size_t MaxRenderVoices = 1024;

    struct Voice {
        const Sound* sound = nullptr;
        std::uint32_t id = 0;
        PlayParams params = {};
        double position = 0.0;
        bool pauseRequested = false;
        bool paused = false;
        bool stopping = false;
        bool ended = false;
        FrameSource* stream = nullptr;
        std::uint32_t sampleRate = 0;
        std::array<float, 2> frame0 = {};
        std::array<float, 2> frame1 = {};
        std::uint64_t streamFrame = 0;
        int streamTail = 0;
        float leftGain = 0.0f;
        float rightGain = 0.0f;
        float fade = 1.0f;
        float fadeStep = 0.0f;
    };

    struct GameVoice {
        std::uint32_t id = 0;
        std::shared_ptr<const Sound> sound = {};
        std::shared_ptr<SoundStream> stream = {};
        std::shared_ptr<LiveAudio> live = {};
        PlayParams params = {};
        bool pauseRequested = false;
        bool stopping = false;
        bool ended = false;
    };

    struct GameBus {
        bool used = false;
        std::string name;
        std::size_t parent = 0;
        float volume = 1.0f;
        bool muted = false;
        bool solo = false;
    };

    enum class CommandType : std::uint8_t { Start, Stop, SetPaused, SetParams, SetBus };
    struct Command {
        CommandType type = CommandType::Start;
        std::uint32_t id = 0;
        PlayParams params = {};
        const Sound* sound = nullptr;
        FrameSource* stream = nullptr;
        std::uint32_t sampleRate = 0;
        float value = 0.0f;
        bool flag = false;
        bool muted = false;
        bool solo = false;
        std::size_t parent = 0;
    };

    struct Bus {
        bool used = false;
        std::size_t parent = 0;
        float volume = 1.0f;
        bool muted = false;
        bool solo = false;
        bool soloSilenced = false;
        float gain = 1.0f;
    };

    GameVoice* FindVoice(SoundInstance instance);
    SoundInstance Start(GameVoice played, FrameSource* source, std::uint32_t sampleRate, const PlayParams& params);
    const GameVoice* FindVoice(SoundInstance instance) const;
    Voice* FindRenderVoice(std::uint32_t id);
    void Send(const Command& command);
    void SendBus(std::size_t slot);
    void CollectEnded() const;
    void ApplyCommands();
    void MixVoice(Voice& voice, std::span<float> output, float gain) const;
    bool StepEnvelope(Voice& voice, float leftTarget, float rightTarget) const;
    static bool ReadStreamFrame(Voice& voice, std::array<float, 2>& frame);
    static void AdvanceStream(Voice& voice);
    void RunStreamThread();
    void StopVoice(GameVoice& voice, float fadeOut);
    float GetFadeStep(float seconds) const;
    void ApplyBusGain(Bus& bus, std::span<float> samples) const;
    const GameBus* FindBusSlot(AudioBusId bus) const;
    GameBus* FindBusSlot(AudioBusId bus);
    void UpdateBusOrder();
    std::span<float> GetBusBuffer(std::size_t slot, std::size_t samples);

    std::uint32_t m_sampleRate;
    mutable std::mutex m_mutex;
    mutable std::vector<GameVoice> m_gameVoices;
    std::array<GameBus, MaxBuses> m_gameBuses;
    std::uint32_t m_nextId = 1;
    int m_maxVoices = DefaultMaxVoices;
    SpscQueue<Command, 8192> m_commands;
    mutable SpscQueue<std::uint32_t, 2048> m_ended;
    std::vector<Voice> m_voices;
    std::array<Bus, MaxBuses> m_buses;
    // Non-master buses ordered deepest-first so mixing accumulates child -> parent.
    std::vector<std::size_t> m_busOrder;
    std::vector<float> m_busBuffers;
    std::array<std::atomic<float>, MaxBuses * 2> m_peaks;

    // Separate from m_mutex so stream decoding never blocks game/mixing calls.
    std::mutex m_streamsMutex;
    std::vector<std::weak_ptr<SoundStream>> m_streams;
    bool m_useStreamThread;
    bool m_stopStreams = false;
    std::condition_variable m_streamsChanged;
    std::thread m_streamThread;
};

} // namespace Spot::Detail
