// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek

// What FftColumns.comp and FftRows.comp share: a workgroup does several short transforms side by side, in its shared
// memory (Stockham's algorithm). Each takes two or three stages of radix 4 or 8. An invocation has 16 values at a time,
// the inputs of two butterflies of radix 8 or of four of radix 4.
// The shader that includes it has a buffer named twiddles, with exp(-2 pi i n / size) for n below size.

layout(local_size_x_id = 0) in; // kLength / kHeld * kLanes
layout(constant_id = 1) const uint kFirstRadix = 8;
layout(constant_id = 2) const uint kSecondRadix = 8;
layout(constant_id = 3) const uint kThirdRadix = 1; // 1 without a third stage
layout(constant_id = 4) const uint kLanes = 8; // transforms of a workgroup

const uint kHeld = 16;
const uint kLength = kFirstRadix * kSecondRadix * kThirdRadix;
const uint kLastRadix = kThirdRadix > 1 ? kThirdRadix : kSecondRadix;
// Between two butterflies of an invocation
const uint kStride = kLength / kHeld;

shared vec2 exchanged[kLength * kLanes];

vec2 held[kHeld];
vec2 powers[8];

vec2 Multiply(vec2 a, vec2 b)
{
	return vec2(a.x * b.x - a.y * b.y, a.x * b.y + a.y * b.x);
}

// Times -i
vec2 TurnBack(vec2 a)
{
	return vec2(a.y, -a.x);
}

// Sets powers[i] to exp(-2 pi i * i * step / size) for i from 1 to radix - 1. Looking all of them up would be slower.
void FindPowers(uint step, uint radix)
{
	powers[1] = twiddles.values[step];
	powers[2] = twiddles.values[2 * step];
	powers[3] = Multiply(powers[1], powers[2]);
	if (radix == 8)
	{
		powers[4] = twiddles.values[4 * step];
		powers[5] = Multiply(powers[4], powers[1]);
		powers[6] = Multiply(powers[4], powers[2]);
		powers[7] = Multiply(powers[4], powers[3]);
	}
}

// Transforms these four values, and leaves the results in the same order
void Transform4(uint a, uint b, uint c, uint d)
{
	const vec2 evenSum = held[a] + held[c];
	const vec2 evenDifference = held[a] - held[c];
	const vec2 oddSum = held[b] + held[d];
	const vec2 oddDifference = TurnBack(held[b] - held[d]);
	held[a] = evenSum + oddSum;
	held[b] = evenDifference + oddDifference;
	held[c] = evenSum - oddSum;
	held[d] = evenDifference - oddDifference;
}

// Transforms eight values from begin on, in place
void Transform8(uint begin)
{
	Transform4(begin, begin + 2, begin + 4, begin + 6);
	Transform4(begin + 1, begin + 3, begin + 5, begin + 7);
	const float kHalfRoot = 0.70710678118654752440;
	const vec2 even[4] = {held[begin], held[begin + 2], held[begin + 4], held[begin + 6]};
	const vec2 odd[4] = {
		held[begin + 1],
		Multiply(held[begin + 3], vec2(kHalfRoot, -kHalfRoot)),
		TurnBack(held[begin + 5]),
		Multiply(held[begin + 7], vec2(-kHalfRoot, -kHalfRoot))
	};
	[[unroll]] for (uint i = 0; i < 4; ++i)
	{
		held[begin + i] = even[i] + odd[i];
		held[begin + i + 4] = even[i] - odd[i];
	}
}

// Input i of an invocation's butterfly has to be at held[butterfly * radix + i], and so has result i afterwards
void RunButterflies(uint radix)
{
	if (radix == 8)
	{
		Transform8(0);
		Transform8(8);
	}
	else
	{
		[[unroll]] for (uint begin = 0; begin < kHeld; begin += 4)
			Transform4(begin, begin + 1, begin + 2, begin + 3);
	}
}

// Hands the results of one stage to the next. done is the product of the radices before radix.
void Exchange(uint lane, uint invocation, uint done, uint radix, uint nextRadix)
{
	[[unroll]] for (uint butterfly = 0; butterfly < kHeld / radix; ++butterfly)
	{
		const uint position = invocation + butterfly * kStride;
		const uint begin = position / done * done * radix + position % done;
		[[unroll]] for (uint i = 0; i < radix; ++i)
			exchanged[(begin + i * done) * kLanes + lane] = held[butterfly * radix + i];
	}
	barrier();
	const uint nextDone = done * radix;
	[[unroll]] for (uint butterfly = 0; butterfly < kHeld / nextRadix; ++butterfly)
	{
		const uint position = invocation + butterfly * kStride;
		FindPowers(position % nextDone * (size / (nextDone * nextRadix)), nextRadix);
		[[unroll]] for (uint i = 0; i < nextRadix; ++i)
		{
			const vec2 value = exchanged[(position + i * (kLength / nextRadix)) * kLanes + lane];
			held[butterfly * nextRadix + i] = i == 0 ? value : Multiply(value, powers[i]);
		}
	}
	barrier();
}

// Which of the kLength values of its transform an invocation needs at held[index] before Transform()
uint InputOf(uint invocation, uint index)
{
	return invocation + index / kFirstRadix * kStride + index % kFirstRadix * (kLength / kFirstRadix);
}

// Which frequency it has at held[index] afterwards
uint FrequencyOf(uint invocation, uint index)
{
	return invocation + index / kLastRadix * kStride + index % kLastRadix * (kLength / kLastRadix);
}

void Transform(uint lane, uint invocation)
{
	RunButterflies(kFirstRadix);
	Exchange(lane, invocation, 1, kFirstRadix, kSecondRadix);
	RunButterflies(kSecondRadix);
	if (kThirdRadix > 1)
	{
		Exchange(lane, invocation, kFirstRadix, kSecondRadix, kThirdRadix);
		RunButterflies(kThirdRadix);
	}
}
