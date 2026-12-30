// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/FilterDesign.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <numbers>
#include <numeric>

namespace dsp
{

int KaiserLength(double stopbandDb, double transition)
{
	return static_cast<int>(std::ceil((stopbandDb - 7.95) / (2.285 * 2 * std::numbers::pi * transition))) + 1;
}

// The modified Bessel function of the first kind and of order 0. std::cyl_bessel_i would do, but it sets a global
// variable, so two threads can't use it at once.
static double BesselI0(double x)
{
	double sum = 1;
	double term = 1;
	for (int k = 1; term > sum * 1e-17; ++k)
	{
		const double factor = x / (2 * k);
		term *= factor * factor;
		sum += term;
	}
	return sum;
}

double KaiserWindow(double position, double stopbandDb)
{
	// Kaiser's formula for more than 50 dB
	const double beta = 0.1102 * (stopbandDb - 8.7);
	return BesselI0(beta * std::sqrt(1 - position * position)) / BesselI0(beta);
}

std::vector<float> DesignHalfband(double passband, double stopbandDb)
{
	// The stopband mirrors the passband around a quarter of the sample rate
	const int length = KaiserLength(stopbandDb, 0.5 - 2 * passband);
	const int count = (length + 1) / 4 + 1;
	const double reach = 2 * count; // the window is zero at the next coefficient that isn't used

	std::vector<double> coefficients;
	double sum = 0;
	for (int i = 0; i < count; ++i)
	{
		const double distance = 2 * i + 1;
		const double ideal = std::sin(std::numbers::pi * distance / 2) / (std::numbers::pi * distance);
		coefficients.push_back(ideal * KaiserWindow(distance / reach, stopbandDb));
		sum += coefficients.back();
	}
	// A constant signal has to keep its level exactly
	std::vector<float> result;
	for (const double coefficient : coefficients)
		result.push_back(static_cast<float>(coefficient * 0.25 / sum));
	return result;
}

// The integral of cos(2 pi a f) cos(2 pi b f) over the frequencies f from low to high
static double CosineProduct(double a, double b, double low, double high)
{
	const auto integral = [](double distance, double end)
	{
		const double turns = 2 * std::numbers::pi * distance;
		return distance == 0 ? end : std::sin(turns * end) / turns;
	};
	const double sum = a + b;
	const double difference = a - b;
	return (integral(difference, high) - integral(difference, low) + integral(sum, high) - integral(sum, low)) / 2;
}

// Solves matrix * x = vector in place of the vector, for a symmetric matrix of which only the lower half counts
static void SolveSymmetric(std::vector<double>& matrix, std::vector<double>& vector)
{
	const size_t size = vector.size();
	// Cholesky: the matrix is the product of a lower triangle and the same one with rows and columns exchanged
	for (size_t column = 0; column < size; ++column)
	{
		for (size_t row = column; row < size; ++row)
		{
			double rest = matrix[row * size + column];
			for (size_t k = 0; k < column; ++k)
				rest -= matrix[row * size + k] * matrix[column * size + k];
			matrix[row * size + column] = row == column ? std::sqrt(rest) : rest / matrix[column * size + column];
		}
	}
	for (size_t row = 0; row < size; ++row)
	{
		for (size_t k = 0; k < row; ++k)
			vector[row] -= matrix[row * size + k] * vector[k];
		vector[row] /= matrix[row * size + row];
	}
	for (size_t row = size; row-- > 0;)
	{
		for (size_t k = row + 1; k < size; ++k)
			vector[row] -= matrix[k * size + row] * vector[k];
		vector[row] /= matrix[row * size + row];
	}
}

// The upper half of the coefficients with the least squared error in the bands that count
static std::vector<double> DesignLeastSquares(int factor, double passband, size_t halfLength)
{
	// The errors allowed in the passband and in the stopbands differ by the square root of this
	constexpr double kStopWeight = 300;
	// Between the bands: hardly any, but enough to keep the filter from amplifying there
	constexpr double kFreeWeight = 1e-6;
	const auto place = [](size_t i) { return static_cast<double>(i) + 0.5; };
	std::vector<double> matrix(halfLength * halfLength);
	std::vector<double> half(halfLength);
	for (size_t row = 0; row < halfLength; ++row)
	{
		for (size_t column = 0; column <= row; ++column)
		{
			const auto product = [&](double low, double high)
			{
				return CosineProduct(place(row), place(column), low, high);
			};
			double& sum = matrix[row * halfLength + column];
			sum = product(0, passband) + kFreeWeight * passband * product(0, 0.5);
			for (int band = 1; band <= factor / 2; ++band)
			{
				const double center = static_cast<double>(band) / factor;
				sum += kStopWeight * product(center - passband, std::min(center + passband, 0.5));
			}
		}
		half[row] = CosineProduct(place(row), 0, 0, passband);
	}
	SolveSymmetric(matrix, half);
	// A constant signal has to keep its level exactly
	const double scale = 0.5 / std::accumulate(half.begin(), half.end(), 0.0);
	for (double& coefficient : half)
		coefficient *= scale;
	return half;
}

// Whether a filter, given by the upper half of its coefficients, does what DesignDecimation() promises
static bool IsGoodDecimation(const std::vector<double>& half, int factor, double passband)
{
	constexpr int kPoints = 24; // in half of a band. The filters are too short for ripple between them.
	constexpr double kRipple = 0.00115; // 0.01 dB
	constexpr double kFolded = 6.3e-5; // -84 dB
	const auto gain = [&half](double frequency)
	{
		double sum = 0;
		for (size_t i = 0; i < half.size(); ++i)
			sum += 2 * half[i] * std::cos(2 * std::numbers::pi * frequency * (static_cast<double>(i) + 0.5));
		return sum;
	};
	for (int point = -kPoints; point <= kPoints; ++point)
	{
		const double offset = passband * point / kPoints;
		if (std::abs(gain(offset) - 1) > kRipple)
			return false;
		for (int band = 1; band <= factor / 2; ++band)
		{
			if (std::abs(gain(static_cast<double>(band) / factor + offset)) > kFolded)
				return false;
		}
	}
	return true;
}

std::vector<double> DesignDecimation(int factor, double passband, size_t lengthStep)
{
	assert(factor >= 2 && lengthStep % 2 == 0 && passband < 0.5 / factor);
	size_t length = lengthStep;
	while (length < static_cast<size_t>(factor))
		length += lengthStep;
	std::vector<double> half = DesignLeastSquares(factor, passband, length / 2);
	while (!IsGoodDecimation(half, factor, passband))
	{
		length += lengthStep;
		half = DesignLeastSquares(factor, passband, length / 2);
	}
	std::vector<double> coefficients(half.rbegin(), half.rend());
	coefficients.insert(coefficients.end(), half.begin(), half.end());
	return coefficients;
}

std::vector<float> DesignRootRaisedCosine(double rollOff, double samplesPerSymbol, size_t length)
{
	assert(length % 2 == 1 && rollOff > 0);
	const auto pulse = [rollOff](double t) // in symbols
	{
		constexpr double kPi = std::numbers::pi;
		const double x = 4 * rollOff * t;
		if (std::abs(t) < 1e-6)
			return 1 - rollOff + 4 * rollOff / kPi;
		if (std::abs(std::abs(x) - 1) < 1e-5) // 0 / 0 in the formula below
		{
			const double angle = kPi / 4 / rollOff;
			return rollOff / std::numbers::sqrt2
				* ((1 + 2 / kPi) * std::sin(angle) + (1 - 2 / kPi) * std::cos(angle));
		}
		return (std::sin(kPi * t * (1 - rollOff)) + x * std::cos(kPi * t * (1 + rollOff))) / (kPi * t * (1 - x * x));
	};
	std::vector<float> coefficients(length);
	for (size_t i = 0; i < length; ++i)
	{
		const double distance = static_cast<double>(i) - static_cast<double>(length / 2);
		coefficients[i] = static_cast<float>(pulse(distance / samplesPerSymbol) / samplesPerSymbol);
	}
	return coefficients;
}

} // namespace dsp
