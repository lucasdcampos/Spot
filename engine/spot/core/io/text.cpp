#include "spot/core/io/text.h"

#include <algorithm>
#include <cctype>

namespace Spot {

namespace {

char LowerLetter(char c) {
    return static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
}

} // namespace

std::string ToLower(std::string_view text) {
    std::string lower(text);
    std::ranges::transform(lower, lower.begin(), LowerLetter);
    return lower;
}

bool EqualsIgnoringCase(std::string_view a, std::string_view b) {
    return std::ranges::equal(a, b, {}, LowerLetter, LowerLetter);
}

bool ContainsIgnoringCase(std::string_view text, std::string_view part) {
    return part.empty() || !std::ranges::search(text, part, {}, LowerLetter, LowerLetter).empty();
}

} // namespace Spot
