// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "gpu/Check.hpp"
#include "gpu/Device.hpp"
#include "gpu/Instance.hpp"
#include "support/ImGuiTester.hpp"
#include "support/Test.hpp"
#include "ui/ConstellationView.hpp"

#include <array>
#include <imgui_impl_vulkan.h>
#include <optional>

namespace ui
{

// A constellation in a window that nobody sees, with ImGui's Vulkan backend for its image
class ConstellationViewTester final
{
public:
	ConstellationViewTester()
	{
		const VkFormat format = VK_FORMAT_R8G8B8A8_UNORM;
		ImGui_ImplVulkan_InitInfo info{};
		info.ApiVersion = gpu::kApiVersion;
		info.Instance = _instance.Handle();
		info.PhysicalDevice = device.PhysicalDevice();
		info.Device = device.Handle();
		info.QueueFamily = device.QueueFamily();
		info.Queue = device.Queue();
		info.DescriptorPoolSize = 8;
		info.MinImageCount = 2;
		info.ImageCount = 2;
		info.UseDynamicRendering = true;
		info.PipelineInfoMain.PipelineRenderingCreateInfo = {
			.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO,
			.colorAttachmentCount = 1,
			.pColorAttachmentFormats = &format,
		};
		info.CheckVkResultFn = [](VkResult result) { gpu::Check(result, "Drawing the UI"); };
		ImGui_ImplVulkan_Init(&info);
		view.emplace(device);
	}

	~ConstellationViewTester()
	{
		view.reset();
		ImGui_ImplVulkan_Shutdown();
	}

	// How many pictures the GPU has drawn in some frames
	int PicturesIn(int frames)
	{
		const int before = view->DrawnPictures();
		for (int frame = 0; frame < frames; ++frame)
			_ui.Frame();
		return view->DrawnPictures() - before;
	}

	std::optional<ConstellationView> view;
	float size = 200;
	ImU32 color = IM_COL32(100, 150, 250, 255);

private:
	gpu::Instance _instance{{}, true};
	gpu::Device device{_instance};
	test::ImGuiTester _ui{[this]
	{
		if (view)
			view->Draw(ImVec2(20, 30), size, 16'384, color);
	}};
};

TEST(ConstellationIsDrawnOnlyWhenItLooksDifferent)
{
	ConstellationViewTester tester;
	const std::array<std::complex<int16_t>, 2> symbols = {{{8'192, 8'192}, {-8'192, 8'192}}};
	CHECK_EQUAL(tester.PicturesIn(3), 1);
	tester.view->AddBatch(symbols);
	CHECK_EQUAL(tester.PicturesIn(3), 1);
	// Several in one frame are still one picture
	tester.view->AddBatch(symbols);
	tester.view->AddBatch(symbols);
	CHECK_EQUAL(tester.PicturesIn(3), 1);

	tester.size = 201;
	CHECK_EQUAL(tester.PicturesIn(3), 1);
	// Too large for the image that it had
	tester.size = 600;
	CHECK_EQUAL(tester.PicturesIn(3), 1);
	tester.size = 200;
	CHECK_EQUAL(tester.PicturesIn(3), 1);
	tester.color = IM_COL32(250, 150, 100, 255);
	CHECK_EQUAL(tester.PicturesIn(3), 1);

	tester.view->Clear();
	CHECK_EQUAL(tester.PicturesIn(3), 1);
	// There is nothing left to clear
	tester.view->Clear();
	CHECK_EQUAL(tester.PicturesIn(3), 0);
}

TEST(ConstellationIsASingleImage)
{
	ConstellationViewTester tester;
	const std::vector<std::complex<int16_t>> symbols(4'096);
	for (int batch = 0; batch < 4; ++batch)
		tester.view->AddBatch(symbols);
	tester.PicturesIn(1);
	CHECK(ImGui::GetDrawData()->TotalVtxCount < 100);
}

} // namespace ui
