// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek

// Variants of the phase tracker's two halves, for chunks of 1024 symbols in blocks of 64

#include "Harness.hpp"
#include "base/AlignedBuffer.hpp"
#include "base/Simd.hpp"
#include "dsp/PhaseTracker.hpp"

#include <array>
#include <cmath>
#include <complex>
#include <numbers>
#include <random>

using base::Float8;
using Complex = std::complex<float>;

constexpr size_t kBlock = 64;
constexpr size_t kChunk = 1024;
constexpr size_t kBlocks = kChunk / kBlock;
constexpr size_t kSymbols = 170 * kChunk;

std::array<double, kBlocks> phases;
std::array<std::complex<double>, kBlocks + 1> sums;

// Measuring

std::complex<double> PowersNow(const Complex* block)
{
	Float8 sum;
	for (size_t i = 0; i < kBlock; i += 4)
	{
		const Float8 values = Float8::Load(block + i);
		const Float8 squares = ComplexMultiply(values, values);
		sum += ComplexMultiply(squares, squares);
	}
	return -std::complex<double>(sum.ComplexSum());
}

// Real and imaginary parts apart, in whatever order, as they are only added up
template <size_t kSums>
std::complex<double> PowersApart(const Complex* block)
{
	std::array<Float8, kSums> reals, imaginaries;
	for (size_t i = 0; i < kBlock; i += 8 * kSums)
	{
		for (size_t s = 0; s < kSums; ++s)
		{
			const __m256 a = _mm256_loadu_ps(reinterpret_cast<const float*>(block + i + 8 * s));
			const __m256 b = _mm256_loadu_ps(reinterpret_cast<const float*>(block + i + 8 * s + 4));
			const Float8 re(_mm256_shuffle_ps(a, b, 0b10001000)), im(_mm256_shuffle_ps(a, b, 0b11011101));
			const Float8 real(_mm256_fmsub_ps(re.Value(), re.Value(), (im * im).Value()));
			const Float8 half = re * im; // of the imaginary part
			const Float8 twice = half + half;
			reals[s] = Float8(_mm256_fnmadd_ps(twice.Value(), twice.Value(), MultiplyAdd(real, real, reals[s]).Value()));
			imaginaries[s] = MultiplyAdd(real, half, imaginaries[s]);
		}
	}
	for (size_t s = 1; s < kSums; ++s)
	{
		reals[0] += reals[s];
		imaginaries[0] += imaginaries[s];
	}
	return {-double(reals[0].Sum()), -4 * double(imaginaries[0].Sum())};
}

template <class Powers>
void AddUp(const Complex* symbols, Powers&& powers)
{
	for (size_t block = 0; block < kBlocks; ++block)
		sums[block + 1] = sums[block] + powers(symbols + block * kBlock);
}

std::complex<double> SumAround(size_t block)
{
	return sums[std::min(block + 5, kBlocks)] - sums[block - std::min<size_t>(block, 4)];
}

void AnglesNow()
{
	double last = 0;
	for (size_t block = 0; block < kBlocks; ++block)
	{
		constexpr double kTurn = 2 * std::numbers::pi;
		const double phase = std::arg(SumAround(block));
		last = block == 0 ? phase : last + std::remainder(phase - last, kTurn);
		phases[block] = last / 4;
	}
}

template <bool kIsVector>
void AnglesNearest()
{
	std::array<float, kBlocks> angles;
	if constexpr (kIsVector)
	{
		std::array<float, kBlocks> re, im;
		for (size_t block = 0; block < kBlocks; ++block)
		{
			const std::complex<double> sum = SumAround(block);
			re[block] = static_cast<float>(sum.real());
			im[block] = static_cast<float>(sum.imag());
		}
		for (size_t i = 0; i < kBlocks; i += 8)
			Angle(Float8::Load(&re[i]), Float8::Load(&im[i])).Store(&angles[i]);
	}
	double last = 0;
	for (size_t block = 0; block < kBlocks; ++block)
	{
		const double phase = kIsVector ? static_cast<double>(angles[block]) : std::arg(SumAround(block));
		constexpr double kTurn = 2 * std::numbers::pi;
		last = block == 0 ? phase : phase - kTurn * std::nearbyint((phase - last) / kTurn);
		phases[block] = last / 4;
	}
}

// Turning. The steps between two symbols are at most a quarter of pi in 64, so a few terms of the series are exact

std::complex<double> SmallTurn(double angle)
{
	const double square = angle * angle;
	return {1 - square / 2 * (1 - square / 12 * (1 - square / 30)), angle * (1 - square / 6 * (1 - square / 20))};
}

// use(where, factors) for every kVectors vectors
template <size_t kVectors, class Use>
inline void TurnPart(size_t begin, size_t count, std::complex<double> first, double step, Use&& use)
{
	std::array<Complex, 4 * kVectors> start;
	for (size_t i = 0; i < start.size(); ++i)
		start[i] = Complex(first * SmallTurn(static_cast<double>(i) * step));
	const Complex next(SmallTurn(static_cast<double>(4 * kVectors) * step));
	const Float8 nextReal(next.real()), nextImaginary(next.imag());
	std::array<Float8, kVectors> factors;
	for (size_t v = 0; v < kVectors; ++v)
		factors[v] = Float8::Load(&start[4 * v]);
	for (size_t i = 0; i < count; i += 4 * kVectors)
	{
#pragma GCC unroll 8
		for (size_t v = 0; v < kVectors; ++v)
		{
			use(begin + i + 4 * v, factors[v]);
			factors[v] = ComplexMultiply(factors[v], nextReal, nextImaginary);
		}
	}
}

template <size_t kVectors, class Use>
void TurnAll(Use&& use)
{
	std::complex<double> unit = std::polar(1.0, phases[0]);
	TurnPart<kVectors>(0, kBlock / 2, unit, 0, use);
	for (size_t block = 0; block + 1 < kBlocks; ++block)
	{
		TurnPart<kVectors>(block * kBlock + kBlock / 2, kBlock, unit, (phases[block + 1] - phases[block]) / kBlock, use);
		unit = std::polar(1.0, phases[block + 1]);
	}
	TurnPart<kVectors>(kChunk - kBlock / 2, kBlock / 2, unit, 0, use);
}

inline Float8 TimesConjugate(Float8 a, Float8 b)
{
	return ComplexMultiplyConjugate(a, Float8(_mm256_moveldup_ps(b.Value())), Float8(_mm256_movehdup_ps(b.Value())));
}

template <size_t kVectors>
void TurnBack(const Complex* in, Complex* out)
{
	TurnAll<kVectors>([=](size_t i, Float8 factor) { TimesConjugate(Float8::Load(in + i), factor).Store(out + i); });
}

// The decisions are +-1 +-i, so multiplying them by the factor is only changing signs
template <size_t kVectors>
void Decide(const Complex* in, Complex* out)
{
	TurnAll<kVectors>([=](size_t i, Float8 factor)
	{
		const __m256 steady = TimesConjugate(Float8::Load(in + i), factor).Value();
		const __m256 signs = _mm256_and_ps(steady, _mm256_set1_ps(-0.0f));
		const Float8 real(_mm256_xor_ps(factor.Value(), _mm256_moveldup_ps(signs)));
		const Float8 imaginary(_mm256_xor_ps(factor.Value(), _mm256_movehdup_ps(signs)));
		AddTimesI(real, imaginary).Store(out + i);
	});
}

// Each factor from its place alone, so that no multiplication waits for another one. Eight symbols at once, with real
// and imaginary parts apart.
constexpr auto kOffsets = []
{
	std::array<float, kBlock> offsets;
	for (size_t i = 0; i < kBlock; ++i)
		offsets[i] = static_cast<float>(i) - kBlock / 2.0f;
	return offsets;
}();

template <bool kDecides>
inline void DirectPart(const Complex* in, Complex* out, size_t count, double phase, float step)
{
	const std::complex<double> unit = std::polar(1.0, phase);
	const Float8 unitReal(static_cast<float>(unit.real())), unitImaginary(static_cast<float>(unit.imag()));
	const __m256 signBit = _mm256_set1_ps(-0.0f);
	for (size_t i = 0; i < count; i += 8)
	{
		const Float8 angle = Float8::Load(&kOffsets[i]) * Float8(step);
		const Float8 square = angle * angle;
		const Float8 sine = angle * MultiplyAdd(square, MultiplyAdd(square, Float8(1 / 120.0f), Float8(-1 / 6.0f)), Float8(1));
		const Float8 cosine = MultiplyAdd(square, MultiplyAdd(square, MultiplyAdd(square, Float8(-1 / 720.0f), Float8(1 / 24.0f)), Float8(-0.5f)), Float8(1));
		const Float8 c(_mm256_fmsub_ps(cosine.Value(), unitReal.Value(), (sine * unitImaginary).Value()));
		const Float8 s = MultiplyAdd(cosine, unitImaginary, sine * unitReal);
		// The parts stay in the order that the unpacking below turns back
		const __m256 a = _mm256_loadu_ps(reinterpret_cast<const float*>(in + i));
		const __m256 b = _mm256_loadu_ps(reinterpret_cast<const float*>(in + i + 4));
		const __m256 lower = _mm256_permute2f128_ps(a, b, 0x20), upper = _mm256_permute2f128_ps(a, b, 0x31);
		const Float8 re(_mm256_shuffle_ps(lower, upper, 0b10001000)), im(_mm256_shuffle_ps(lower, upper, 0b11011101));
		Float8 real = MultiplyAdd(re, c, im * s);
		Float8 imaginary(_mm256_fmsub_ps(im.Value(), c.Value(), (re * s).Value()));
		if constexpr (kDecides)
		{
			const __m256 realSign = _mm256_and_ps(real.Value(), signBit), imaginarySign = _mm256_and_ps(imaginary.Value(), signBit);
			real = Float8(_mm256_xor_ps(c.Value(), realSign)) - Float8(_mm256_xor_ps(s.Value(), imaginarySign));
			imaginary = Float8(_mm256_xor_ps(s.Value(), realSign)) + Float8(_mm256_xor_ps(c.Value(), imaginarySign));
		}
		const __m256 outer = _mm256_unpacklo_ps(real.Value(), imaginary.Value()), inner = _mm256_unpackhi_ps(real.Value(), imaginary.Value());
		_mm256_storeu_ps(reinterpret_cast<float*>(out + i), _mm256_permute2f128_ps(outer, inner, 0x20));
		_mm256_storeu_ps(reinterpret_cast<float*>(out + i + 4), _mm256_permute2f128_ps(outer, inner, 0x31));
	}
}

template <bool kDecides>
void Direct(const Complex* in, Complex* out)
{
	DirectPart<kDecides>(in, out, kBlock / 2, phases[0], 0);
	for (size_t block = 0; block + 1 < kBlocks; ++block)
	{
		const size_t begin = block * kBlock + kBlock / 2;
		DirectPart<kDecides>(in + begin, out + begin, kBlock, (phases[block] + phases[block + 1]) / 2,
			static_cast<float>((phases[block + 1] - phases[block]) / kBlock));
	}
	DirectPart<kDecides>(in + kChunk - kBlock / 2, out + kChunk - kBlock / 2, kBlock / 2, phases[kBlocks - 1], 0);
}

int main()
{
	std::minstd_rand random;
	std::normal_distribution<float> noise(0, 0.3f);
	base::AlignedBuffer<Complex> symbols(kSymbols), out(kSymbols), other(kSymbols);
	for (size_t i = 0; i < kSymbols; ++i)
	{
		symbols[i] = Complex(random() & 64 ? 1 : -1, random() & 64 ? 1 : -1) * std::polar(1.0f, 0.4f + 4e-4f * static_cast<float>(i % 20'000))
			+ Complex(noise(random), noise(random));
	}
	const auto all = [&](auto&& use)
	{
		return [&, use] { for (size_t c = 0; c < kSymbols; c += 4 * kChunk) use(&symbols[c], &out[c]); };
	};
	const double units = std::ceil(kSymbols / (4.0 * kChunk)) * kChunk;
	dsp::PhaseTracker now(4, kBlock, 4, kSymbols);
	const auto decideNow = [&](const Complex* in, Complex* result)
	{
		std::copy_n(in, kChunk, result);
		const std::span<Complex> part(result, kChunk);
		now.TurnBack(part);
		for (Complex& symbol : part)
			symbol = {std::copysign(1.0f, symbol.real()), std::copysign(1.0f, symbol.imag())};
		now.TurnAgain(part);
	};
	now.Measure({symbols.Data(), kChunk}, {});
	AddUp(symbols.Data(), PowersApart<2>);
	AnglesNearest<true>();
	decideNow(symbols.Data(), out.Data());
	Decide<2>(symbols.Data(), other.Data());
	float worst = 0;
	for (size_t i = 0; i < kChunk; ++i)
		worst = std::max(worst, std::abs(out[i] - other[i]));
	Direct<true>(symbols.Data(), other.Data());
	for (size_t i = 0; i < kChunk; ++i)
		worst = std::max(worst, std::abs(out[i] - other[i]));
	std::printf("the decisions differ by %g at most\n\n", static_cast<double>(worst));

	harness::Compare("measuring, for each symbol", {
		{"now", all([&](auto in, auto) { now.Measure({in, kChunk}, {}); })},
		{"  the same as a copy", all([](auto in, auto) { AddUp(in, PowersNow); AnglesNow(); })},
		{"nearest instead of remainder", all([](auto in, auto) { AddUp(in, PowersNow); AnglesNearest<false>(); })},
		{"angles as vectors", all([](auto in, auto) { AddUp(in, PowersNow); AnglesNearest<true>(); })},
		{"and real and imaginary parts apart, 1 sum", all([](auto in, auto) { AddUp(in, PowersApart<1>); AnglesNearest<true>(); })},
		{"2 sums", all([](auto in, auto) { AddUp(in, PowersApart<2>); AnglesNearest<true>(); })},
		{"4 sums", all([](auto in, auto) { AddUp(in, PowersApart<4>); AnglesNearest<true>(); })},
	}, units);
	harness::Compare("turning back, for each symbol", {
		{"now", all([&](auto, auto out) { now.TurnBack({out, kChunk}); })},
		{"one sine for each block, 1 vector", all([](auto in, auto out) { TurnBack<1>(in, out); })},
		{"2 vectors", all([](auto in, auto out) { TurnBack<2>(in, out); })},
		{"4 vectors", all([](auto in, auto out) { TurnBack<4>(in, out); })},
		{"each factor from its place", all([](auto in, auto out) { Direct<false>(in, out); })},
	}, units);
	harness::Compare("deciding, for each symbol", {
		{"now: back, signs, again", all(decideNow)},
		{"one pass, 1 vector", all([](auto in, auto out) { Decide<1>(in, out); })},
		{"2 vectors", all([](auto in, auto out) { Decide<2>(in, out); })},
		{"4 vectors", all([](auto in, auto out) { Decide<4>(in, out); })},
		{"one pass, each factor from its place", all([](auto in, auto out) { Direct<true>(in, out); })},
	}, units);
}
