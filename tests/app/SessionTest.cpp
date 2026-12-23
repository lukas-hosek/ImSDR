// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "app/Session.hpp"
#include "engine/Receiver.hpp"
#include "io/TextFile.hpp"
#include "modules/demods/radio/RadioModule.hpp"
#include "modules/sources/hackrf/HackRfSource.hpp"
#include "modules/sources/player/PlayerSource.hpp"
#include "support/FakeHackRf.hpp"
#include "support/TemporaryFolder.hpp"
#include "support/Test.hpp"
#include "support/TestContext.hpp"
#include "support/UpdateUntil.hpp"

#include <functional>
#include <random>
#include <regex>

using app::Session;
using app::SessionFile;
using engine::Receiver;
using modules::SourceState;

static const std::string kHackRfSerial = "0000000000000000457863dc2b5a";
static const engine::SourceId kHackRf = {"hackrf", kHackRfSerial};
static const engine::SourceId kPlayer = {std::string(modules::PlayerSource::kTypeId), ""};

TEST(SessionComesBackFromItsFile)
{
	const test::TemporaryFolder folder;
	// The folder is made by the first one
	const SessionFile file(folder.Path() / "config" / "imsdr" / "session.json");
	const std::expected<Session, std::string> first = file.Load();
	CHECK(first.has_value());
	CHECK(first->receiver.empty());
	CHECK(first->view.empty());
	CHECK(!first->window.isMaximized);

	const Session saved = {{1246.7533f, 810.38965f, true}, R"({"theme":"Bone"})", R"({"sources":[1,"ü"]})"};
	CHECK(file.Save(saved).has_value());
	// Over the last one
	CHECK(file.Save(saved).has_value());
	// Indented for people, also the parts that are kept as text
	const std::expected<std::string, std::string> text = io::ReadTextFile(file.Path(), "It");
	CHECK(text.has_value());
	CHECK(text->starts_with("{\n    \"version\": 1,\n    \"window\": {\n        \"width\""));
	CHECK(text->contains("\"view\": {\n        \"theme\": \"Bone\"\n    },"));
	const std::expected<Session, std::string> loaded = file.Load();
	CHECK(loaded.has_value());
	CHECK_EQUAL(loaded->window.width, 1246.7533f);
	CHECK_EQUAL(loaded->window.height, 810.38965f);
	CHECK(loaded->window.isMaximized);
	CHECK_EQUAL(loaded->view, saved.view);
	CHECK_EQUAL(loaded->receiver, saved.receiver);
}

TEST(SessionThatIsDamagedIsReported)
{
	const test::TemporaryFolder folder;
	const std::string text =
		R"({"version":1,"window":{"width":1000,"height":700},"view":{"theme":"Bone"},"receiver":{}})";
	for (size_t length = 0; length < text.size(); ++length)
	{
		const SessionFile file(folder.Write("session.json", text.substr(0, length)));
		CHECK(!file.Load().has_value());
	}
	for (const std::string_view other : {"[]", "5", R"({"window": 5})", "\xFF\xFE\0binary"})
		CHECK(!SessionFile(folder.Write("session.json", other)).Load().has_value());
	// Of a newer version
	const SessionFile newer(folder.Write("session.json",
		R"({"version": 2, "tabs": ["SDR"], "window": {"width": 1000, "isMaximized": true, "screen": 2}})"));
	const std::expected<Session, std::string> loaded = newer.Load();
	CHECK(loaded.has_value());
	CHECK_EQUAL(loaded->window.width, 1000);
	CHECK_EQUAL(loaded->window.height, 900);
	CHECK(loaded->receiver.empty());

	// A folder in place of the file
	std::filesystem::create_directory(folder.Path() / "folder.json");
	CHECK(!SessionFile(folder.Path() / "folder.json").Load().has_value());
	CHECK(!SessionFile(folder.Path() / "folder.json").Save({}).has_value());
}

// The receiver with every module that ImSDR has
struct SessionTester
{
	SessionTester()
	{
		registry.Add(std::make_unique<modules::HackRfProvider>(std::make_unique<test::FakeHackRfLibrary>(desk)));
		registry.Add(std::make_unique<modules::PlayerProvider>());
		registry.Add(modules::RadioModule::Type());
		receiver.emplace(registry, app.context, kHackRf);
	}

	// Receives for a moment, and ends as the app does
	void RunAndClose()
	{
		receiver->Start();
		const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(60);
		test::UpdateUntil(*receiver, [end] { return std::chrono::steady_clock::now() > end; });
		receiver->Close();
		CHECK(test::UpdateUntil(*receiver, [this] { return receiver->IsClosed(); }));
	}

	test::HackRfDesk desk{{kHackRfSerial}};
	modules::ModuleRegistry registry;
	test::TestContext app;
	std::optional<Receiver> receiver;
};

// A session with a file that is being played, and settings in every module
static std::string MakeReceiverState(const std::filesystem::path& recording)
{
	SessionTester tester;
	Receiver& receiver = *tester.receiver;
	receiver.SetConverter({dsp::Converter::Mixing::SdrPlusLo, 10e6});
	receiver.SelectSource(kPlayer);
	dynamic_cast<modules::PlayerSource&>(receiver.Source()).SetSettings({
		.file = recording,
		.editedValues = {{dsp::SampleFormat::Cu8, 2e6, 101e6}},
		.decimation = 2,
	});
	receiver.AddDemodulator(modules::RadioModule::kTypeId);
	receiver.AddDemodulator(modules::RadioModule::kTypeId);
	CHECK(test::UpdateUntil(receiver, [&receiver] { return receiver.HasSpan(); }));
	return receiver.SaveState();
}

// The same text with some of its numbers replaced
static std::string ReplaceNumbers(
	const std::string& json, const std::string& replacement, const std::function<bool()>& isReplaced)
{
	static const std::regex kNumber(R"(:(-?[0-9][0-9.eE+-]*))");
	std::string text;
	auto rest = json.cbegin();
	for (std::sregex_iterator match(json.begin(), json.end(), kNumber), end; match != end; ++match)
	{
		text.append(rest, (*match)[0].first);
		text += ':' + (isReplaced() ? replacement : match->str(1));
		rest = (*match)[0].second;
	}
	return text.append(rest, json.cend());
}

TEST(SessionWithWrongNumbersStillRuns)
{
	const test::TemporaryFolder folder;
	folder.Write("tone.sigmf-data", std::string(400'000, '\x20'));
	const std::filesystem::path recording = folder.Write("tone.sigmf-meta",
		R"({"global": {"core:datatype": "ci8", "core:sample_rate": 1000000, "core:version": "1.0.0"},
			"captures": [{"core:sample_start": 0, "core:frequency": 100000000}], "annotations": []})");
	const std::string state = MakeReceiverState(recording);
	{
		SessionTester tester;
		CHECK(tester.receiver->LoadState(state).empty());
		CHECK(tester.receiver->ActiveSource() == kPlayer);
		const auto& player = dynamic_cast<const modules::PlayerSource&>(tester.receiver->Source());
		CHECK(player.Metadata()->origin == io::MetadataOrigin::Edited);
		CHECK((player.Values() == modules::FileValues{dsp::SampleFormat::Cu8, 2e6, 101e6}));
		CHECK_EQUAL(tester.receiver->SaveState(), state);
		tester.RunAndClose();
	}

	std::minstd_rand random(1);
	for (const char* const value : {"0", "-1", "1", "3", "1e300", "-1e300", "1e-300", "2147483647", "-2147483648"})
	{
		for (int round = 0; round < 6; ++round)
		{
			// All of them, then about half, as one that is wrong may hide another
			const std::string damaged =
				ReplaceNumbers(state, value, [&] { return round == 0 || random() % 2 == 0; });
			SessionTester tester;
			tester.receiver->LoadState(damaged);
			// What was loaded can be saved and loaded again
			const std::string saved = tester.receiver->SaveState();
			SessionTester next;
			CHECK(next.receiver->LoadState(saved).empty());
			if (next.receiver->SaveState() != saved)
				CHECK_EQUAL(next.receiver->SaveState(), saved);
			tester.RunAndClose();
		}
	}
}
