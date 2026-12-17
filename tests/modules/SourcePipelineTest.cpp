// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/SourcePipeline.hpp"
#include "support/StreamCollector.hpp"
#include "support/Test.hpp"

#include <functional>
#include <thread>

using namespace std::chrono_literals;
using dsp::RunEnd;
using modules::SourcePipeline;
using test::StreamCollector;

constexpr dsp::StreamInfo kRawStream = {
	.format = dsp::SampleFormat::Ci8,
	.sampleRate = 1'000'000,
	.maxBlockSamples = 1024,
};

static void UpdateUntil(SourcePipeline& pipeline, const std::function<bool()>& isDone)
{
	for (int i = 0; i < 5000 && !isDone(); ++i)
	{
		std::this_thread::sleep_for(1ms);
		pipeline.Update();
	}
	CHECK(isDone());
}

static void RunOneBlock(SourcePipeline& pipeline, RunEnd end)
{
	pipeline.BeginRun(kRawStream, 2);
	const base::Ref<dsp::Block> block = pipeline.TryAcquire();
	block->Prepare({}, kRawStream.format, kRawStream.maxBlockSamples);
	pipeline.Publish(block);
	pipeline.EndRun(end);
}

// The front-end hears of the cancelled restart too, when the pipeline closes
TEST(PipelineClosesAfterACancelledRestart)
{
	SourcePipeline pipeline("test");
	StreamCollector dsp(pipeline.DspStream());
	StreamCollector record(pipeline.RecordStream());
	RunOneBlock(pipeline, RunEnd::Restarting);
	UpdateUntil(pipeline, [&pipeline] { return pipeline.CanBeginRun(); });
	pipeline.CancelRestart();
	pipeline.Close();
	dsp.Close();
	record.Close();
	UpdateUntil(pipeline, [&pipeline] { return pipeline.IsClosed(); });
	for (const StreamCollector* const collector : {&dsp, &record})
	{
		const std::vector<StreamCollector::Run> runs = collector->Runs();
		CHECK_EQUAL(runs.size(), 1u);
		CHECK_EQUAL(runs[0].SampleCount(), 512u);
		CHECK((runs[0].ends == std::vector{RunEnd::Restarting, RunEnd::Stopped}));
	}
}
