#pragma once

#include <string>
#include <string_view>

namespace Spot {

// These compare and change only ASCII letters, as names, extensions and keywords need; other bytes, such as those of
// other letters in UTF-8, stay as they are.

std::string ToLower(std::string_view text);
bool EqualsIgnoringCase(std::string_view a, std::string_view b);
// Whether the text has the part in it, as search fields match. Every text has the empty part.
bool ContainsIgnoringCase(std::string_view text, std::string_view part);

} // namespace Spot
