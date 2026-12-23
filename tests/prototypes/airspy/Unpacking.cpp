// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek

// Hotspots 2 to 4: from the packed 12-bit samples as USB brings them to 16-bit ones, and their level. Then the whole
// thread, from USB to IQ. See run.sh.

#define AIRSPY_NO_MAIN
#include "Conversion.cpp"
#include "dsp/SampleConversion.hpp"
#include "dsp/SignalLevel.hpp"

using Packed = std::span<const std::byte>;
constexpr size_t kPackedBytes = harness::kTransferSamples * 3 / 2;

extern "C" void LibraryUnpack(const uint32_t* input, uint16_t* output, int length);
extern "C" void LibraryConvert(const uint16_t* src, int16_t* dest, int count);

// 16 samples from 24 bytes, as numbers around 0 with 12 bits. The samples are a stream of bits, the highest first, in
// 32-bit words whose bytes are the other way round.
__attribute__((always_inline)) static inline __m256i Load24(const std::byte* bytes)
{
	return _mm256_inserti128_si256(_mm256_castsi128_si256(_mm_loadu_si128(reinterpret_cast<const __m128i*>(bytes))),
		_mm_loadu_si128(reinterpret_cast<const __m128i*>(bytes + 8)), 1); // its last 12 bytes count
}

struct Order // worked out from the description, so that it can't have a slip of the pen
{
	alignas(32) std::array<uint8_t, 32> places;
	constexpr Order() : places()
	{
		for (size_t sample = 0; sample < 16; ++sample)
		{
			const size_t half = sample / 8;
			const size_t firstBit = 12 * (sample % 8);
			const size_t high = firstBit / 8; // in the stream, the byte with the sample's first bits
			places[2 * sample] = static_cast<uint8_t>(((high + 1) ^ 3) + 4 * half);
			places[2 * sample + 1] = static_cast<uint8_t>((high ^ 3) + 4 * half);
		}
	}
};
static constexpr Order kOrder;

template <bool Turned>
__attribute__((always_inline)) static inline __m256i UnpackSamples(const std::byte* bytes)
{
	const __m256i both = _mm256_shuffle_epi8(Load24(bytes), _mm256_load_si256(reinterpret_cast<const __m256i*>(kOrder.places.data())));
	// Those at even places are in the upper 12 bits, the others in the lower ones
	const __m256i aligned = _mm256_blend_epi16(both, _mm256_srli_epi16(both, 4), 0x55);
	const __m256i samples = _mm256_sub_epi16(_mm256_and_si256(aligned, _mm256_set1_epi16(0xfff)), _mm256_set1_epi16(2048));
	if constexpr (!Turned)
		return samples;
	return _mm256_sign_epi16(samples, _mm256_setr_epi16(1, 1, -1, -1, 1, 1, -1, -1, 1, 1, -1, -1, 1, 1, -1, -1));
}

struct Level
{
	float power = 0;
	float peak = 0;
	bool operator==(const Level&) const = default;
};

// The sum of the squares and the highest amount, with integers
struct IntegerLevel
{
	__m256i sum = _mm256_setzero_si256(); // 64 bits
	__m256i part = _mm256_setzero_si256(); // 32 bits, up to 511 additions of 12-bit samples
	__m256i peak = _mm256_setzero_si256();

	__attribute__((always_inline)) void Add(__m256i samples)
	{
		part = _mm256_add_epi32(part, _mm256_madd_epi16(samples, samples));
		peak = _mm256_max_epi16(peak, _mm256_abs_epi16(samples));
	}
	void Collect()
	{
		const __m256i mask = _mm256_set1_epi64x(0xffffffff);
		sum = _mm256_add_epi64(sum, _mm256_add_epi64(_mm256_and_si256(part, mask), _mm256_srli_epi64(part, 32)));
		part = _mm256_setzero_si256();
	}
	Level Result(size_t count, double fullScale)
	{
		Collect();
		alignas(32) std::array<uint64_t, 4> sums;
		_mm256_store_si256(reinterpret_cast<__m256i*>(sums.data()), sum);
		alignas(32) std::array<uint16_t, 16> peaks;
		_mm256_store_si256(reinterpret_cast<__m256i*>(peaks.data()), peak);
		const double power = static_cast<double>(sums[0] + sums[1] + sums[2] + sums[3]);
		return {static_cast<float>(2 * power / static_cast<double>(count) / (fullScale * fullScale)),
			static_cast<float>(std::ranges::max(peaks) / fullScale)};
	}
};

// Any 16-bit samples, also -32768: the sum of two squares has up to 32 bits without a sign
static Level MeasureInteger(Input input)
{
	IntegerLevel level;
	const __m256i mask = _mm256_set1_epi64x(0xffffffff);
	for (size_t i = 0; i < input.size(); i += 16)
	{
		const __m256i samples = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(&input[i]));
		const __m256i squares = _mm256_madd_epi16(samples, samples);
		level.sum = _mm256_add_epi64(level.sum, _mm256_add_epi64(_mm256_and_si256(squares, mask), _mm256_srli_epi64(squares, 32)));
		level.peak = _mm256_max_epu16(level.peak, _mm256_abs_epi16(samples));
	}
	return level.Result(input.size(), 32768);
}

// F6 as it could go into src/: from any kind of samples, and with the level if wanted
struct FromWords
{
	static constexpr size_t kBytes = 32; // of 16 samples
	__attribute__((always_inline)) static __m256i Load(const std::byte* bytes) { return LoadPairs(reinterpret_cast<const int16_t*>(bytes)); }
};
struct FromPacked
{
	static constexpr size_t kBytes = 24;
	__attribute__((always_inline)) static __m256i Load(const std::byte* bytes) { return UnpackSamples<true>(bytes); }
};

template <class Source, size_t Length, bool WithLevel, int Vectors = 4>
struct FinalConverter
{
	static constexpr size_t kChunk = 16 * Length; // samples
	static constexpr size_t kHistory = kEvenHistory + 1; // pairs of samples
	static constexpr size_t kStride = (kHistory + Length + 127) / 128 * 128 + 32;
	using Filterer = IntegerLanes6<Vectors, Length>;

	FinalConverter() : filter(0), memory(8 * 3 * kStride) {}

	static const std::byte* At(const std::byte* input, size_t pair) { return input + pair / 8 * Source::kBytes; }

	template <bool IsHistory>
	__attribute__((always_inline)) void Step(__m256i* block, size_t t, __m256i& before)
	{
		__m256i* const u = reinterpret_cast<__m256i*>(memory.Data()) + (IsHistory ? 0 : kHistory);
		__m256i* const d = u + kStride;
		__m256i* const q = d + kStride + 32;
		Transpose32(block, block);
#pragma GCC unroll 8
		for (size_t j = 0; j < 8; ++j)
		{
			const __m256i sample = block[j];
			if (!IsHistory || t + j > 0)
				u[static_cast<std::ptrdiff_t>(t + j) - 1] = _mm256_blend_epi16(before, _mm256_slli_epi32(sample, 16), 0xaa);
			d[t + j] = _mm256_blend_epi16(sample, _mm256_slli_epi32(before, 16), 0xaa);
			q[t + j] = sample;
			before = sample;
		}
	}
	__attribute__((noinline)) void ProcessChunk(const std::byte* input, int16_t* output)
	{
		__m256i before = _mm256_setzero_si256();
		for (size_t t = 0; t < kHistory; t += 8)
		{
			__m256i block[8];
			block[0] = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(&history[t]));
#pragma GCC unroll 8
			for (size_t lane = 1; lane < 8; ++lane)
				block[lane] = Source::Load(At(input, lane * Length - kHistory + t));
			Step<true>(block, t, before);
		}
		for (size_t t = 0; t < kHistory; t += 8)
			_mm256_storeu_si256(reinterpret_cast<__m256i*>(&history[t]), Source::Load(At(input, 8 * Length - kHistory + t)));

		const __m256i* const u = reinterpret_cast<__m256i*>(memory.Data()) + kHistory;
		const __m256i* const d = u + kStride;
		const __m256i* const q = d + kStride + 32;
		IntegerLevel local = level;
		for (size_t t = 0; t < Length; t += 8)
		{
			__m256i block[8];
#pragma GCC unroll 8
			for (size_t lane = 0; lane < 8; ++lane)
			{
				block[lane] = Source::Load(At(input, lane * Length + t));
				if constexpr (WithLevel)
					local.Add(block[lane]);
			}
			if constexpr (WithLevel)
			{
				if (t % 256 == 248)
					local.Collect();
			}
			Step<false>(block, t, before);
			__m256i r[8];
#pragma GCC unroll 8
			for (int v = 0; v < 8; v += Vectors)
				Filterer::Filter(u + t + v - kTaps + 1, d + t + v - kTaps, filter.factors.data(), filter.groups, r + v);
#pragma GCC unroll 8
			for (size_t j = 0; j < 8; ++j)
				r[j] = JoinInteger(r[j], q[t + j - kTaps]);
			Transpose32(r, r);
#pragma GCC unroll 8
			for (size_t lane = 0; lane < 8; ++lane)
				_mm256_storeu_si256(reinterpret_cast<__m256i*>(output + 2 * (lane * Length + t)), r[lane]);
		}
		level = local;
	}
	void Process(const std::byte* input, size_t samples, int16_t* output)
	{
		level = {};
		for (size_t start = 0; start < samples; start += kChunk)
			ProcessChunk(input + start / 16 * Source::kBytes, output + start);
	}

	Filterer filter;
	base::AlignedBuffer<int32_t> memory;
	std::array<int32_t, kHistory> history = {};
	IntegerLevel level;
};

int main(int argc, char** argv)
{
	const int rounds = argc > 1 ? std::atoi(argv[1]) : 40;
	const std::string wanted = argc > 2 ? argv[2] : "";
	const size_t size = harness::kTransferSamples;

	// Packed as the firmware does it, from random samples in a range that uses all 12 bits
	std::vector<base::AlignedBuffer<std::byte>> packed;
	std::vector<base::AlignedBuffer<int16_t>> outputs;
	std::minstd_rand random;
	for (int i = 0; i < harness::kBuffers; ++i)
	{
		packed.emplace_back(kPackedBytes);
		outputs.emplace_back(size);
		for (std::byte& byte : packed.back().Span())
			byte = static_cast<std::byte>(random() >> 8);
	}
	base::AlignedBuffer<uint16_t> unpacked(size);
	base::AlignedBuffer<int16_t> words(size);
	base::AlignedBuffer<int16_t> chunk(16 * 768);
	const auto bytes = [&](int i) { return packed[static_cast<size_t>(i)].Data(); };
	const auto output = [&](int i) { return outputs[static_cast<size_t>(i)].Data(); };

	const auto library = [&](int i)
	{
		LibraryUnpack(reinterpret_cast<const uint32_t*>(bytes(i)), unpacked.Data(), size);
		LibraryConvert(unpacked.Data(), words.Data(), size);
	};
	const auto unpack = [&](const std::byte* from, int16_t* to, size_t count)
	{
		for (size_t i = 0; i < count; i += 16)
			_mm256_storeu_si256(reinterpret_cast<__m256i*>(to + i), _mm256_slli_epi16(UnpackSamples<false>(from + i / 2 * 3), 4));
	};
	const auto unpackWithLevel = [&](const std::byte* from, int16_t* to, size_t count)
	{
		IntegerLevel level;
		for (size_t i = 0; i < count; i += 16)
		{
			const __m256i samples = UnpackSamples<false>(from + i / 2 * 3);
			level.Add(samples);
			if (i % 4096 == 4080)
				level.Collect();
			_mm256_storeu_si256(reinterpret_cast<__m256i*>(to + i), _mm256_slli_epi16(samples, 4));
		}
		return level.Result(count, 2048);
	};
	volatile float sink = 0;
	dsp::RealToIqConverter project;

	// Correctness
	library(0);
	std::vector<int16_t> expected(words.Span().begin(), words.Span().end());
	std::ranges::fill(words.Span(), 0);
	unpack(bytes(0), words.Data(), size);
	std::printf("unpacking: %s\n", std::ranges::equal(expected, words.Span()) ? "identical to libairspy's" : "WRONG");
	const auto compare = [&](const char* name, Level found, Input input)
	{
		const dsp::SignalLevel before = dsp::MeasureLevel(input);
		std::printf("%s: power %.9g instead of %.9g, peak %.9g instead of %.9g\n", name, found.power, before.power, found.peak, before.peak);
	};
	compare("level, integers", MeasureInteger(expected), expected);
	compare("level while unpacking", unpackWithLevel(bytes(0), words.Data(), size), expected);
	std::vector<int16_t> extreme(size, -32768);
	compare("level, all at -32768", MeasureInteger(extreme), extreme);

	Baseline before(size);
	IntegerLanes6<4, 768> six(size);
	FinalConverter<FromWords, 768, false> finalWords;
	FinalConverter<FromPacked, 768, false> finalPacked;
	FinalConverter<FromPacked, 768, true> finalAll;
	{
		std::vector<int16_t> a(size), b(size), c(size), d(size);
		bool isSame = true;
		for (int i = 0; i < 3; ++i)
		{
			library(i);
			six.Process(words.Span(), a.data());
			finalWords.Process(reinterpret_cast<const std::byte*>(words.Data()), size, b.data());
			finalPacked.Process(bytes(i), size, c.data());
			finalAll.Process(bytes(i), size, d.data());
			isSame = isSame && a == b && a == c && a == d;
		}
		std::printf("whole conversion from packed samples: %s\n", isSame ? "identical to F6" : "WRONG");
		compare("level while converting", finalAll.level.Result(size, 2048), words.Span());
	}

	const auto packedChunks = [&](int i, bool withLevel)
	{
		IntegerLevel level;
		for (size_t start = 0; start < size; start += chunk.Size())
		{
			const std::byte* const from = bytes(i) + start / 2 * 3;
			if (withLevel)
				sink = unpackWithLevel(from, chunk.Data(), chunk.Size()).power;
			else
				unpack(from, chunk.Data(), chunk.Size());
			six.Process(chunk.Span(), output(i) + start);
		}
	};

	std::vector<harness::Variant> stages = {
		{"libairspy: unpack and convert", library},
		{"H  AVX2, in one pass", [&](int i) { unpack(bytes(i), words.Data(), size); }},
		{"I  H with the level", [&](int i) { sink = unpackWithLevel(bytes(i), words.Data(), size).power; }},
	};
	if (wanted.empty())
		harness::Compare(stages, rounds);
	std::vector<harness::Variant> levels = {
		{"level: baseline", [&](int) { sink = dsp::MeasureLevel(words.Span()).power; }},
		{"J  level with integers", [&](int) { sink = MeasureInteger(words.Span()).power; }},
	};
	if (wanted.empty())
		harness::Compare(levels, rounds);
	std::vector<harness::Variant> pipelines = {
		{"whole thread: baseline", [&](int i) { library(i); sink = dsp::MeasureLevel(words.Span()).power; before.Process(words.Span(), output(i)); }},
		{"K1 F6", [&](int i) { library(i); sink = dsp::MeasureLevel(words.Span()).power; six.Process(words.Span(), output(i)); }},
		{"K2 F6 + J", [&](int i) { library(i); sink = MeasureInteger(words.Span()).power; six.Process(words.Span(), output(i)); }},
		{"K3 F6 + H + J", [&](int i) { unpack(bytes(i), words.Data(), size); sink = MeasureInteger(words.Span()).power; six.Process(words.Span(), output(i)); }},
		{"K4 F6 + I", [&](int i) { sink = unpackWithLevel(bytes(i), words.Data(), size).power; six.Process(words.Span(), output(i)); }},
		{"K5 K4 in chunks for the L1 cache", [&](int i) { packedChunks(i, true); }},
		{"K8 F6 + H + J in chunks for the L1 cache", [&](int i)
		{
			for (size_t start = 0; start < size; start += chunk.Size())
			{
				unpack(bytes(i) + start / 2 * 3, chunk.Data(), chunk.Size());
				sink = MeasureInteger(chunk.Span()).power;
				six.Process(chunk.Span(), output(i) + start);
			}
		}},
		{"K6 F6 unpacks by itself, no level at all", [&](int i) { finalPacked.Process(bytes(i), size, output(i)); }},
		{"   K5 as it is in src/ now", [&](int i)
		{
			for (size_t start = 0; start < size; start += project.kPieceSamples)
			{
				const std::span<int16_t> piece = chunk.Span().first(project.kPieceSamples);
				sink = dsp::UnpackRealSamples({bytes(i) + start / 2 * 3, piece.size() / 2 * 3}, piece).power;
				project.Process(piece, output(i) + start);
			}
		}},
		{"K7 F6 unpacks and measures the level", [&](int i) { finalAll.Process(bytes(i), size, output(i)); sink = finalAll.level.Result(size, 2048).power; }},
	};
	std::erase_if(pipelines, [&](const harness::Variant& variant)
		{ return &variant != &pipelines.front() && !variant.name.contains(wanted); });
	harness::Compare(pipelines, rounds);
}
