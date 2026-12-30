// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdlib>
#include <functional>
#include <imgui.h>
#include <imgui_bevel/Bevel.hpp>
#include <imgui_bevel/DefaultFonts.hpp>
#include <imgui_bevel/Style.hpp>
#include <imgui_internal.h>
#include <string>
#include <vector>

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
		if (_isReadingText)
			ImGui::LogToBuffer();
		_render();
		if (_isReadingText)
		{
			_text = ImGui::GetCurrentContext()->LogBuffer.c_str();
			ImGui::LogFinish();
		}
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

	// The middles of all controls that the mouse meets on the straight way between two points, so that a test needs to
	// know only their order
	std::vector<ImVec2> FindControls(ImVec2 from, ImVec2 to)
	{
		std::vector<ImVec2> middles;
		ImGuiID current = 0;
		ImVec2 first;
		ImVec2 last = from;
		const float length = std::max(std::abs(to.x - from.x), std::abs(to.y - from.y));
		for (float way = 0; way <= length; way += 1)
		{
			const ImVec2 position = ImLerp(from, to, way / length);
			MoveTo(position);
			const ImGuiID hovered = ImGui::GetCurrentContext()->HoveredId;
			if (hovered != current)
			{
				if (current != 0)
					middles.push_back((first + last) * 0.5f);
				first = position;
				current = hovered;
			}
			last = position;
		}
		return middles;
	}

	// Whether a control lies there that isn't greyed out
	bool CanUse(ImVec2 position)
	{
		MoveTo(position);
		const ImGuiContext& context = *ImGui::GetCurrentContext();
		return context.HoveredId != 0 && !context.HoveredIdIsDisabled;
	}

	// All text in this frame that isn't drawn directly into a draw list
	std::string ReadText()
	{
		_isReadingText = true;
		Frame();
		_isReadingText = false;
		return _text;
	}

	// Of what covers everything else there in the last frame. Transparent where nothing is drawn.
	static ImU32 ColorAt(ImVec2 position)
	{
		ImU32 color = 0;
		for (const ImDrawList* const list : ImGui::GetDrawData()->CmdLists)
		{
			for (const ImDrawCmd& command : list->CmdBuffer)
			{
				if (!ImRect(command.ClipRect).Contains(position))
					continue;
				for (unsigned int index = 0; index < command.ElemCount; index += 3)
				{
					const ImDrawIdx* const corners = &list->IdxBuffer[static_cast<int>(command.IdxOffset + index)];
					const auto vertex = [list, &command, corners](int corner) -> const ImDrawVert&
					{
						return list->VtxBuffer[static_cast<int>(command.VtxOffset + corners[corner])];
					};
					const bool isOpaque = (vertex(0).col & IM_COL32_A_MASK) == IM_COL32_A_MASK;
					if (isOpaque && ImTriangleContainsPoint(vertex(0).pos, vertex(1).pos, vertex(2).pos, position))
						color = vertex(0).col;
				}
			}
		}
		return color;
	}

	// How far apart two colours may be in each channel. The ends of a gradient are only almost in their colour.
	static constexpr int kExactColor = 0;
	static constexpr int kGradientColor = 8;

	static bool IsLike(ImU32 color, ImU32 other, int tolerance)
	{
		for (int shift = 0; shift < 32; shift += 8)
		{
			if (std::abs(static_cast<int>(color >> shift & 0xFF) - static_cast<int>(other >> shift & 0xFF)) > tolerance)
				return false;
		}
		return true;
	}

	// Where something is drawn in exactly this colour, which ColorAt doesn't see where it is translucent. Only what
	// lies in the area counts.
	static ImRect Extent(ImU32 color, const ImRect& area = ImRect(-FLT_MAX, -FLT_MAX, FLT_MAX, FLT_MAX),
		int tolerance = kExactColor)
	{
		ImRect extent(FLT_MAX, FLT_MAX, -FLT_MAX, -FLT_MAX);
		for (const ImDrawList* const list : ImGui::GetDrawData()->CmdLists)
		{
			for (const ImDrawVert& vertex : list->VtxBuffer)
			{
				if (IsLike(vertex.col, color, tolerance) && area.Contains(vertex.pos))
					extent.Add(vertex.pos);
			}
		}
		return extent;
	}

	// The row of a list that is tinted as the one picked last, -1 without one
	static int MarkedRow(const ImRect& list, float rowHeight)
	{
		const ImU32 tint = bevel::WithAlpha(bevel::GetStyle().colors.accent, bevel::kListSelectedAlpha);
		const ImRect marked = Extent(tint, list);
		return marked.Min.y < marked.Max.y ? static_cast<int>((marked.GetCenter().y - list.Min.y) / rowHeight) : -1;
	}

private:
	const std::function<void()> _render;
	bool _isReadingText = false;
	std::string _text;
};

} // namespace test
