// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek

// Transforms of 2 to 16 points on registers, and a Stockham transform of LENGTH points in shared memory.
// An invocation always holds HELD values, 8 or 16: one butterfly of radix 16, or two of radix 8, and so on.

vec2 Multiply(vec2 a, vec2 b) { return vec2(a.x * b.x - a.y * b.y, a.x * b.y + a.y * b.x); }
vec2 TurnBack(vec2 a) { return vec2(a.y, -a.x); } // times -i

vec2 v[HELD];

void Radix2(uint a, uint b)
{
	const vec2 difference = v[a] - v[b];
	v[a] += v[b];
	v[b] = difference;
}

// Results in order
void Radix4(uint a, uint b, uint c, uint d)
{
	const vec2 s0 = v[a] + v[c];
	const vec2 d0 = v[a] - v[c];
	const vec2 s1 = v[b] + v[d];
	const vec2 d1 = TurnBack(v[b] - v[d]);
	v[a] = s0 + s1;
	v[b] = d0 + d1;
	v[c] = s0 - s1;
	v[d] = d0 - d1;
}

const float kHalfRoot = 0.70710678118654752440;
const float kCos = 0.92387953251128675613;
const float kSin = 0.38268343236508977173;

void Radix8(uint a)
{
	// Columns of 4 (even and odd values), then 4 pairs
	Radix4(a, a + 2, a + 4, a + 6);
	Radix4(a + 1, a + 3, a + 5, a + 7);
	v[a + 3] = kHalfRoot * vec2(v[a + 3].x + v[a + 3].y, v[a + 3].y - v[a + 3].x);
	v[a + 5] = TurnBack(v[a + 5]);
	v[a + 7] = kHalfRoot * vec2(v[a + 7].y - v[a + 7].x, -v[a + 7].x - v[a + 7].y);
	const vec2 r[8] = {v[a], v[a + 2], v[a + 4], v[a + 6], v[a + 1], v[a + 3], v[a + 5], v[a + 7]};
	[[unroll]] for (uint i = 0; i < 4; ++i)
	{
		v[a + i] = r[i] + r[i + 4];
		v[a + i + 4] = r[i] - r[i + 4];
	}
}

#if HELD == 16
void Radix16()
{
	[[unroll]] for (uint i = 0; i < 4; ++i)
		Radix4(i, i + 4, i + 8, i + 12);
	// v[4 * k + i] times exp(-2 pi i * i * k / 16)
	v[5] = Multiply(v[5], vec2(kCos, -kSin));
	v[6] = kHalfRoot * vec2(v[6].x + v[6].y, v[6].y - v[6].x);
	v[7] = Multiply(v[7], vec2(kSin, -kCos));
	v[9] = kHalfRoot * vec2(v[9].x + v[9].y, v[9].y - v[9].x);
	v[10] = TurnBack(v[10]);
	v[11] = kHalfRoot * vec2(v[11].y - v[11].x, -v[11].x - v[11].y);
	v[13] = Multiply(v[13], vec2(kSin, -kCos));
	v[14] = kHalfRoot * vec2(v[14].y - v[14].x, -v[14].x - v[14].y);
	v[15] = Multiply(v[15], vec2(-kCos, kSin));
	[[unroll]] for (uint i = 0; i < 4; ++i)
		Radix4(4 * i, 4 * i + 1, 4 * i + 2, 4 * i + 3);
	// Now v[4 * i + j] has the frequency i + 4 * j
	[[unroll]] for (uint i = 0; i < 4; ++i)
	{
		[[unroll]] for (uint j = i + 1; j < 4; ++j)
		{
			const vec2 swapped = v[4 * i + j];
			v[4 * i + j] = v[4 * j + i];
			v[4 * j + i] = swapped;
		}
	}
}

#endif

// Butterflies of this radix. Their values follow on from each other in v, so butterfly m has v[m * radix + i].
void Butterflies(uint radix)
{
#if HELD == 16
	if (radix == 16)
		Radix16();
	else
#endif
	if (radix == 8)
	{
		[[unroll]] for (uint i = 0; i < HELD; i += 8)
			Radix8(i);
	}
	else if (radix == 4)
	{
		[[unroll]] for (uint i = 0; i < HELD; i += 4)
			Radix4(i, i + 1, i + 2, i + 3);
	}
	else
	{
		[[unroll]] for (uint i = 0; i < HELD; i += 2)
			Radix2(i, i + 1);
	}
}
