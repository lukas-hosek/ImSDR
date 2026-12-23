// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

// Moving a channel to 0 Hz and dividing the sample rate by a power of two
#include "base/AlignedBuffer.hpp"
#include "base/Simd.hpp"
#include "dsp/FilterDesign.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstdint>
#include <numbers>
#include <span>
#include <utility>
#include <vector>

namespace variants
{

using base::Float8;
using Complex = std::complex<float>;

constexpr double kDecimatorStopbandDb = 86;

inline __m256 LoadComplex(const Complex* source) { return _mm256_loadu_ps(reinterpret_cast<const float*>(source)); }
inline void StoreComplex(Complex* destination, __m256 value)
{
	_mm256_storeu_ps(reinterpret_cast<float*>(destination), value);
}
inline __m256 SwapParts(__m256 value) { return _mm256_permute_ps(value, 0b10110001); }

inline Complex RotationOf(uint64_t phase)
{
	const double angle = static_cast<double>(phase) * 0x1p-64 * 2 * std::numbers::pi;
	return {static_cast<float>(std::cos(angle)), static_cast<float>(std::sin(angle))};
}

inline uint64_t PhaseOf(double turns) { return static_cast<uint64_t>((turns - std::floor(turns)) * 0x1p64); }

// The sums of the four complex numbers in each of a, b, c and d
inline __m256 ComplexSums(__m256 a, __m256 b, __m256 c, __m256 d)
{
	const auto addPairs = [](__m256 x, __m256 y)
	{
		const __m256d first = _mm256_castps_pd(x);
		const __m256d second = _mm256_castps_pd(y);
		return _mm256_add_ps(_mm256_castpd_ps(_mm256_unpacklo_pd(first, second)),
			_mm256_castpd_ps(_mm256_unpackhi_pd(first, second)));
	};
	const __m256 ab = addPairs(a, b);
	const __m256 cd = addPairs(c, d);
	return _mm256_add_ps(_mm256_permute2f128_ps(ab, cd, 0x20), _mm256_permute2f128_ps(ab, cd, 0x31));
}

// The rotations are kept with their real and imaginary parts each twice in a row, which saves two of three shuffles
class FastShifter
{
public:
	explicit FastShifter(double sampleRate) : _sampleRate(sampleRate), _real(2 * kPiece), _imaginary(2 * kPiece)
	{
		SetShift(0);
	}

	void SetShift(double hz)
	{
		_step = PhaseOf(hz / _sampleRate);
		_pieceTurn = std::polar(1.0, static_cast<double>(kPiece * _step) * 0x1p-64 * 2 * std::numbers::pi);
		for (size_t i = 0; i < kPiece; ++i)
		{
			const Complex rotation = RotationOf(i * _step);
			_real[2 * i] = _real[2 * i + 1] = rotation.real();
			_imaginary[2 * i] = _imaginary[2 * i + 1] = rotation.imag();
		}
	}

	void Process(std::span<const Complex> input, Complex* output)
	{
		// Exact at the start of each call, and then turned on in double precision, as a sine takes long
		const double angle = static_cast<double>(_phase) * 0x1p-64 * 2 * std::numbers::pi;
		double real = std::cos(angle);
		double imaginary = std::sin(angle);
		while (!input.empty())
		{
			const size_t count = std::min(input.size(), kPiece);
			const Complex first(static_cast<float>(real), static_cast<float>(imaginary));
			const double nextReal = real * _pieceTurn.real() - imaginary * _pieceTurn.imag();
			imaginary = real * _pieceTurn.imag() + imaginary * _pieceTurn.real();
			real = nextReal;
			const __m256 firstReal = _mm256_set1_ps(first.real());
			const __m256 firstImaginary = _mm256_set1_ps(first.imag());
			// In variables of their own: the compiler has to assume that storing results changes the members
			const float* const reals = _real.Data();
			const float* const imaginaries = _imaginary.Data();
			const auto shift = [=](const Complex* from, size_t i, Complex* to)
			{
				const __m256 real = _mm256_load_ps(reals + 2 * i);
				const __m256 imaginary = _mm256_load_ps(imaginaries + 2 * i);
				const __m256 turnReal =
					_mm256_fmsub_ps(real, firstReal, _mm256_mul_ps(imaginary, firstImaginary));
				const __m256 turnImaginary =
					_mm256_fmadd_ps(real, firstImaginary, _mm256_mul_ps(imaginary, firstReal));
				const __m256 value = LoadComplex(from);
				StoreComplex(to,
					_mm256_fmaddsub_ps(value, turnReal, _mm256_mul_ps(SwapParts(value), turnImaginary)));
			};
			const Complex* const from = input.data();
			size_t i = 0;
			for (; i + 4 <= count; i += 4)
				shift(from + i, i, output + i);
			if (i < count)
			{
				std::array<Complex, 4> last = {};
				std::copy_n(&input[i], count - i, last.begin());
				shift(last.data(), i, last.data());
				std::copy_n(last.begin(), count - i, output + i);
			}
			_phase += count * _step;
			input = input.subspan(count);
			output += count;
		}
	}

private:
	static constexpr size_t kPiece = 256;
	double _sampleRate;
	std::complex<double> _pieceTurn;
	uint64_t _phase = 0;
	uint64_t _step = 0;
	base::AlignedBuffer<float> _real;
	base::AlignedBuffer<float> _imaginary;
};

// The baseline's method, with kVectors vectors of results at once
template <size_t kVectors>
class WideHalfband
{
public:
	WideHalfband(double passband, size_t maxInput)
		: _coefficients(dsp::DesignHalfband(passband, kDecimatorStopbandDb)), _count(_coefficients.size()),
		  _even(2 * _count + maxInput / 2 + 32), _odd(2 * _count + maxInput / 2 + 32), _evens(_count - 1),
		  _odds(2 * _count - 1)
	{
	}
	size_t CoefficientCount() const { return _count; }

	size_t Process(std::span<const Complex> input, Complex* output)
	{
		size_t i = 0;
		if (_isNextOdd && !input.empty())
			_odd[_odds++] = input[i++];
		const Complex* const from = input.data();
		Complex* evenEnd = &_even[_evens];
		Complex* oddEnd = &_odd[_odds];
		const size_t whole = i + (input.size() - i) / 8 * 8;
		_evens += (whole - i) / 2;
		_odds += (whole - i) / 2;
		for (; i < whole; i += 8, evenEnd += 4, oddEnd += 4)
		{
			const auto [even, odd] = SplitEvenOdd(Float8::Load(from + i), Float8::Load(from + i + 4));
			even.Store(evenEnd);
			odd.Store(oddEnd);
		}
		for (; i + 2 <= input.size(); i += 2)
		{
			_even[_evens++] = input[i];
			_odd[_odds++] = input[i + 1];
		}
		if (i < input.size())
			_even[_evens++] = input[i];
		_isNextOdd = (static_cast<size_t>(_isNextOdd) + input.size()) % 2 != 0;

		const size_t results = _odds - (2 * _count - 1);
		// Results are written over the input only behind what was read, so whole vectors may be stored
		size_t position = 0;
		for (; position + 4 * kVectors <= results; position += 4 * kVectors)
			Calculate(position, output + position, std::make_index_sequence<kVectors>());
		for (; position < results; position += 4)
		{
			std::array<Complex, 4> last;
			Calculate(position, last.data(), std::make_index_sequence<1>());
			std::copy_n(last.begin(), std::min<size_t>(4, results - position), output + position);
		}
		std::copy(&_even[results], &_even[_evens], _even.Data());
		std::copy(&_odd[results], &_odd[_odds], _odd.Data());
		_evens -= results;
		_odds -= results;
		return results;
	}

private:
	template <size_t... v>
	void Calculate(size_t position, Complex* output, std::index_sequence<v...>) const
	{
		const Complex* const middle = &_odd[position + _count];
		const Complex* const even = &_even[position];
		const float* const coefficients = _coefficients.data();
		const size_t count = _count;
		const __m256 half = _mm256_set1_ps(0.5f);
		__m256 sums[] = {_mm256_mul_ps(half, LoadComplex(even + 4 * v))...};
		for (size_t k = 0; k < count; ++k)
		{
			const __m256 coefficient = _mm256_broadcast_ss(coefficients + k);
			((sums[v] = _mm256_fmadd_ps(coefficient,
				  _mm256_add_ps(LoadComplex(middle + k + 4 * v), LoadComplex(middle - 1 - k + 4 * v)), sums[v])),
				...);
		}
		(StoreComplex(output + 4 * v, sums[v]), ...);
	}

	std::vector<float> _coefficients;
	size_t _count;
	base::AlignedBuffer<Complex> _even;
	base::AlignedBuffer<Complex> _odd;
	size_t _evens;
	size_t _odds;
	bool _isNextOdd = false;
};

inline std::vector<double> DesignLowpass(double passband, double stopband, size_t multiple)
{
	const size_t shortest =
		static_cast<size_t>(dsp::KaiserLength(kDecimatorStopbandDb, stopband - passband));
	const size_t length = (shortest + multiple - 1) / multiple * multiple;
	std::vector<double> response(length);
	double sum = 0;
	for (size_t i = 0; i < length; ++i)
	{
		const double distance = static_cast<double>(i) - static_cast<double>(length - 1) / 2;
		const double angle = std::numbers::pi * (passband + stopband) * distance;
		response[i] = (angle == 0 ? 1 : std::sin(angle) / angle)
			* dsp::KaiserWindow(distance / (static_cast<double>(length) / 2), kDecimatorStopbandDb);
		sum += response[i];
	}
	for (double& value : response)
		value /= sum;
	return response;
}

// Like DesignLowpass, but suppresses only what is folded onto the passband when the rate is divided by factor. What
// lies between is free, as later filters take it away. That needs about 40% fewer coefficients.
// The least square error over the bands, weighed so that the shortest filter that keeps to the limits comes out.
class FreeGapDesign
{
public:
	static std::vector<double> Design(size_t factor, double passband, size_t multiple)
	{
		constexpr double kStopbandDb = -84;
		constexpr double kRippleDb = 0.01;
		for (size_t length = multiple; length < 400; length += multiple)
			for (const double weight : {1.0, 10.0, 100.0, 1000.0})
			{
				const FreeGapDesign design(factor, passband, length, weight);
				if (design.HighestInStopbands() < kStopbandDb && design.Ripple() < kRippleDb)
					return design._response;
			}
		return {};
	}

private:
	FreeGapDesign(size_t factor, double passband, size_t length, double stopWeight)
		: _factor(factor), _passband(passband), _response(length)
	{
		constexpr double kGapWeight = 1e-7; // keeps the solution small where nothing is asked of it
		const size_t count = (length + 1) / 2;
		const auto place = [length](size_t i) { return static_cast<double>(i) + (length % 2 == 0 ? 0.5 : 0.0); };
		// The integral of cos(2 pi a f) cos(2 pi b f) from 0 to end
		const auto integral = [](double a, double b, double end)
		{
			const auto half = [end](double distance)
			{
				const double angle = 2 * std::numbers::pi * distance * end;
				return end / 2 * (std::abs(angle) < 1e-9 ? 1 : std::sin(angle) / angle);
			};
			return half(a - b) + half(a + b);
		};
		std::vector<double> matrix(count * count);
		std::vector<double> right(count);
		for (size_t i = 0; i < count; ++i)
		{
			for (size_t j = 0; j <= i; ++j)
			{
				double sum = integral(place(i), place(j), passband) + kGapWeight * integral(place(i), place(j), 0.5);
				for (size_t band = 1; 2 * band <= factor; ++band)
				{
					const double center = static_cast<double>(band) / static_cast<double>(factor);
					sum += stopWeight * (integral(place(i), place(j), std::min(0.5, center + passband))
						- integral(place(i), place(j), center - passband));
				}
				matrix[i * count + j] = sum;
			}
			right[i] = integral(place(i), 0, passband);
		}
		// Cholesky: the matrix is L L^T
		for (size_t j = 0; j < count; ++j)
			for (size_t i = j; i < count; ++i)
			{
				double sum = matrix[i * count + j];
				for (size_t k = 0; k < j; ++k)
					sum -= matrix[i * count + k] * matrix[j * count + k];
				matrix[i * count + j] = i == j ? std::sqrt(sum) : sum / matrix[j * count + j];
			}
		for (size_t i = 0; i < count; ++i)
		{
			for (size_t k = 0; k < i; ++k)
				right[i] -= matrix[i * count + k] * right[k];
			right[i] /= matrix[i * count + i];
		}
		for (size_t i = count; i-- > 0;)
		{
			for (size_t k = i + 1; k < count; ++k)
				right[i] -= matrix[k * count + i] * right[k];
			right[i] /= matrix[i * count + i];
		}
		double sum = 0;
		for (size_t i = 0; i < count; ++i)
		{
			const double value = length % 2 != 0 && i == 0 ? right[i] : right[i] / 2;
			_response[length / 2 + i] = value;
			_response[(length - 1) / 2 - i] = value;
			sum += length % 2 != 0 && i == 0 ? value : 2 * value;
		}
		for (double& value : _response)
			value /= sum;
	}

	double Gain(double frequency) const
	{
		double sum = 0;
		for (size_t i = 0; i < _response.size(); ++i)
			sum += _response[i]
				* std::cos(2 * std::numbers::pi * frequency
					* (static_cast<double>(i) - static_cast<double>(_response.size() - 1) / 2));
		return sum;
	}

	double HighestInStopbands() const
	{
		double highest = 0;
		for (size_t band = 1; 2 * band <= _factor; ++band)
			for (int i = -kPoints; i <= kPoints; ++i)
			{
				const double frequency =
					static_cast<double>(band) / static_cast<double>(_factor) + _passband * i / kPoints;
				highest = std::max(highest, std::abs(Gain(frequency)));
			}
		return 20 * std::log10(highest);
	}

	double Ripple() const
	{
		double highest = 0;
		for (int i = 0; i <= kPoints; ++i)
			highest = std::max(highest, std::abs(20 * std::log10(std::abs(Gain(_passband * i / kPoints)))));
		return highest;
	}

	static constexpr int kPoints = 24;
	size_t _factor;
	double _passband;
	std::vector<double> _response;
};

// Divides the rate by kFactor in one step, with a filter that only has to protect the passband: up to kResults results
// at once, each the sum of the products of the coefficients with its samples
template <size_t kFactor>
class FirDecimator
{
public:
	// passband: of the input's rate
	FirDecimator(double passband, size_t maxInput, bool hasFreeGaps = false)
	{
		const std::vector<double> response = hasFreeGaps ? FreeGapDesign::Design(kFactor, passband, 4)
			: DesignLowpass(passband, 1.0 / kFactor - passband, 4);
		_length = response.size();
		_coefficients.Reset(2 * _length);
		for (size_t i = 0; i < _length; ++i)
			_coefficients[2 * i] = _coefficients[2 * i + 1] = static_cast<float>(response[i]);
		_samples.Reset(_length + 9 * kFactor + maxInput); // the last group of results reads behind the end
		_count = _length - 1;
	}
	size_t Length() const { return _length; }

	size_t Process(std::span<const Complex> input, Complex* output)
	{
		std::copy_n(input.data(), input.size(), &_samples[_count]);
		_count += input.size();
		size_t results = 0;
		size_t position = 0;
		if (_count >= _length)
		{
			const size_t available = (_count - _length) / kFactor + 1;
			for (; results + 8 <= available; results += 8, position += 8 * kFactor)
				Calculate(&_samples[position], output + results);
			if (results < available)
			{
				std::array<Complex, 8> last;
				Calculate(&_samples[position], last.data()); // reads behind the end, but within the buffer's reach
				std::copy_n(last.begin(), available - results, output + results);
				position += (available - results) * kFactor;
				results = available;
			}
		}
		std::copy(&_samples[position], &_samples[_count], _samples.Data());
		_count -= position;
		return results;
	}

private:
	void Calculate(const Complex* samples, Complex* output) const
	{
		__m256 a = _mm256_setzero_ps();
		__m256 b = a, c = a, d = a, e = a, f = a, g = a, h = a;
		for (size_t k = 0; k < _length; k += 4, samples += 4)
		{
			const __m256 factor = _mm256_load_ps(&_coefficients[2 * k]);
			a = _mm256_fmadd_ps(factor, LoadComplex(samples), a);
			b = _mm256_fmadd_ps(factor, LoadComplex(samples + kFactor), b);
			c = _mm256_fmadd_ps(factor, LoadComplex(samples + 2 * kFactor), c);
			d = _mm256_fmadd_ps(factor, LoadComplex(samples + 3 * kFactor), d);
			e = _mm256_fmadd_ps(factor, LoadComplex(samples + 4 * kFactor), e);
			f = _mm256_fmadd_ps(factor, LoadComplex(samples + 5 * kFactor), f);
			g = _mm256_fmadd_ps(factor, LoadComplex(samples + 6 * kFactor), g);
			h = _mm256_fmadd_ps(factor, LoadComplex(samples + 7 * kFactor), h);
		}
		StoreComplex(output, ComplexSums(a, b, c, d));
		StoreComplex(output + 4, ComplexSums(e, f, g, h));
	}

	size_t _length;
	base::AlignedBuffer<float> _coefficients;
	base::AlignedBuffer<Complex> _samples;
	size_t _count;
};

// Shifts and decimates in one step: the coefficients are turned along with the channel's frequency, so that only the
// results have to be turned to 0 Hz. Reads the input where it is, without a copy.
template <size_t kFactor, size_t kResults>
class ShiftingDecimator
{
public:
	ShiftingDecimator(double sampleRate, double passband)
		: _sampleRate(sampleRate), _response(DesignLowpass(passband / sampleRate, 1.0 / kFactor - passband / sampleRate, 4)),
		  _length(_response.size()), _coefficients(4 * _length), _joint(3 * _length + kResults * kFactor)
	{
		SetShift(0);
		_joined = _length - 1;
	}
	size_t Length() const { return _length; }

	void SetShift(double hz)
	{
		_step = PhaseOf(hz / _sampleRate);
		// Relative to the window's first sample. Real parts twice each in a vector, then the imaginary ones.
		for (size_t i = 0; i < _length; ++i)
		{
			const double angle = static_cast<double>(static_cast<int64_t>(_step)) * 0x1p-64 * 2 * std::numbers::pi
				* static_cast<double>(i);
			const size_t place = i / 4 * 16 + 2 * (i % 4);
			_coefficients[place] = _coefficients[place + 1] = static_cast<float>(_response[i] * std::cos(angle));
			_coefficients[place + 8] = _coefficients[place + 9] = static_cast<float>(_response[i] * std::sin(angle));
		}
	}

	size_t Process(std::span<const Complex> input, Complex* output)
	{
		size_t results = 0;
		// Windows that begin in the samples left over: put together with the beginning of the input
		const size_t leftOver = _joined;
		const size_t added = std::min(input.size(), 2 * _length);
		std::copy_n(input.data(), added, &_joint[_joined]);
		const size_t total = _joined + added;
		size_t position = 0;
		if (total >= _length && leftOver > 0)
		{
			// Those that begin before the input does, and fit
			const size_t fitting = (total - _length) / kFactor + 1;
			const size_t beginning = (leftOver + kFactor - 1) / kFactor;
			const size_t count = std::min(fitting, beginning);
			Calculate(_joint.Data(), count, output);
			results = count;
			position = count * kFactor;
		}
		if (position < leftOver)
		{
			// The input was too short for that
			std::copy(&_joint[position], &_joint[total], _joint.Data());
			_joined = total - position;
			return results;
		}
		position -= leftOver; // in the input now
		if (input.size() >= position + _length)
		{
			const size_t count = (input.size() - position - _length) / kFactor + 1;
			Calculate(&input[position], count, output + results);
			results += count;
			position += count * kFactor;
		}
		_joined = input.size() - std::min(position, input.size());
		std::copy_n(input.data() + (input.size() - _joined), _joined, _joint.Data());
		return results;
	}

private:
	void Calculate(const Complex* samples, size_t count, Complex* output)
	{
		size_t i = 0;
		for (; i + kResults <= count; i += kResults, samples += kResults * kFactor)
			CalculateSome(samples, output + i, std::make_index_sequence<kResults>());
		for (; i < count; ++i, samples += kFactor)
			CalculateSome(samples, output + i, std::make_index_sequence<1>());
	}

	template <size_t... r>
	void CalculateSome(const Complex* samples, Complex* output, std::index_sequence<r...>)
	{
		constexpr size_t kCount = sizeof...(r);
		__m256 real[] = {(static_cast<void>(r), _mm256_setzero_ps())...};
		__m256 imaginary[] = {(static_cast<void>(r), _mm256_setzero_ps())...};
		const float* coefficients = _coefficients.Data();
		for (size_t k = 0; k < _length; k += 4, samples += 4, coefficients += 16)
		{
			const __m256 factorReal = _mm256_load_ps(coefficients);
			const __m256 factorImaginary = _mm256_load_ps(coefficients + 8);
			const auto add = [&](size_t result)
			{
				const __m256 value = LoadComplex(samples + result * kFactor);
				real[result] = _mm256_fmadd_ps(value, factorReal, real[result]);
				imaginary[result] = _mm256_fmadd_ps(value, factorImaginary, imaginary[result]);
			};
			(add(r), ...);
		}
		alignas(32) std::array<Complex, (kCount + 3) / 4 * 4> sums;
		__m256 whole[(kCount + 3) / 4 * 4] = {
			_mm256_addsub_ps(real[r], SwapParts(imaginary[r]))...};
		for (size_t v = kCount; v < std::size(whole); ++v)
			whole[v] = _mm256_setzero_ps();
		for (size_t v = 0; v < std::size(whole); v += 4)
			StoreComplex(&sums[v], ComplexSums(whole[v], whole[v + 1], whole[v + 2], whole[v + 3]));
		for (size_t i = 0; i < kCount; ++i)
		{
			// Written out, as std::complex checks for infinities
			const Complex turn = RotationOfResult();
			output[i] = {sums[i].real() * turn.real() - sums[i].imag() * turn.imag(),
				sums[i].real() * turn.imag() + sums[i].imag() * turn.real()};
			_phase += kFactor * _step;
		}
	}

	// The turn of the last 16 phases in a table would do; this way it's exact but slow
	Complex RotationOfResult()
	{
		if (_resultIndex == 0)
			_first = RotationOf(_phase);
		if (_tableStep != _step)
		{
			for (size_t i = 0; i < _turns.size(); ++i)
				_turns[i] = RotationOf(i * kFactor * _step);
			_tableStep = _step;
		}
		const Complex t = _turns[_resultIndex];
		_resultIndex = (_resultIndex + 1) % _turns.size();
		return {t.real() * _first.real() - t.imag() * _first.imag(),
			t.real() * _first.imag() + t.imag() * _first.real()};
	}

	double _sampleRate;
	std::vector<double> _response;
	size_t _length;
	base::AlignedBuffer<float> _coefficients;
	base::AlignedBuffer<Complex> _joint;
	size_t _joined = 0;
	uint64_t _phase = 0;
	uint64_t _step = 0;
	uint64_t _tableStep = ~uint64_t{0};
	std::array<Complex, 64> _turns;
	Complex _first;
	size_t _resultIndex = 0;
};

// Shifts and decimates in one step like ShiftingDecimator, but the results are turned to 0 Hz by a shift of their own
template <size_t kFactor>
class TurnedDecimator
{
public:
	TurnedDecimator(double sampleRate, double passband, bool hasFreeGaps = false)
		: _sampleRate(sampleRate),
		  _response(hasFreeGaps ? FreeGapDesign::Design(kFactor, passband / sampleRate, 4)
			  : DesignLowpass(passband / sampleRate, 1.0 / kFactor - passband / sampleRate, 4)),
		  _length(_response.size()), _coefficients(4 * _length), _joint(3 * _length + 4 * kFactor),
		  _shifter(sampleRate / kFactor), _joined(_length - 1)
	{
		SetShift(0);
	}
	size_t Length() const { return _length; }

	void SetShift(double hz)
	{
		for (size_t i = 0; i < _length; ++i)
		{
			// Relative to the middle, so that the shift of the results has the same phase as one of the input
			const double angle = 2 * std::numbers::pi * std::remainder(hz / _sampleRate, 1.0) * static_cast<double>(i);
			const size_t place = i / 4 * 16 + 2 * (i % 4);
			_coefficients[place] = _coefficients[place + 1] = static_cast<float>(_response[i] * std::cos(angle));
			_coefficients[place + 8] = _coefficients[place + 9] = static_cast<float>(_response[i] * std::sin(angle));
		}
		_shifter.SetShift(hz);
	}

	size_t Process(std::span<const Complex> input, Complex* output)
	{
		size_t results = 0;
		const size_t leftOver = _joined;
		const size_t added = std::min(input.size(), 2 * _length);
		std::copy_n(input.data(), added, &_joint[leftOver]);
		const size_t total = leftOver + added;
		size_t position = 0; // of the next window, from the first sample left over
		if (total >= _length && leftOver > 0)
		{
			results = std::min((total - _length) / kFactor + 1, (leftOver + kFactor - 1) / kFactor);
			Calculate(_joint.Data(), results, output);
			position = results * kFactor;
		}
		if (position < leftOver) // the input was too short for that
		{
			std::copy(&_joint[position], &_joint[total], _joint.Data());
			_joined = total - position;
		}
		else
		{
			position -= leftOver; // from here on in the input
			if (input.size() >= position + _length)
			{
				const size_t count = (input.size() - position - _length) / kFactor + 1;
				Calculate(input.data() + position, count, output + results);
				results += count;
				position += count * kFactor;
			}
			_joined = input.size() - std::min(position, input.size());
			std::copy_n(input.data() + (input.size() - _joined), _joined, _joint.Data());
		}
		_shifter.Process(std::span<const Complex>(output, results), output);
		return results;
	}

private:
	void Calculate(const Complex* samples, size_t count, Complex* output) const
	{
		size_t i = 0;
		for (; i + 4 <= count; i += 4, samples += 4 * kFactor)
			CalculateFour(samples, kFactor, output + i);
		for (; i < count; ++i, samples += kFactor)
		{
			std::array<Complex, 4> same;
			CalculateFour(samples, 0, same.data());
			output[i] = same[0];
		}
	}

	void CalculateFour(const Complex* samples, size_t distance, Complex* output) const
	{
		__m256 a = _mm256_setzero_ps();
		__m256 b = a, c = a, d = a, ai = a, bi = a, ci = a, di = a;
		const float* coefficients = _coefficients.Data();
		const float* const end = coefficients + 4 * _length;
		for (; coefficients != end; coefficients += 16, samples += 4)
		{
			const __m256 real = _mm256_load_ps(coefficients);
			const __m256 imaginary = _mm256_load_ps(coefficients + 8);
			const __m256 first = LoadComplex(samples);
			const __m256 second = LoadComplex(samples + distance);
			const __m256 third = LoadComplex(samples + 2 * distance);
			const __m256 fourth = LoadComplex(samples + 3 * distance);
			a = _mm256_fmadd_ps(first, real, a);
			ai = _mm256_fmadd_ps(first, imaginary, ai);
			b = _mm256_fmadd_ps(second, real, b);
			bi = _mm256_fmadd_ps(second, imaginary, bi);
			c = _mm256_fmadd_ps(third, real, c);
			ci = _mm256_fmadd_ps(third, imaginary, ci);
			d = _mm256_fmadd_ps(fourth, real, d);
			di = _mm256_fmadd_ps(fourth, imaginary, di);
		}
		const __m256 real = ComplexSums(a, b, c, d);
		const __m256 imaginary = ComplexSums(ai, bi, ci, di);
		StoreComplex(output, _mm256_addsub_ps(real, SwapParts(imaginary)));
	}

	double _sampleRate;
	std::vector<double> _response;
	size_t _length;
	base::AlignedBuffer<float> _coefficients;
	base::AlignedBuffer<Complex> _joint;
	FastShifter _shifter;
	size_t _joined;
};

} // namespace variants
