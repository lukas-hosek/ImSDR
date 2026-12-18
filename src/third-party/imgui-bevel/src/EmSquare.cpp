// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#include "EmSquare.hpp"
#include <cmath>
#include <cstdint>
#include <cstring>
#include <imgui_internal.h>

namespace bevel::detail
{

namespace
{

// How far the font reaches above and below its baseline, in em
struct EmMetrics
{
	float ascent = 0.0f;
	float descent = 0.0f;
};

// TrueType stores the high byte first
int ReadInt16(const unsigned char* bytes) { return static_cast<int16_t>(bytes[0] << 8 | bytes[1]); }

uint32_t ReadUint32(const unsigned char* bytes)
{
	return static_cast<uint32_t>(bytes[0]) << 24 | static_cast<uint32_t>(bytes[1]) << 16 |
		static_cast<uint32_t>(bytes[2]) << 8 | static_cast<uint32_t>(bytes[3]);
}

const unsigned char* FindTable(const unsigned char* font, const char* tag)
{
	constexpr int kDirectoryStart = 12;
	constexpr int kEntrySize = 16;
	const int tableCount = ReadInt16(font + 4);
	for (int index = 0; index < tableCount; ++index)
	{
		const unsigned char* entry = font + kDirectoryStart + index * kEntrySize;
		if (std::memcmp(entry, tag, 4) == 0)
			return font + ReadUint32(entry + 8);
	}
	return nullptr;
}

EmMetrics ReadMetrics(const ImFontConfig& config)
{
	const auto* font = static_cast<const unsigned char*>(config.FontData);
	const unsigned char* head = FindTable(font, "head");
	const unsigned char* horizontalHeader = FindTable(font, "hhea");
	IM_ASSERT(head != nullptr && horizontalHeader != nullptr && "Not a TrueType font");
	const auto unitsPerEm = static_cast<float>(ReadInt16(head + 18));
	return {static_cast<float>(ReadInt16(horizontalHeader + 4)) / unitsPerEm,
		static_cast<float>(-ReadInt16(horizontalHeader + 6)) / unitsPerEm};
}

#ifdef IMGUI_ENABLE_STB_TRUETYPE

bool InitBaked(ImFontAtlas* atlas, ImFontConfig* source, ImFontBaked* baked, void* loaderData)
{
	if (!ImFontAtlasGetFontLoaderForStbTruetype()->FontBakedInit(atlas, source, baked, loaderData))
		return false;
	// ImGui places the baseline for letters that fit into the line. Larger ones would stand too high, so it moves to
	// where CSS has it: what reaches out of the line does so equally above and below.
	const EmMetrics metrics = ReadMetrics(*source);
	baked->Ascent = std::round(baked->Size * (1.0f + metrics.ascent - metrics.descent) * 0.5f);
	baked->Descent = baked->Ascent - baked->Size;
	return true;
}

const ImFontLoader* EmSquareLoader()
{
	static const ImFontLoader loader = []
	{
		ImFontLoader result = *ImFontAtlasGetFontLoaderForStbTruetype();
		result.Name = "stb_truetype, em square";
		result.FontBakedInit = InitBaked;
		return result;
	}();
	return &loader;
}

#else

// ImGui's default one, which leaves the letters a little too high
const ImFontLoader* EmSquareLoader() { return nullptr; }

#endif

} // namespace

void UseEmSquare(ImFontConfig& config)
{
	const EmMetrics metrics = ReadMetrics(config);
	// ImGui scales a font so that ascent and descent together are as tall as the size. This undoes it for the letters,
	// but not for the line.
	config.ExtraSizeScale = metrics.ascent + metrics.descent;
	config.FontLoader = EmSquareLoader();
}

} // namespace bevel::detail
