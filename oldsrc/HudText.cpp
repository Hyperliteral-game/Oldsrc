#include "HudText.h"

#include "imgui.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

namespace
{
	// A game that asks for more than this in a frame is looping; the rest is dropped
	constexpr size_t kMaxEntries = 128;
	constexpr size_t kMaxTextLength = 256;

	struct Entry
	{
		float x, y;
		std::string text;
		Color4f color;
		float scale;
	};

	std::vector<Entry> g_entries;
}

void HudText_Add(f32 x, f32 y, const char* text, Color4f color, f32 scale)
{
	if (!text || g_entries.size() >= kMaxEntries || !std::isfinite(x) || !std::isfinite(y))
		return;
	Entry entry;
	entry.x = x;
	entry.y = y;
	entry.text.assign(text, strnlen(text, kMaxTextLength));
	entry.color = color;
	entry.scale = std::isfinite(scale) ? std::clamp(scale, 0.25f, 8.0f) : 1.0f;
	g_entries.push_back(std::move(entry));
}

void HudText_Draw()
{
	ImDrawList* list = ImGui::GetBackgroundDrawList();
	for (const Entry& entry : g_entries)
	{
		const auto channel = [](float v) { return static_cast<int>(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f); };
		const ImU32 color = IM_COL32(channel(entry.color.r), channel(entry.color.g), channel(entry.color.b), channel(entry.color.a));
		const float size = ImGui::GetFontSize() * entry.scale;
		// A one pixel shadow keeps the text readable over bright walls
		list->AddText(nullptr, size, ImVec2(entry.x + 1.0f, entry.y + 1.0f), IM_COL32(0, 0, 0, channel(entry.color.a * 0.8f)), entry.text.c_str());
		list->AddText(nullptr, size, ImVec2(entry.x, entry.y), color, entry.text.c_str());
	}
	g_entries.clear();
}

void HudText_Clear()
{
	g_entries.clear();
}
