// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
//
// The demo: every control in one window. A toolbar drives a waveform and ends in a theme picker, a settings popover
// edits the wave, a docked window beside it has a level meter, the take under the wave has a list of marks, and a list
// of plain ImGui rows logs each change, to show ApplyImGuiColors() too. Besides the library's themes, it registers one
// of its own, Teal.
//
//     imgui_bevel_demo [--theme NAME]
#include <GLFW/glfw3.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <format>
#include <imgui.h>
#include <imgui_bevel/Checkbox.hpp>
#include <imgui_bevel/ComboBox.hpp>
#include <imgui_bevel/DefaultFonts.hpp>
#include <imgui_bevel/DockWindow.hpp>
#include <imgui_bevel/EditableList.hpp>
#include <imgui_bevel/EtchedPanel.hpp>
#include <imgui_bevel/Form.hpp>
#include <imgui_bevel/FrequencyDial.hpp>
#include <imgui_bevel/GreyedOut.hpp>
#include <imgui_bevel/Icons.hpp>
#include <imgui_bevel/KeyGroup.hpp>
#include <imgui_bevel/LevelMeter.hpp>
#include <imgui_bevel/NumberField.hpp>
#include <imgui_bevel/Paragraph.hpp>
#include <imgui_bevel/Popover.hpp>
#include <imgui_bevel/PushButton.hpp>
#include <imgui_bevel/Rail.hpp>
#include <imgui_bevel/ScrollBar.hpp>
#include <imgui_bevel/ScrubBar.hpp>
#include <imgui_bevel/SegmentedControl.hpp>
#include <imgui_bevel/SidePanel.hpp>
#include <imgui_bevel/Splitter.hpp>
#include <imgui_bevel/StopSlider.hpp>
#include <imgui_bevel/Style.hpp>
#include <imgui_bevel/TextField.hpp>
#include <imgui_bevel/ThemePicker.hpp>
#include <imgui_bevel/ThemeRegistry.hpp>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>
#include <numbers>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace demo
{

namespace
{

constexpr float kPi = std::numbers::pi_v<float>;

// The window at 1x scale
constexpr int kWindowWidth = 960;
constexpr int kWindowHeight = 600;
// Toolbar keys get a larger font than the body: they are read the most
constexpr float kToolbarFontSize = 15.0f;
constexpr float kPopoverWidth = 340.0f;
constexpr float kDockWidth = 220.0f;
constexpr float kDockLabelColumn = 60.0f;
constexpr float kBrowseKeyGap = 2.0f;
constexpr double kMaxGain = 20.0;
// The meter shows 50 dB, and the last 6 of them are too much
constexpr float kMeterRange = 50.0f;
constexpr float kMeterHeadroom = 6.0f / kMeterRange;
constexpr int64_t kMinFrequency = 1'000'000;
constexpr int64_t kMaxFrequency = 6'000'000'000;
constexpr float kWaveShare = 0.62f;
constexpr float kMinPaneHeight = 120.0f;
constexpr size_t kMaxLogEntries = 100;

constexpr std::array<const char*, 3> kWaveLabels{"Sine", "Square", "Saw"};
const std::array<std::string, 3> kLineOptions{"Thin", "Medium", "Thick"};
constexpr std::array<int, 5> kAmplitudePercent{20, 40, 60, 80, 100};
constexpr std::array<float, 4> kSpeeds{0.25f, 0.5f, 1.0f, 2.0f};
constexpr int kMaxCycles = 8;
// The take under the wave: a timeline that runs with the wave, with a few marked moments
constexpr double kTakeSeconds = 90.0;
constexpr int kTakeEnvelopePoints = 300;

// A dark theme of the demo's own, registered beside the library's: a Palette names only what it changes from Navy
constexpr bevel::Palette kTeal{
	.accent = IM_COL32(20, 184, 166, 255),
	.accentText = IM_COL32(45, 212, 191, 255),
	.accentTextHover = IM_COL32(153, 246, 228, 255),
	.grabHighlight = IM_COL32(153, 246, 228, 255),
	.grabShadow = IM_COL32(15, 118, 110, 255),
};

// A made-up level along the take, swelling and fading, so that the scrub bar has something to show
std::vector<float> TakeEnvelope()
{
	std::vector<float> levels(kTakeEnvelopePoints);
	for (int index = 0; index < kTakeEnvelopePoints; ++index)
	{
		float t = static_cast<float>(index) / static_cast<float>(kTakeEnvelopePoints - 1);
		float swell = 0.55f + 0.3f * std::sin(2.0f * kPi * 2.5f * t);
		float ripple = 0.12f * std::sin(2.0f * kPi * 23.0f * t) * std::sin(2.0f * kPi * 7.0f * t);
		levels[static_cast<size_t>(index)] = std::clamp(swell + ripple, 0.0f, 1.0f);
	}
	return levels;
}

// The registered theme the command line asks for (the first without arguments), or nothing when it asks for anything
// else
std::optional<size_t> ThemeFromArguments(std::span<char* const> arguments)
{
	if (arguments.empty())
		return 0;
	if (arguments.size() != 2 || std::string_view(arguments[0]) != "--theme")
		return std::nullopt;
	const bevel::Theme* wanted = bevel::FindTheme(arguments[1]);
	if (wanted == nullptr)
		return std::nullopt;
	return static_cast<size_t>(wanted - bevel::Themes().data());
}

} // namespace

// A place in the take that the user named
struct Mark
{
	double seconds;
	std::string name;
};

// What the settings popover edits. The defaults are what Reset restores.
struct WaveSettings
{
	int amplitudeIndex = 3;
	int cycles = 3;
	int lineIndex = 1;
	bool filled = false;
	bool grid = true;
	int speedIndex = 2;

	bool operator==(const WaveSettings&) const = default;

	[[nodiscard]] std::string Describe() const
	{
		return std::format("{} % · {} cycles · {} line · fill {} · grid {} · {}x", kAmplitudePercent[amplitudeIndex],
			cycles, kLineOptions[lineIndex], filled ? "on" : "off", grid ? "on" : "off", kSpeeds[speedIndex]);
	}
};

class Demo
{
public:
	explicit Demo(size_t themeIndex) : _themeIndex(themeIndex) {}

	// Opens the window and runs until it is closed; returns the process exit code
	int Run();

private:
	enum WaveKey
	{
		PlayKey,
		SettingsKey,
	};
	enum TakeKey
	{
		ToStartKey,
		StopKey,
		EjectKey,
	};
	enum MarkKey
	{
		AddMarkKey,
		MarksKey,
	};

	void ApplyTheme();
	void RenderFrame(float deltaSeconds);
	void RenderToolbar();
	void RenderSettings();
	void RenderDock();
	void RenderOutput();
	void RenderWave(float deltaSeconds);
	void RenderTake(float deltaSeconds);
	// The keys and the list of the take's marks. area is where the list opens, above the take.
	void RenderMarks(const ImRect& area);
	void Apply(const bevel::EditableListAction& action);
	// The take's row under the wave, at the current font
	[[nodiscard]] static float TakeHeight();
	void RenderLog();
	void Log(std::string entry);
	// The wave's height, -1..1, at time t in cycles
	[[nodiscard]] float WaveValue(float t) const;

	bevel::KeyGroup _waveKeys{"wavekeys", {{"play", bevel::icons::DrawPlay}, {"settings", bevel::icons::DrawCog}}};
	bevel::SegmentedControl _waveToggle{"wave", kWaveLabels};
	bevel::ScrollBar _waveScroll{"wavescroll", bevel::ScrollAxis::Horizontal};
	bevel::FrequencyDial _dial{"dial", "TUNE"};
	bevel::Popover _settings{"settings", kPopoverWidth};
	bevel::StopSlider _amplitude{"amplitude", true};
	bevel::StopSlider _cycles{"cycles"};
	bevel::ComboBox _line{"line"};
	bevel::Checkbox _filled{"filled"};
	bevel::Checkbox _grid{"grid"};
	bevel::Checkbox _dialLock{"diallock"};
	bevel::StopSlider _speed{"speed", true};
	bevel::PushButton _reset{"Reset"};
	bevel::SidePanel _dock{"dock"};
	bevel::KeyGroup _addKey{"add", {{.label = {}, .icon = bevel::icons::DrawPlus}}};
	bevel::DockWindow _output{"output"};
	bevel::Rail _rail{"rail"};
	bevel::KeyGroup _railKeys{"windows", {{.label = {}, .icon = bevel::icons::DrawCog}}};
	bevel::Popover _flyout{"flyout", kDockWidth, bevel::PopoverMargins::DockWindow};
	bevel::NumberField _gainField{"gain"};
	bevel::KeyGroup _muteKey{"mute", {{"Mute"}}};
	bevel::TextField _nameField{"name"};
	bevel::TextField _pathField{"path", 1023};
	bevel::KeyGroup _browseKey{"browse", {{.label = "Browse", .icon = bevel::icons::DrawEllipsis}}};
	std::string _outputName;
	std::string _outputPath;
	bevel::LevelMeter _levelMeter{kMeterHeadroom};
	bevel::ThemePicker _themePicker{"theme"};
	bevel::Splitter _split{"split", bevel::SplitAxis::Horizontal};
	bevel::KeyGroup _takeKeys{"takekeys",
		{{"start", bevel::icons::DrawToStart}, {"stop", bevel::icons::DrawStop}, {"eject", bevel::icons::DrawEject}}};
	bevel::ScrubBar _take{"take"};
	bevel::KeyGroup _markKeys{
		"markkeys", {{"add a mark", bevel::icons::DrawBookmarkPlus}, {"marks", bevel::icons::DrawBookmark}}};
	bevel::Popover _markPopover{"marks", kPopoverWidth};
	bevel::EditableList _markList{"marks", {.key = 52.0f, .value = 50.0f, .note = 60.0f}};
	bevel::Popover _ejectedDialog{"ejected", 320.0f};
	bevel::PushButton _ejectedOk{"OK"};
	std::vector<float> _takeEnvelope = TakeEnvelope();

	// The last one was set before the take was cut
	std::vector<Mark> _marks{{21.0, "First chorus"}, {47.5, "Bridge"}, {70.0, "Last chorus"}, {104.0, "Encore"}};

	size_t _themeIndex;
	int _waveIndex = 0;
	int64_t _frequency = 98'700'000;
	bool _dialLocked = false;
	bool _running = true;
	double _gain = 0.0;
	bool _isMuted = false;
	bool _isOutputSelected = false;
	bool _outputOpen = true;
	bool _isDockFolded = false;
	// The wave's part of the height that both panes have together
	float _waveShare = kWaveShare;
	// Where the wave starts, in cycles
	float _phase = 0.0f;
	// The first of the cycles that are visible, out of the most there can be
	double _firstCycle = 0.0;
	// Where the take is, in seconds
	double _takePosition = 0.0;
	WaveSettings _wave;
	// Newest first
	std::deque<std::string> _log;
	int _selectedLogEntry = -1;
	bool _quit = false;
};

int Demo::Run()
{
	if (!glfwInit())
	{
		std::fprintf(stderr, "imgui-bevel demo: failed to initialise GLFW\n");
		return 1;
	}
	glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
	glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 0);

	// The desktop content scale, so the window and the controls scale up on HiDPI displays
	float dpiScale = ImGui_ImplGlfw_GetContentScaleForMonitor(glfwGetPrimaryMonitor());
	if (dpiScale <= 0.0f)
		dpiScale = 1.0f;
	GLFWwindow* window = glfwCreateWindow(static_cast<int>(kWindowWidth * dpiScale),
		static_cast<int>(kWindowHeight * dpiScale), "imgui-bevel demo", nullptr, nullptr);
	if (window == nullptr)
	{
		std::fprintf(stderr, "imgui-bevel demo: failed to create a window (no display?)\n");
		glfwTerminate();
		return 1;
	}
	glfwMakeContextCurrent(window);
	glfwSwapInterval(1);

	IMGUI_CHECKVERSION();
	ImGui::CreateContext();
	ImGui::GetIO().IniFilename = nullptr;
#ifdef IMGUI_BEVEL_DEFAULT_FONTS
	bevel::LoadDefaultFonts();
#endif // Without it, the controls fall back to ImGui's own font
	ImGui::StyleColorsDark();
	ImGuiStyle& style = ImGui::GetStyle();
	style.ScaleAllSizes(dpiScale);
	style.FontSizeBase = bevel::GetStyle().fonts.bodySize;
	style.FontScaleDpi = dpiScale;
	ApplyTheme();
	Log(std::format("Theme: {}", bevel::Themes()[_themeIndex].name));

	ImGui_ImplGlfw_InitForOpenGL(window, true);
	ImGui_ImplOpenGL3_Init("#version 130");

	double lastTime = glfwGetTime();
	while (!glfwWindowShouldClose(window) && !_quit)
	{
		// A running wave moves every frame; a paused one waits for input
		if (_running)
			glfwPollEvents();
		else
			glfwWaitEventsTimeout(0.25);
		double now = glfwGetTime();
		float deltaSeconds = static_cast<float>(now - lastTime);
		lastTime = now;

		ImGui_ImplOpenGL3_NewFrame();
		ImGui_ImplGlfw_NewFrame();
		ImGui::NewFrame();
		RenderFrame(deltaSeconds);
		ImGui::Render();

		int framebufferWidth = 0;
		int framebufferHeight = 0;
		glfwGetFramebufferSize(window, &framebufferWidth, &framebufferHeight);
		glViewport(0, 0, framebufferWidth, framebufferHeight);
		ImVec4 clear = ImGui::ColorConvertU32ToFloat4(bevel::GetStyle().colors.background);
		glClearColor(clear.x, clear.y, clear.z, clear.w);
		glClear(GL_COLOR_BUFFER_BIT);
		ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
		glfwSwapBuffers(window);
	}

	ImGui_ImplOpenGL3_Shutdown();
	ImGui_ImplGlfw_Shutdown();
	ImGui::DestroyContext();
	glfwDestroyWindow(window);
	glfwTerminate();
	return 0;
}

void Demo::ApplyTheme() { bevel::ApplyTheme(bevel::Themes()[_themeIndex]); }

void Demo::RenderFrame(float deltaSeconds)
{
	// While a popup is open, Escape closes it rather than the demo
	bool popupOpen = ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
	if (!popupOpen && (ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsKeyPressed(ImGuiKey_Q, false)))
		_quit = true;

	const ImGuiViewport* viewport = ImGui::GetMainViewport();
	ImGui::SetNextWindowPos(viewport->WorkPos);
	ImGui::SetNextWindowSize(viewport->WorkSize);
	constexpr ImGuiWindowFlags kFlags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
		ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoBringToFrontOnFocus |
		ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;

	if (ImGui::Begin("##demo", nullptr, kFlags))
	{
		// The splitter is the gap between the panes. Its place is set, because ImGui would add spacing around it.
		ImVec2 available = ImGui::GetContentRegionAvail();
		float top = ImGui::GetCursorPosY();
		float bothPanes = available.y - bevel::Splitter::Thickness();
		float waveHeight = std::floor(bothPanes * _waveShare);
		{
			bevel::EtchedPanel pane("wave", ImVec2(0.0f, waveHeight));
			RenderToolbar();
			RenderDock();
			ImGui::SameLine();
			ImGui::BeginGroup();
			RenderWave(deltaSeconds);
			RenderTake(deltaSeconds);
			ImGui::EndGroup();
		}
		float minPane = kMinPaneHeight * bevel::DpiScale();
		ImGui::SetCursorPosY(top + waveHeight);
		if (_split.Render(waveHeight, minPane, bothPanes - minPane, bothPanes * kWaveShare, available.x))
			_waveShare = waveHeight / bothPanes;
		ImGui::SetCursorPosY(top + waveHeight + bevel::Splitter::Thickness());
		{
			bevel::EtchedPanel pane("log", ImVec2(0.0f, 0.0f));
			RenderLog();
		}
	}
	ImGui::End();
}

void Demo::RenderToolbar()
{
	// The current font (LoadDefaultFonts made it the bundled Regular) at the toolbar size
	ImGui::PushFont(nullptr, kToolbarFontSize);
	// The wave's keys, its shape toggle and the theme picker sit at the right end, the picker last in a trough of its
	// own. The settings popover hangs from the right edge, so the cog stays near it.
	float spacing = ImGui::GetStyle().ItemSpacing.x;
	if (_dial.Render(_frequency, kMinFrequency, kMaxFrequency,
			_dialLocked ? bevel::DialState::Locked : bevel::DialState::Normal))
		Log(std::format("Tuned to {:.6f} MHz", static_cast<double>(_frequency) / 1e6));
	if (_dial.IsHovered())
		bevel::Tooltip(_dialLocked ? "Locked in the settings" : "Wheel over a digit, or click to type");
	ImGui::SameLine();
	float right = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
	ImGui::SetCursorPosX(right - (_waveKeys.Width() + spacing + _waveToggle.Width() + spacing + _themePicker.Width()));
	uint32_t onMask = (_running ? 1u << PlayKey : 0u) | (_settings.IsOpen() ? 1u << SettingsKey : 0u);
	int clicked = _waveKeys.Render(onMask);
	if (clicked == PlayKey)
	{
		_running = !_running;
		Log(_running ? "Running" : "Paused");
	}
	else if (clicked == SettingsKey)
		_settings.Open();
	if (_waveKeys.HoveredKey() == PlayKey)
		bevel::Tooltip(_running ? "Pause the wave" : "Run the wave");

	ImGui::SameLine();
	if (_waveToggle.Render(_waveIndex))
		Log(std::format("Wave: {}", kWaveLabels[_waveIndex]));

	ImGui::SameLine();
	int picked = _themePicker.Render(_themeIndex);
	if (picked >= 0 && static_cast<size_t>(picked) != _themeIndex)
	{
		_themeIndex = static_cast<size_t>(picked);
		ApplyTheme();
		Log(std::format("Theme: {}", bevel::Themes()[_themeIndex].name));
	}
	if (_themePicker.IsHovered())
		bevel::Tooltip("Colour theme");
	ImGui::PopFont();

	if (_settings.Begin(_waveKeys.KeyRect(SettingsKey)))
	{
		RenderSettings();
		_settings.End();
	}
}

void Demo::RenderSettings()
{
	using bevel::Popover;
	WaveSettings before = _wave;

	Popover::Section("SIGNAL");
	Popover::Row("Amplitude");
	_amplitude.Render(_wave.amplitudeIndex, static_cast<int>(kAmplitudePercent.size()),
		std::format("{} %", kAmplitudePercent[_wave.amplitudeIndex]));
	Popover::Row("Cycles");
	int cyclesIndex = _wave.cycles - 1;
	if (_cycles.Render(cyclesIndex, kMaxCycles, std::format("{} across", cyclesIndex + 1)))
		_wave.cycles = cyclesIndex + 1;
	Popover::Row("Line");
	_line.Render(_wave.lineIndex, kLineOptions);
	Popover::Row("Fill");
	_filled.Render(_wave.filled, _wave.filled ? "on" : "off");
	Popover::Rule();

	Popover::Section("DISPLAY");
	Popover::Row("Grid");
	_grid.Render(_wave.grid, _wave.grid ? "on" : "off");
	Popover::Row("Speed");
	_speed.Render(_wave.speedIndex, static_cast<int>(kSpeeds.size()), std::format("{}x", kSpeeds[_wave.speedIndex]));
	Popover::Row("Dial");
	if (_dialLock.Render(_dialLocked, _dialLocked ? "locked" : "unlocked"))
		Log(_dialLocked ? "Dial locked" : "Dial unlocked");
	bevel::Form::Info("A locked dial can't be changed for the moment. It shows a padlock.");
	Popover::Rule();

	if (bevel::Form::ButtonRow("Changes apply live", _reset))
	{
		_wave = WaveSettings{};
		Log("Settings reset");
		return;
	}

	if (_wave != before)
		Log(_wave.Describe());
}

void Demo::RenderDock()
{
	float height = ImGui::GetContentRegionAvail().y;
	if (_isDockFolded)
	{
		// Folded, the window flies out of the rail beside it
		_railKeys.SetVertical(true);
		_rail.Begin(height, _isDockFolded);
		if (_rail.Keys(_railKeys, _flyout.IsOpen() ? 1u : 0u) == 0)
			_flyout.Open();
		ImVec2 anchor = _railKeys.KeyRect(0).GetCenter();
		ImRect area(ImGui::GetWindowPos() + ImVec2(bevel::Rail::Width() + bevel::Splitter::Thickness(), 0.0f),
			ImGui::GetMainViewport()->WorkPos + ImGui::GetMainViewport()->WorkSize);
		if (_flyout.Begin(area, bevel::PopoverEdge::Left, anchor, bevel::PopoverHint::Bottom))
		{
			_output.BeginFlownOut("OUTPUT", "", 0, _isOutputSelected);
			RenderOutput();
			_output.EndFlownOut();
			_flyout.End();
		}
		_rail.End();
		return;
	}
	if (_dock.Begin("DOCK", ImVec2(kDockWidth * bevel::DpiScale(), height), _isDockFolded))
	{
		if (_dock.Section("WINDOWS", _addKey) == 0)
			Log("Add a window");
		if (_output.Begin("OUTPUT", std::format("{:+g} dB", _gain).c_str(), _outputOpen, 0, _isOutputSelected))
			RenderOutput();
		_output.End();
		// A click on the header selects the window, and another one unselects it
		if (_output.IsHeaderClicked())
			_isOutputSelected = !_isOutputSelected;
	}
	_dock.End();
}

void Demo::RenderOutput()
{
	using bevel::Form;
	Form::Row("Name", kDockLabelColumn);
	if (_nameField.Render(_outputName, "Speakers"))
		Log("Name: " + _outputName);
	// As tall as the field, and close to it
	_browseKey.SetHeight(bevel::Bevel::FieldHeight());
	Form::Row("File", kDockLabelColumn, _browseKey, kBrowseKeyGap);
	if (_pathField.Render(_outputPath, "None"))
		Log("File: " + _outputPath);
	if (Form::KeysAtEnd(_browseKey, 0, 0, kBrowseKeyGap) == 0)
		Log("Browse for a file");
	Form::Row("Gain", kDockLabelColumn, _muteKey);
	{
		// Together with the dial, see RenderSettings
		bevel::GreyedOut greyedOut(_dialLocked || _isMuted);
		if (_gainField.Render(_gain, -kMaxGain, kMaxGain))
			Log(std::format("Gain: {:+g} dB", _gain));
	}
	if (Form::KeysAtEnd(_muteKey, _isMuted ? 1u : 0u) == 0)
		_isMuted = !_isMuted;
	Form::Row("Level", kDockLabelColumn);
	float factor = _running && !_isMuted ? std::pow(10.0f, static_cast<float>(_gain) / 20.0f) : 0.0f;
	float peak = std::abs(WaveValue(_phase)) * factor;
	float decibels = 20.0f * std::log10(std::max(peak, 1e-6f));
	float shown = 1.0f + decibels / kMeterRange;
	_levelMeter.Render(shown - 3.0f / kMeterRange, shown);
	Form::Caption("The gain in dB. Too much clips the signal.");
	if (_dialLocked)
		Form::LockNote("The gain is locked with the dial");
}

void Demo::RenderWave(float deltaSeconds)
{
	if (_running)
		_phase = std::fmod(_phase + deltaSeconds * kSpeeds[_wave.speedIndex], 1.0f);

	ImVec2 min = ImGui::GetCursorScreenPos();
	ImVec2 size = ImGui::GetContentRegionAvail();
	size.y -= TakeHeight() + bevel::ScrollBar::Thickness() + 2.0f * ImGui::GetStyle().ItemSpacing.y;
	if (size.x <= 0.0f || size.y <= 0.0f)
		return;
	ImGui::Dummy(size);
	ImVec2 max = min + size;
	_firstCycle = std::min(_firstCycle, static_cast<double>(kMaxCycles - _wave.cycles));
	_waveScroll.Render(_firstCycle, _wave.cycles, kMaxCycles, size.x);

	ImDrawList* draw = ImGui::GetWindowDrawList();
	const bevel::Palette& colors = bevel::GetStyle().colors;
	float scale = bevel::DpiScale();
	float middle = std::round((min.y + max.y) * 0.5f);

	if (_wave.grid)
	{
		constexpr int kColumns = 8;
		constexpr int kRows = 4;
		// A light theme's etch highlight is near white, so its grid takes the key shadow, as ImGui's borders do
		ImU32 gridColor = bevel::GetStyle().isLight ? colors.keyShadow : colors.etchHighlight;
		for (int column = 1; column < kColumns; ++column)
		{
			float x = std::round(min.x + size.x * static_cast<float>(column) / kColumns);
			draw->AddLine(ImVec2(x, min.y), ImVec2(x, max.y), gridColor, scale);
		}
		for (int row = 1; row < kRows; ++row)
		{
			float y = std::round(min.y + size.y * static_cast<float>(row) / kRows);
			draw->AddLine(ImVec2(min.x, y), ImVec2(max.x, y), gridColor, scale);
		}
	}

	float amplitude = (size.y * 0.5f - 12.0f * scale) * kAmplitudePercent[_wave.amplitudeIndex] / 100.0f;
	// About one point every two pixels
	int segments = std::max(2, static_cast<int>(size.x / (2.0f * scale)));
	std::vector<ImVec2> points;
	points.reserve(static_cast<size_t>(segments) + 1);
	for (int segment = 0; segment <= segments; ++segment)
	{
		float fraction = static_cast<float>(segment) / static_cast<float>(segments);
		float t = static_cast<float>(_wave.cycles) * fraction + static_cast<float>(_firstCycle) + _phase;
		points.emplace_back(min.x + size.x * fraction, middle - amplitude * WaveValue(t));
	}

	if (_wave.filled)
	{
		ImU32 fill = bevel::WithAlpha(colors.accent, 0.18f);
		// Without anti-aliasing: each quad's soft edge would show as a faint line where it meets the next
		ImDrawListFlags drawFlags = draw->Flags;
		draw->Flags &= ~ImDrawListFlags_AntiAliasedFill;
		for (size_t index = 0; index + 1 < points.size(); ++index)
		{
			draw->AddQuadFilled(points[index], points[index + 1], ImVec2(points[index + 1].x, middle),
				ImVec2(points[index].x, middle), fill);
		}
		draw->Flags = drawFlags;
	}
	float lineWidth = static_cast<float>(_wave.lineIndex + 1) * 1.5f * scale;
	draw->AddPolyline(points.data(), static_cast<int>(points.size()), colors.accent, ImDrawFlags_None, lineWidth);
}

void Demo::RenderMarks(const ImRect& area)
{
	int clicked = _markKeys.Render(_markPopover.IsOpen() ? 1u << MarksKey : 0u);
	if (clicked == AddMarkKey)
	{
		auto after = std::ranges::upper_bound(_marks, _takePosition, {}, &Mark::seconds);
		auto added = _marks.insert(after, Mark{_takePosition, "Mark at " + bevel::ScrubBar::FormatTime(_takePosition)});
		_markList.StartRenaming(static_cast<size_t>(added - _marks.begin()));
	}
	if (clicked >= 0)
		_markPopover.Open();
	if (int hovered = _markKeys.HoveredKey(); hovered >= 0)
		bevel::Tooltip(hovered == AddMarkKey ? "Mark this place" : "Marks");

	ImVec2 anchor = _markKeys.KeyRect(MarksKey).GetCenter();
	if (!_markPopover.Begin(area, bevel::PopoverEdge::Bottom, anchor, bevel::PopoverHint::Right))
	{
		if (std::optional<bevel::EditableListAction> renamed = _markList.FinishRenaming())
			Apply(*renamed);
		return;
	}
	bevel::Form::Section(std::format("MARKS · {}", _marks.size()).c_str());
	std::vector<bevel::EditableRow> rows;
	for (const Mark& mark : _marks)
	{
		bool isInTake = mark.seconds <= kTakeSeconds;
		float place = static_cast<float>(std::min(mark.seconds / kTakeSeconds, 1.0));
		float level = _takeEnvelope[static_cast<size_t>(place * static_cast<float>(_takeEnvelope.size() - 1))];
		rows.push_back({
			.name = mark.name,
			.key = bevel::ScrubBar::FormatTime(mark.seconds),
			.value = isInTake ? std::format("{:.0f} %", level * 100.0f) : "",
			.note = isInTake ? "" : "cut off",
			.enabled = isInTake,
			.tooltip = isInTake ? "" : "The take is shorter",
		});
	}
	if (std::optional<bevel::EditableListAction> action = _markList.Render(rows))
		Apply(*action);
	bevel::Form::Rule();
	bevel::Form::Caption("Click to jump · double-click to rename");
	_markPopover.End();
}

void Demo::Apply(const bevel::EditableListAction& action)
{
	Mark& mark = _marks[action.row];
	switch (action.kind)
	{
	case bevel::EditableListAction::Kind::Click:
		_takePosition = mark.seconds;
		Log("Take: " + mark.name);
		break;
	case bevel::EditableListAction::Kind::Rename:
		Log(std::format("{} is now {}", mark.name, action.name));
		mark.name = action.name;
		break;
	case bevel::EditableListAction::Kind::Remove:
		Log("Removed " + mark.name);
		_marks.erase(_marks.begin() + static_cast<std::ptrdiff_t>(action.row));
		break;
	}
}

float Demo::TakeHeight() { return std::max(bevel::KeyGroup::Height(), bevel::ScrubBar::Height()); }

void Demo::RenderTake(float deltaSeconds)
{
	if (_running)
		_takePosition = std::fmod(_takePosition + deltaSeconds, kTakeSeconds);

	// The keys, the time and the scrub bar share one middle line
	ImVec2 origin = ImGui::GetCursorScreenPos();
	float right = origin.x + ImGui::GetContentRegionAvail().x;
	float gap = ImGui::GetStyle().ItemSpacing.x;
	auto topFor = [&](float height)
	{
		return std::round(origin.y + (TakeHeight() - height) * 0.5f);
	};

	ImGui::SetCursorScreenPos(ImVec2(origin.x, topFor(bevel::KeyGroup::Height())));
	switch (_takeKeys.Render(0))
	{
	case ToStartKey:
		_takePosition = 0.0;
		Log("Take: back to the start");
		break;
	case StopKey:
		_running = false;
		_takePosition = 0.0;
		Log("Stopped");
		break;
	case EjectKey:
		Log("Take ejected");
		_ejectedDialog.Open();
		break;
	default:
		break;
	}
	const ImGuiViewport* viewport = ImGui::GetMainViewport();
	if (_ejectedDialog.BeginDialog(ImRect(viewport->WorkPos, viewport->WorkPos + viewport->WorkSize)))
	{
		bevel::Form::Section("TAKE EJECTED");
		if (bevel::Form::CaptionRow("It is back on the shelf, with all of its markers.", _ejectedOk))
			ImGui::CloseCurrentPopup();
		_ejectedDialog.End();
	}

	static constexpr std::array<const char*, 3> kTakeTooltips{"To the start", "Stop", "Eject"};
	if (int hovered = _takeKeys.HoveredKey(); hovered >= 0)
		bevel::Tooltip(kTakeTooltips[static_cast<size_t>(hovered)]);

	ImVec2 markKeysAt(origin.x + _takeKeys.Width() + gap, topFor(bevel::KeyGroup::Height()));
	ImGui::SetCursorScreenPos(markKeysAt);
	RenderMarks(ImRect(viewport->WorkPos, ImVec2(viewport->WorkPos.x + viewport->WorkSize.x, markKeysAt.y - gap)));

	// The time keeps its width, so that the bar doesn't move with its digits
	std::string length = bevel::ScrubBar::FormatTime(kTakeSeconds);
	std::string time = bevel::ScrubBar::FormatTime(_takePosition) + " / " + length;
	float left = markKeysAt.x + _markKeys.Width() + gap;
	ImGui::SetCursorScreenPos(ImVec2(left, topFor(ImGui::GetFontSize())));
	ImGui::TextUnformatted(time.c_str());
	left += ImGui::CalcTextSize((length + " / " + length).c_str()).x + gap;

	ImGui::SetCursorScreenPos(ImVec2(left, topFor(bevel::ScrubBar::Height())));
	ImGui::SetNextItemWidth(std::max(0.0f, right - left));
	std::vector<double> markers;
	for (const Mark& mark : _marks)
	{
		if (mark.seconds <= kTakeSeconds)
			markers.push_back(mark.seconds);
	}
	if (_take.Render(_takePosition, kTakeSeconds, _takeEnvelope, markers))
		_phase = std::fmod(static_cast<float>(_takePosition) * kSpeeds[_wave.speedIndex], 1.0f);
	if (ImGui::IsItemDeactivated())
		Log("Take: " + bevel::ScrubBar::FormatTime(_takePosition));
}

float Demo::WaveValue(float t) const
{
	float withinCycle = t - std::floor(t);
	switch (_waveIndex)
	{
	case 1:
		return withinCycle < 0.5f ? 1.0f : -1.0f;
	case 2:
		return 2.0f * withinCycle - 1.0f;
	default:
		return std::sin(2.0f * kPi * t);
	}
}

void Demo::RenderLog()
{
	// A popover's section heading works anywhere
	bevel::Popover::Section("CHANGES");
	if (ImGui::BeginChild("entries"))
	{
		for (size_t index = 0; index < _log.size(); ++index)
		{
			ImGui::PushID(static_cast<int>(index));
			bool selected = static_cast<int>(index) == _selectedLogEntry;
			if (ImGui::Selectable(_log[index].c_str(), selected))
				_selectedLogEntry = static_cast<int>(index);
			ImGui::PopID();
		}
	}
	ImGui::EndChild();
}

void Demo::Log(std::string entry)
{
	_log.push_front(std::move(entry));
	if (_log.size() > kMaxLogEntries)
		_log.pop_back();
	// The selection stays on the same entry as the list shifts down
	if (_selectedLogEntry >= 0)
		++_selectedLogEntry;
}

} // namespace demo

int main(int argc, char** argv)
{
	bevel::RegisterTheme({"Teal", demo::kTeal, false});
	std::optional<size_t> themeIndex = demo::ThemeFromArguments(std::span(argv + 1, argv + argc));
	if (!themeIndex)
	{
		std::string names;
		for (const bevel::Theme& theme : bevel::Themes())
			names += (names.empty() ? "" : "|") + theme.name;
		std::fprintf(stderr, "usage: %s [--theme %s]\n", argv[0], names.c_str());
		return 2;
	}
	return demo::Demo(*themeIndex).Run();
}
