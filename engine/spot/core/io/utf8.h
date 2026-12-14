#pragma once

#include <cstddef>
#include <string>
#include <string_view>

namespace Spot {

// Replaces bytes that are not valid UTF-8.
inline constexpr char32_t ReplacementCharacter = U'�';

// Decodes UTF-8 into code points. Invalid or truncated sequences become ReplacementCharacter, one per bad byte, so
// the rest of the text still decodes.
std::u32string DecodeUtf8(std::string_view text);
// Adds the code point's bytes to the text.
void AppendUtf8(std::string& text, char32_t codePoint);

// Where the character before the byte index starts, or 0 at the start; and where the character at it ends, or the
// text's size at the end. They step over whole characters, as carets and cuts of text must.
std::size_t GetPreviousCharacter(std::string_view text, std::size_t index);
std::size_t GetNextCharacter(std::string_view text, std::size_t index);

} // namespace Spot
