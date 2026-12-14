#include "spot/core/io/file_io.h"

#include "spot/core/debug/log.h"
#include "spot/core/ids/asset_id.h"
#include "spot/core/io/paths.h"

#include <fstream>
#include <iterator>
#include <system_error>

namespace Spot {

namespace {

// Beside the file, so renaming it over the file stays on one volume, and named apart from any other.
std::filesystem::path GetSiblingPath(const std::filesystem::path& path, std::string_view suffix) {
    const std::string name = "." + AssetId::Generate().ToString() + std::string(suffix);
    return path.parent_path() / (path.filename().native() + Utf8ToPath(name).native());
}

bool Replace(const std::filesystem::path& source, const std::filesystem::path& target) {
    std::error_code error;
    std::filesystem::rename(source, target, error);
    if (!error) {
        return true;
    }
    // Where renaming cannot replace a file, the old one steps aside first, and comes back when the new one cannot
    // take its place. Anything but a file, such as a folder, stays where it is.
    if (!std::filesystem::is_regular_file(target, error)) {
        return false;
    }
    const std::filesystem::path previous = GetSiblingPath(target, ".bak");
    std::filesystem::rename(target, previous, error);
    if (error) {
        return false;
    }
    std::filesystem::rename(source, target, error);
    if (error) {
        std::filesystem::rename(previous, target, error);
        if (error) {
            Log::GetEngineLogger().Error("Could not replace '{}'; what it held is in '{}'", PathToUtf8(target),
                                         PathToUtf8(previous));
        }
        return false;
    }
    std::filesystem::remove(previous, error);
    return true;
}

} // namespace

std::optional<std::vector<std::byte>> ReadFileBytes(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) {
        return std::nullopt;
    }
    const std::streamsize size = file.tellg();
    file.seekg(0);
    std::vector<std::byte> bytes(static_cast<std::size_t>(size));
    file.read(reinterpret_cast<char*>(bytes.data()), size);
    if (!file) {
        return std::nullopt;
    }
    return bytes;
}

std::optional<std::string> ReadFileText(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        return std::nullopt;
    }
    std::string text{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    if (file.bad()) {
        return std::nullopt;
    }
    return text;
}

bool WriteFileBytes(const std::filesystem::path& path, std::span<const std::byte> bytes) {
    const std::filesystem::path temporary = GetSiblingPath(path, ".tmp");
    std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
    file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    // Closed before checking, since what is still buffered can fail to write too.
    file.close();
    if (file && Replace(temporary, path)) {
        return true;
    }
    std::error_code error;
    std::filesystem::remove(temporary, error);
    return false;
}

bool WriteFileText(const std::filesystem::path& path, std::string_view text) {
    return WriteFileBytes(path, std::as_bytes(std::span(text)));
}

} // namespace Spot
