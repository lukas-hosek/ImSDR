// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <format>
#include <string_view>
#include <utility>

namespace base
{

// UTF-8 text of at most Capacity bytes, stored in place. Processing threads use it, because std::string may allocate.
// Longer text is cut off between two characters.
template <size_t Capacity>
class FixedString final
{
public:
	FixedString() = default;
	FixedString(std::string_view text) { Assign(text); }
	FixedString(const char* text) { Assign(text); }

	template <class... Arguments>
	static FixedString Format(std::format_string<Arguments...> format, Arguments&&... arguments)
	{
		// One byte more than fits, so that Assign() sees where the last character ends
		std::array<char, Capacity + 1> buffer;
		const auto result = std::format_to_n(buffer.data(), buffer.size(), format, std::forward<Arguments>(arguments)...);
		return FixedString(std::string_view(buffer.data(), result.out));
	}

	std::string_view View() const { return {_text.data(), _length}; }
	const char* CString() const { return _text.data(); }
	bool IsEmpty() const { return _length == 0; }
	bool operator==(const FixedString& other) const { return View() == other.View(); }

private:
	void Assign(std::string_view text)
	{
		_length = std::min(text.size(), Capacity);
		if (_length < text.size())
		{
			const auto isContinuation = [](char byte) { return (byte & 0xC0) == 0x80; };
			while (_length > 0 && isContinuation(text[_length]))
				--_length;
		}
		std::copy_n(text.data(), _length, _text.data());
		_text[_length] = '\0';
	}

	std::array<char, Capacity + 1> _text = {};
	size_t _length = 0;
};

} // namespace base
