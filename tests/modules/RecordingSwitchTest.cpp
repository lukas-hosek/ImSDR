// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/RecordingSwitch.hpp"
#include "support/FakeRecordingDisk.hpp"
#include "support/Test.hpp"
#include "support/UpdateUntil.hpp"

#include <array>

using State = modules::RecordingStatus::State;

// A REC key, whose processor the test plays. So it can be as late as it likes.
struct RecordingSwitchTester
{
	void Update() { wasReleased |= key.Update(follower.Progress(), 1, isProcessorClosed); }
	bool UpdateUntilState(State state)
	{
		return test::UpdateUntil(*this, [&] { return key.Status().state == state; });
	}
	void Follow()
	{
		follower.Follow(key.Request());
		if (follower.ShouldBegin())
			follower.Begin({.format = dsp::SampleFormat::Ci16, .sampleRate = 48e3});
		if (follower.IsFileOpen())
			CHECK(key.Writer().Write(std::array<std::byte, 400>{}));
	}

	test::FakeRecordingDiskScope disk;
	modules::RecordingSwitch key{"Disk", test::OpenFakeRecordingFile};
	modules::RecordingFollower follower{key.Writer()};
	bool isProcessorClosed = false;
	bool wasReleased = false;
};

TEST(RecordingSwitchIsArmedUntilItsFileBegins)
{
	RecordingSwitchTester tester;
	CHECK(tester.key.Set(true, {}));
	CHECK(!tester.key.Set(true, {}));
	tester.Update();
	CHECK(tester.key.IsArmed());
	CHECK(tester.key.Status().state == State::Armed);
	tester.Follow();
	CHECK(tester.UpdateUntilState(State::Recording));
	CHECK(!tester.key.IsArmed());
	CHECK(tester.key.Set(false, {}));
	tester.Follow();
	CHECK(tester.UpdateUntilState(State::Off));
	CHECK(!tester.wasReleased);
	CHECK_EQUAL(tester.disk->finishCount, 1);
}

// The app waits for a module that is closed as long as it has a file. The processor may not know of a press yet, while
// it still writes the file of the press before.
TEST(RecordingSwitchShowsTheOpenFileWhileItIsClosed)
{
	RecordingSwitchTester tester;
	CHECK(tester.key.Set(true, {}));
	tester.Follow();
	CHECK(tester.UpdateUntilState(State::Recording));
	CHECK(tester.key.Set(false, {}));
	CHECK(tester.key.Set(true, {}));
	tester.Update();
	CHECK(tester.key.Status().state == State::Armed);

	tester.key.Close();
	tester.Update();
	CHECK(tester.key.Status().state == State::Recording);
	CHECK(!tester.key.Set(true, {}));
	// The press has no file yet, so it never gets one
	tester.Follow();
	tester.isProcessorClosed = true;
	CHECK(test::UpdateUntil(tester, [&] { return tester.key.IsClosed(); }));
	CHECK_EQUAL(tester.disk->openCount, 1);
	CHECK_EQUAL(tester.disk->finishCount, 1);
}
