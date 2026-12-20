// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "ui/LiveSpectrum.hpp"

#include <algorithm>
#include <cassert>
#include <chrono>
#include <utility>

namespace ui
{

constexpr std::chrono::milliseconds kQueueDepth{250};

void SpectrumAverage::SetDepth(int lines)
{
	assert(lines > 0);
	_depth = static_cast<size_t>(lines);
	if (_lines.size() <= _depth)
		return;
	_lines.erase(_lines.begin(), _lines.end() - static_cast<ptrdiff_t>(_depth));
	Calculate();
}

void SpectrumAverage::Add(const gpu::SpectrumLine& line)
{
	if (!_lines.empty() && (line.range != _lines.back().range || line.power.size() != _lines.back().power.size()))
		_lines.clear();
	if (_lines.size() == _depth)
	{
		// Reuses the memory of the oldest
		std::ranges::rotate(_lines, _lines.begin() + 1);
		_lines.back() = line;
	}
	else
		_lines.push_back(line);
	Calculate();
}

void SpectrumAverage::Clear()
{
	_lines.clear();
	_result = {};
}

void SpectrumAverage::SetFrequencyOffset(double hz)
{
	_frequencyOffset = hz;
	if (!_lines.empty())
		_result.range.centerFrequency = _lines.back().range.centerFrequency + hz;
}

void SpectrumAverage::Calculate()
{
	_result.range = _lines.back().range;
	_result.range.centerFrequency += _frequencyOffset;
	_result.power.assign(_lines.back().power.size(), 0.0f);
	const float weight = 1.0f / static_cast<float>(_lines.size());
	for (const gpu::SpectrumLine& line : _lines)
	{
		for (size_t bin = 0; bin < _result.power.size(); ++bin)
			_result.power[bin] += line.power[bin] * weight;
	}
}

// What the converter adds to every frequency
static double LoShare(const dsp::Converter& converter) { return converter.ToRf(0); }

LiveSpectrum::LiveSpectrum(const gpu::Device& device)
	: _device(device), _reader(base::MakeRef<dsp::StreamReader>(kQueueDepth)), _waterfall(device)
{
	_analyzer.emplace(_device, _settings.transform);
	_average.SetDepth(_settings.averagedLines);
	_waterfall.SetLinesPerRow(_settings.linesPerRow);
}

void LiveSpectrum::SetSettings(const LiveSpectrumSettings& settings)
{
	if (settings.transform != _settings.transform)
		_analyzer.emplace(_device, settings.transform);
	_average.SetDepth(settings.averagedLines);
	_waterfall.SetLinesPerRow(settings.linesPerRow);
	_settings = settings;
}

void LiveSpectrum::SetSource(const engine::SourceId& id, const dsp::Converter& converter)
{
	const bool isOtherSource = _source && *_source != id;
	_isWaitingForRun |= isOtherSource;
	// What was received through a mirroring converter is upside down for any other
	if (isOtherSource || converter.IsMirroring() != _converter.IsMirroring())
		Clear();
	_source = id;
	_converter = converter;
	_average.SetFrequencyOffset(LoShare(converter));
	_waterfall.SetFrequencyOffset(LoShare(converter));
}

void LiveSpectrum::Clear()
{
	_rest = {};
	_block = nullptr;
	// It may still work on lines
	_analyzer.emplace(_device, _settings.transform);
	_average.Clear();
	_waterfall.Clear();
}

void LiveSpectrum::Update()
{
	ReadLines();
	while (!_rest.empty() || ReadStream())
	{
		if (_rest.empty())
			continue;
		const dsp::BlockInfo& info = _block->Info();
		const gpu::SpectrumRange range{info.centerFrequency - LoShare(info.converter), _sampleRate};
		const size_t taken = _analyzer->Process(_rest, range);
		// The GPU is behind. If it stays so, the queue fills up and the spectrum loses blocks, but nobody else does.
		if (taken == 0)
			return;
		_rest = _rest.subspan(taken);
		ReadLines();
	}
}

bool LiveSpectrum::ReadStream()
{
	// Only now, because _rest is in it. A finished run's block must be gone before the next read.
	_block = nullptr;
	dsp::StreamItem item = _reader->TryRead();
	switch (item.kind)
	{
	case dsp::StreamItem::Kind::Nothing:
		return false;
	case dsp::StreamItem::Kind::Started:
		_sampleRate = item.stream.sampleRate;
		_analyzer->MarkNewRun();
		_nextSample = 0;
		_isWaitingForRun = false;
		break;
	case dsp::StreamItem::Kind::Block:
		if (!IsOutdated(item.block->Info()))
			TakeBlock(std::move(item.block));
		break;
	case dsp::StreamItem::Kind::Ended:
		break;
	}
	return true;
}

bool LiveSpectrum::IsOutdated(const dsp::BlockInfo& info) const
{
	return _isWaitingForRun || info.converter.IsMirroring() != _converter.IsMirroring();
}

void LiveSpectrum::TakeBlock(dsp::BlockRef block)
{
	const dsp::BlockInfo& info = block->Info();
	if (info.firstSample != _nextSample || info.samplesLost || info.jumped)
		_analyzer->MarkGap();
	_rest = block->Samples();
	_nextSample = info.firstSample + _rest.size();
	_block = std::move(block);
}

void LiveSpectrum::ReadLines()
{
	while (_analyzer->ReadLine(_line))
	{
		_average.Add(_line);
		_waterfall.AddLine(_line);
	}
}

} // namespace ui
