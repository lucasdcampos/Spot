#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

namespace Spot {

struct ProfileSample {
    // Must be a string literal or from Profiler::Intern().
    std::string_view name;
    std::uint32_t depth = 0;
    std::chrono::nanoseconds start{};
    std::chrono::nanoseconds duration{};
    // 0 = frame thread; worker threads numbered from 1 in first-seen order.
    std::uint32_t thread = 0;
};

struct ProfileCounter {
    std::string_view name;
    double value = 0.0;
};

struct ProfileFrame {
    std::uint64_t number = 0;
    std::chrono::nanoseconds duration{};
    std::vector<ProfileSample> samples;
    std::size_t droppedSamples = 0;
    std::vector<ProfileCounter> counters;
};

namespace Profiler {

inline constexpr std::size_t MaxFrames = 240;
inline constexpr std::size_t MaxSamplesPerFrame = 8192;

void BeginFrame();
void EndFrame();

bool IsEnabled();
void SetEnabled(bool enabled);

// Returned pointers stay valid until the next BeginFrame().
std::vector<const ProfileFrame*> GetFrames();
void Clear();
// Frame thread only; ignored outside a frame or from other threads.
void Count(std::string_view name, double amount = 1.0);
double GetCounter(const ProfileFrame& frame, std::string_view name);

// Returns a process-lifetime view of name for dynamically named scopes.
std::string_view Intern(std::string_view name);

} // namespace Profiler

namespace Detail {

class ProfileScope {
public:
    explicit ProfileScope(std::string_view name);
    ~ProfileScope();

    ProfileScope(const ProfileScope&) = delete;
    ProfileScope& operator=(const ProfileScope&) = delete;

private:
    std::uint64_t m_frame = 0;
    std::uint32_t m_index = 0;
    bool m_recording = false;
    bool m_otherThread = false;
};

} // namespace Detail

} // namespace Spot

#define SPOT_PROFILE_CONCAT_INNER(a, b) a##b
#define SPOT_PROFILE_CONCAT(a, b) SPOT_PROFILE_CONCAT_INNER(a, b)
#define SPOT_PROFILE_SCOPE(name)                                                                                       \
    const ::Spot::Detail::ProfileScope SPOT_PROFILE_CONCAT(spotProfileScope, __LINE__) {                               \
        name                                                                                                           \
    }
