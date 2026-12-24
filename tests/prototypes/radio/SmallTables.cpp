// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek

// Resamplers with tables that fit into the L1 cache: fewer filters, and a polynomial of a higher order between them.
// Each variant is measured with its memory in several places, as that changes a lot.
#include "Harness.hpp"
#include "ResamplerVariants.hpp"
#include "base/AlignedBuffer.hpp"
#include "base/Simd.hpp"
#include "dsp/FilterDesign.hpp"
#include "dsp/Resampler.hpp"

#include <array>
#include <cmath>
#include <memory>
#include <numbers>

using base::Float8;
using harness::Complex;

constexpr double kStopbandDb = 86;

struct Design
{
	size_t length;
	double cutoff;

	Design(double in, double out, double passband)
	{
		const double stopband = std::min(in, out) - passband;
		length = (static_cast<size_t>(dsp::KaiserLength(kStopbandDb, (stopband - passband) / in)) + 7) / 8 * 8;
		cutoff = (passband + stopband) / 2 / in;
	}

	std::vector<double> Filter(double fraction) const
	{
		std::vector<double> filter(length);
		const double reach = static_cast<double>(length) / 2;
		double sum = 0;
		for (size_t k = 0; k < length; ++k)
		{
			const double distance = static_cast<double>(k) - (reach - 1) - fraction;
			const double angle = 2 * std::numbers::pi * cutoff * distance;
			const double position = std::clamp(distance / reach, -1.0, 1.0);
			filter[k] = (angle == 0 ? 1 : std::sin(angle) / angle) * dsp::KaiserWindow(position, kStopbandDb);
			sum += filter[k];
		}
		for (double& value : filter)
			value /= sum;
		return filter;
	}
};

// kOrder 2: quadratic, 3: cubic. Between the Chebyshev points of each segment.
template <int kFilterBits, int kOrder>
class PolynomialResampler
{
public:
	PolynomialResampler(double in, double out, double passband, size_t maxInput)
		: _step(static_cast<uint64_t>(std::llround(in / out * 0x1p44)))
	{
		const Design design(in, out, passband);
		_length = design.length;
		constexpr size_t kFilters = size_t{1} << kFilterBits;
		_table.Reset(kFilters * (kOrder + 1) * _length);
		std::array<double, kOrder + 1> nodes;
		for (int i = 0; i <= kOrder; ++i)
			nodes[static_cast<size_t>(i)] = std::cos(std::numbers::pi * (2 * i + 1) / (2 * (kOrder + 1)));
		for (size_t f = 0; f < kFilters; ++f)
		{
			std::vector<std::vector<double>> at;
			for (const double node : nodes)
				at.push_back(design.Filter((static_cast<double>(f) + 0.5 + node / 2) / kFilters));
			for (size_t k = 0; k < _length; ++k)
			{
				// Newton's divided differences, then multiplied out to powers of a weight from -1 to 1
				std::array<double, kOrder + 1> d;
				for (size_t i = 0; i < d.size(); ++i)
					d[i] = at[i][k];
				for (size_t order = 1; order < d.size(); ++order)
					for (size_t i = d.size() - 1; i >= order; --i)
						d[i] = (d[i] - d[i - 1]) / (nodes[i] - nodes[i - order]);
				std::array<double, kOrder + 1> powers = {};
				for (size_t i = d.size(); i-- > 0;)
				{
					for (size_t p = d.size() - 1; p > 0; --p)
						powers[p] = powers[p - 1] - nodes[i] * powers[p];
					powers[0] = d[i] - nodes[i] * powers[0];
				}
				for (size_t p = 0; p < powers.size(); ++p)
					_table[f * (kOrder + 1) * _length + k / 8 * 8 * (kOrder + 1) + p * 8 + k % 8] =
						static_cast<float>(powers[p]);
			}
		}
		_real.Reset(_length + maxInput + 256);
		_imaginary.Reset(_length + maxInput + 256);
		_count = _length - 1;
	}

	int Process(std::span<const Complex> input, Complex* output)
	{
		size_t i = 0;
		for (; i + 8 <= input.size(); i += 8)
		{
			const auto [real, imaginary] = SplitRealImaginary(Float8::Load(&input[i]), Float8::Load(&input[i + 4]));
			real.Store(&_real[_count + i]);
			imaginary.Store(&_imaginary[_count + i]);
		}
		for (; i < input.size(); ++i)
		{
			_real[_count + i] = input[i].real();
			_imaginary[_count + i] = input[i].imag();
		}
		_count += input.size();
		const uint64_t end = static_cast<uint64_t>(_count + 1 - std::min(_count + 1, _length)) << 44;
		const size_t results = _position < end ? (end - _position + _step - 1) / _step : 0;
		for (size_t r = 0; r < results; r += 4)
		{
			std::array<Complex, 4> four;
			Four(_position + r * _step, four.data());
			std::copy_n(four.begin(), std::min<size_t>(4, results - r), output + r);
		}
		_position += results * _step;
		const size_t used = std::min(static_cast<size_t>(_position >> 44), _count);
		_position -= static_cast<uint64_t>(used) << 44;
		std::copy(&_real[used], &_real[_count], _real.Data());
		std::copy(&_imaginary[used], &_imaginary[_count], _imaginary.Data());
		_count -= used;
		return static_cast<int>(results);
	}

private:
	void Four(uint64_t position, Complex* results) const
	{
		const size_t length = _length;
		const float* const table = _table.Data();
		const float* const reals = _real.Data();
		const float* const imaginaries = _imaginary.Data();
		std::array<Float8, 4> parts;
		for (Float8& part : parts)
		{
			const size_t index = position >> (44 - kFilterBits) & ((1 << kFilterBits) - 1);
			// From -1 to 1
			const auto rest = static_cast<int32_t>(position >> (44 - kFilterBits - 24) & 0xffffff) - 0x800000;
			const Float8 weight(static_cast<float>(rest) * 0x1p-23f);
			const float* place = table + index * (kOrder + 1) * length;
			const float* real = reals + (position >> 44);
			const float* imaginary = imaginaries + (position >> 44);
			const auto coefficients = [&]
			{
				Float8 value = Float8::Load(place + kOrder * 8);
				for (int p = kOrder - 1; p >= 0; --p)
					value = MultiplyAdd(value, weight, Float8::Load(place + p * 8));
				place += (kOrder + 1) * 8;
				return value;
			};
			Float8 r0, r1, i0, i1;
			size_t k = 0;
			for (; k + 16 <= length; k += 16)
			{
				const Float8 a = coefficients();
				const Float8 b = coefficients();
				r0 = MultiplyAdd(a, Float8::Load(real + k), r0);
				i0 = MultiplyAdd(a, Float8::Load(imaginary + k), i0);
				r1 = MultiplyAdd(b, Float8::Load(real + k + 8), r1);
				i1 = MultiplyAdd(b, Float8::Load(imaginary + k + 8), i1);
			}
			if (k < length)
			{
				const Float8 a = coefficients();
				r0 = MultiplyAdd(a, Float8::Load(real + k), r0);
				i0 = MultiplyAdd(a, Float8::Load(imaginary + k), i0);
			}
			part = AddNeighbours(r0 + r1, i0 + i1);
			position += _step;
		}
		AddHalves(AddNeighbours(parts[0], parts[1]), AddNeighbours(parts[2], parts[3])).Store(results);
	}

	uint64_t _step;
	size_t _length = 0;
	base::AlignedBuffer<float> _table;
	base::AlignedBuffer<float> _real;
	base::AlignedBuffer<float> _imaginary;
	size_t _count = 0;
	uint64_t _position = 0;
};

// The highest error against filters that are calculated exactly for every result
template <class T>
static double ErrorDb(T& resampler, double in, double out, double passband)
{
	const Design design(in, out, passband);
	std::vector<Complex> input(4096);
	uint32_t random = 1;
	for (Complex& value : input)
	{
		const auto next = [&] { return static_cast<float>(static_cast<int32_t>(random = random * 1664525 + 1013904223)) * 0x1p-31f; };
		value = {next(), next()};
	}
	std::vector<Complex> output(static_cast<size_t>(4096 * out / in) + 16);
	const int count = resampler.Process(input, output.data());
	double error = 0;
	double power = 0;
	for (int n = 0; n < count; ++n)
	{
		const double position = n * in / out;
		const auto first = static_cast<int64_t>(position);
		const std::vector<double> filter = design.Filter(position - static_cast<double>(first));
		std::complex<double> sum = 0;
		for (size_t k = 0; k < filter.size(); ++k)
		{
			const int64_t place = first + static_cast<int64_t>(k) - static_cast<int64_t>(filter.size() - 1);
			if (place >= 0)
				sum += filter[k] * std::complex<double>(input[static_cast<size_t>(place)]);
		}
		error += std::norm(std::complex<double>(output[static_cast<size_t>(n)]) - sum);
		power += std::norm(sum);
	}
	return 10 * std::log10(error / power);
}

template <class T>
static void Measure(const char* name, double in, double out, double passband, size_t piece)
{
	constexpr int kPlaces = 9;
	std::vector<double> cycles;
	std::vector<Complex> input(piece, Complex(0.3f, -0.1f));
	std::vector<Complex> output(static_cast<size_t>(static_cast<double>(piece) * out / in) + 16);
	std::vector<std::unique_ptr<std::byte[]>> padding;
	double error = 0;
	for (int place = 0; place < kPlaces; ++place)
	{
		padding.push_back(std::make_unique<std::byte[]>(static_cast<size_t>(place * 7919 % 9000 + 64)));
		T resampler(in, out, passband, 4096);
		if (place == 0)
		{
			T fresh(in, out, passband, 4096);
			error = ErrorDb(fresh, in, out, passband);
		}
		const harness::Counter counter;
		uint64_t start = 0;
		int64_t results = 0;
		for (int i = 0; i < 1200; ++i)
		{
			if (i == 200)
			{
				start = counter.Read();
				results = 0;
			}
			results += resampler.Process(input, output.data());
		}
		cycles.push_back(static_cast<double>(counter.Read() - start) / static_cast<double>(results));
	}
	std::printf("  %-34s %6.1f  %6.1f  %6.1f   %7.1f dB\n", name, harness::Quantile(cycles, 0), harness::Quantile(cycles, 0.5),
		harness::Quantile(cycles, 1), error);
}

int main()
{
	harness::Pin(0);
	const std::array<std::tuple<const char*, double, double, double, size_t>, 4> cases = {{
		{"WFM, 625 to 384 kHz", 625e3, 384e3, 140e3, 256}, {"NFM, 78.125 to 48 kHz", 78'125, 48e3, 20e3, 32},
		{"Slice, 10 to 8 MHz", 10e6, 8e6, 3.6e6, 4096}, {"Audio, 48 to 48 kHz", 48e3, 48e3 * 1.0001, 20e3, 480}}};
	for (const auto& [name, in, out, passband, piece] : cases)
	{
		std::printf("%s, %zu coefficients, cycles per result: best, median and worst place, and error\n", name,
			Design(in, out, passband).length);
		Measure<dsp::Resampler>("128 filters, linear (H)", in, out, passband, piece);
		Measure<variants::BatchResampler<true>>("  its prototype", in, out, passband, piece);
		Measure<PolynomialResampler<5, 2>>("I 32 filters, quadratic", in, out, passband, piece);
		Measure<PolynomialResampler<4, 2>>("I 16 filters, quadratic", in, out, passband, piece);
		Measure<PolynomialResampler<3, 3>>("J 8 filters, cubic", in, out, passband, piece);
		Measure<PolynomialResampler<2, 3>>("J 4 filters, cubic", in, out, passband, piece);
	}
}
