// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <functional>
#include <imgui.h>
#include <imgui_bevel/DefaultFonts.hpp>
#include <imgui_bevel/Style.hpp>

namespace test
{

// ImGui without a window and a renderer, for tests that use the mouse and the keys
class ImGuiTester final
{
public:
	// Draws the UI, in a window that fills the screen
	explicit ImGuiTester(std::function<void()> render) : _render(std::move(render))
	{
		ImGui::CreateContext();
		ImGuiIO& io = ImGui::GetIO();
		io.IniFilename = nullptr;
		io.DisplaySize = ImVec2(1000, 700);
		io.DeltaTime = 1.0f / 60;
		io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures | ImGuiBackendFlags_RendererHasVtxOffset;
		// Every event gets a frame of its own otherwise, which the tests do themselves
		io.ConfigInputTrickleEventQueue = false;
		bevel::LoadDefaultFonts();
		Frame();
		Frame();
	}

	~ImGuiTester()
	{
		bevel::GetStyle() = bevel::Style();
		ImGui::DestroyContext();
	}

	ImGuiTester(const ImGuiTester&) = delete;
	ImGuiTester& operator=(const ImGuiTester&) = delete;

	void Frame()
	{
		ImGui::NewFrame();
		ImGui::SetNextWindowPos(ImVec2(0, 0));
		ImGui::SetNextWindowSize(ImGui::GetIO().DisplaySize);
		ImGui::Begin("test", nullptr, ImGuiWindowFlags_NoDecoration);
		_render();
		ImGui::End();
		ImGui::Render();
		for (ImTextureData* const texture : ImGui::GetPlatformIO().Textures)
		{
			if (texture->Status == ImTextureStatus_WantCreate || texture->Status == ImTextureStatus_WantUpdates)
				texture->SetStatus(ImTextureStatus_OK);
		}
	}

	void MoveTo(ImVec2 position)
	{
		ImGui::GetIO().AddMousePosEvent(position.x, position.y);
		Frame();
	}

	void Wheel(float notches)
	{
		ImGui::GetIO().AddMouseWheelEvent(0, notches);
		Frame();
	}

	void Press(ImGuiMouseButton button = ImGuiMouseButton_Left)
	{
		ImGui::GetIO().AddMouseButtonEvent(button, true);
		Frame();
	}

	void Release(ImGuiMouseButton button = ImGuiMouseButton_Left)
	{
		ImGui::GetIO().AddMouseButtonEvent(button, false);
		Frame();
	}

	void Click(ImVec2 position)
	{
		MoveTo(position);
		Press();
		Release();
		// A text field that the click opens gets the keyboard two frames later
		Frame();
		Frame();
	}

	void Key(ImGuiKey key)
	{
		ImGui::GetIO().AddKeyEvent(key, true);
		Frame();
		ImGui::GetIO().AddKeyEvent(key, false);
		Frame();
	}

	void Type(const char* text)
	{
		ImGui::GetIO().AddInputCharactersUTF8(text);
		Frame();
	}

private:
	const std::function<void()> _render;
};

} // namespace test
