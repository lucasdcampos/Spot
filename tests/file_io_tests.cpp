#include <catch2/catch_test_macros.hpp>

#include "temp_directory.h"

#include <spot.h>

#include <filesystem>
#include <string>

namespace {

std::size_t CountFiles(const std::filesystem::path& directory) {
    std::size_t count = 0;
    for ([[maybe_unused]] const auto& entry : std::filesystem::directory_iterator(directory)) {
        ++count;
    }
    return count;
}

} // namespace

TEST_CASE("Files are written whole and read back", "[core][io]") {
    TempDirectory directory;
    const auto file = directory.GetPath() / "notes.txt";
    REQUIRE(Spot::WriteFileText(file, "first"));
    CHECK(Spot::ReadFileText(file) == "first");

    // Replacing a file leaves only the new one, without the temporary file it was written into.
    REQUIRE(Spot::WriteFileText(file, "second, and longer"));
    CHECK(Spot::ReadFileText(file) == "second, and longer");
    const auto bytes = Spot::ReadFileBytes(file);
    REQUIRE(bytes);
    CHECK(bytes->size() == std::string("second, and longer").size());
    CHECK(CountFiles(directory.GetPath()) == 1);

    CHECK_FALSE(Spot::ReadFileText(directory.GetPath() / "missing.txt"));
    CHECK_FALSE(Spot::ReadFileBytes(directory.GetPath() / "missing.txt"));
}

TEST_CASE("A write that fails leaves what was there", "[core][io]") {
    TempDirectory directory;
    // A folder where the file would go cannot be replaced, and stays, with nothing left beside it.
    const auto blocked = directory.GetPath() / "blocked.txt";
    std::filesystem::create_directory(blocked);
    CHECK_FALSE(Spot::WriteFileText(blocked, "text"));
    CHECK(std::filesystem::is_directory(blocked));
    CHECK(CountFiles(directory.GetPath()) == 1);

    // Nor can a file be written into a folder that does not exist.
    CHECK_FALSE(Spot::WriteFileText(directory.GetPath() / "missing" / "file.txt", "text"));
}
