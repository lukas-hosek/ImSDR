// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek

// What libairspy 1.0.10 does with the samples before it hands them over, compiled like Debian's package: -O2, no AVX

#include <stdint.h>

void LibraryUnpack(const uint32_t* input, uint16_t* output, int length)
{
	int i, j;
	for (i = 0, j = 0; j < length; i += 3, j += 8)
	{
		output[j + 0] = (input[i] >> 20) & 0xfff;
		output[j + 1] = (input[i] >> 8) & 0xfff;
		output[j + 2] = ((input[i] & 0xff) << 4) | ((input[i + 1] >> 28) & 0xf);
		output[j + 3] = ((input[i + 1] & 0xfff0000) >> 16);
		output[j + 4] = ((input[i + 1] & 0xfff0) >> 4);
		output[j + 5] = ((input[i + 1] & 0xf) << 8) | ((input[i + 2] & 0xff000000) >> 24);
		output[j + 6] = ((input[i + 2] >> 12) & 0xfff);
		output[j + 7] = ((input[i + 2] & 0xfff));
	}
}

void LibraryConvert(const uint16_t* src, int16_t* dest, int count)
{
	int i;
	for (i = 0; i < count; i += 4)
	{
		dest[i + 0] = (src[i + 0] - 2048) << 4;
		dest[i + 1] = (src[i + 1] - 2048) << 4;
		dest[i + 2] = (src[i + 2] - 2048) << 4;
		dest[i + 3] = (src[i + 3] - 2048) << 4;
	}
}
