// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/Block.hpp"

#include "dsp/BlockPool.hpp"

#include <cassert>

namespace dsp
{

int BytesPerSample(SampleFormat format)
{
	switch (format)
	{
	case SampleFormat::Ci8:
	case SampleFormat::Cu8: return 2;
	case SampleFormat::Ci16: return 4;
	case SampleFormat::Cf32: break;
	}
	return 8;
}

std::string_view NameOf(SampleFormat format)
{
	switch (format)
	{
	case SampleFormat::Ci8: return "ci8";
	case SampleFormat::Cu8: return "cu8";
	case SampleFormat::Ci16: return "ci16";
	case SampleFormat::Cf32: break;
	}
	return "cf32";
}

Block::Block(BlockPool& pool, size_t capacityBytes) : _pool(pool), _data(capacityBytes)
{
}

std::span<const std::byte> Block::Bytes() const
{
	return _data.Span().first(static_cast<size_t>(_sampleCount) * BytesPerSample(_format));
}

std::span<const std::complex<float>> Block::Samples() const
{
	assert(_format == SampleFormat::Cf32);
	return {reinterpret_cast<const std::complex<float>*>(_data.Data()), static_cast<size_t>(_sampleCount)};
}

void Block::Prepare(const BlockInfo& info, SampleFormat format, int sampleCount)
{
	assert(static_cast<size_t>(sampleCount) * BytesPerSample(format) <= _data.Size());
	_info = info;
	_format = format;
	_sampleCount = sampleCount;
}

std::span<std::byte> Block::WritableBytes()
{
	return _data.Span().first(static_cast<size_t>(_sampleCount) * BytesPerSample(_format));
}

std::span<std::complex<float>> Block::WritableSamples()
{
	assert(_format == SampleFormat::Cf32);
	return {reinterpret_cast<std::complex<float>*>(_data.Data()), static_cast<size_t>(_sampleCount)};
}

void Block::OnUnreferenced() const noexcept
{
	_pool.Return(*this);
}

} // namespace dsp
