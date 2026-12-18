// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#pragma once
#include <algorithm>
#include <span>
#include <string_view>

namespace bevel::detail
{

// For ImGui's text fields, which edit a buffer of a fixed size. A longer text is cut, at the start of a UTF-8
// character.
inline void CopyToBuffer(std::string_view text, std::span<char> buffer)
{
	size_t length = std::min(text.size(), buffer.size() - 1);
	while (length > 0 && length < text.size() && (static_cast<unsigned char>(text[length]) & 0xC0) == 0x80)
		--length;
	std::copy_n(text.data(), length, buffer.data());
	buffer[length] = '\0';
}

} // namespace bevel::detail
