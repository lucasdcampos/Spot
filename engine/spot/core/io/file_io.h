#pragma once

#include <cstddef>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Spot {

// The whole file; nothing when it cannot be read.
std::optional<std::vector<std::byte>> ReadFileBytes(const std::filesystem::path& path);
std::optional<std::string> ReadFileText(const std::filesystem::path& path);

// Writes the whole file into a temporary file beside it, which then takes its place, so a write that fails, as on a
// full disk, leaves what the file held before. False when the file could not be written.
bool WriteFileBytes(const std::filesystem::path& path, std::span<const std::byte> bytes);
bool WriteFileText(const std::filesystem::path& path, std::string_view text);

} // namespace Spot
