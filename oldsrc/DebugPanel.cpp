#include "DebugPanel.h"
#include "AppContext.h"
#include "Console.h"
#include "Cvar.h"
#include "Effects.h"
#include "Entity.h"
#include "FileSystem.h"
#include "Log.h"
#include "Map.h"
#include "StudioModel.h"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

AppContext& GetAppContext();

namespace
{
	// A number the game asked to move with a slider
	struct Tunable
	{
		std::string group;
		std::string name;
		i32 type = TUNABLE_FLOAT;
		void* value = nullptr;
		double minValue = 0.0;
		double maxValue = 1.0;
	};

	struct GameCommand
	{
		std::string name;
		GameCommandFunc_a function = nullptr; // null once the game is gone
	};

	std::vector<Tunable> g_tunables;
	// Slots are never removed: the console's callbacks keep an index into this list
	std::vector<GameCommand> g_gameCommands;
	DebugPanelOps g_ops = {};
	bool g_hasOps = false;
	bool g_open = false;
	u32 g_selected = 0;       // entity index chosen in the list
	bool g_onlyDamageable = true;
	char g_filter[48] = {};
	Cvar* g_drawHitboxes = nullptr;
	int g_showTab = -1;       // a tab the command asked for, shown on the next frame (0 entities, 1 values, 2 toggles)

	constexpr int kMaxMonsterRows = 128;
	constexpr int kMaxHitboxesPerEntity = 48;
	constexpr int kMaxDrawnHitboxes = 160; // 12 segments each, within the debug line budget

	bool EqualsNoCase(const char* a, const char* b)
	{
		for (; *a && *b; ++a, ++b)
		{
			if (std::tolower(static_cast<unsigned char>(*a)) != std::tolower(static_cast<unsigned char>(*b)))
				return false;
		}
		return *a == *b;
	}

	bool ContainsNoCase(const std::string& text, const char* part)
	{
		if (*part == '\0')
			return true;
		auto lower = [](unsigned char c) { return static_cast<char>(std::tolower(c)); };
		std::string a(text.size(), ' '), b(std::strlen(part), ' ');
		std::transform(text.begin(), text.end(), a.begin(), lower);
		std::transform(part, part + b.size(), b.begin(), lower);
		return a.find(b) != std::string::npos;
	}

	// The panel's rows of monsters, asked for once a frame
	MonsterDebugInfo g_monsters[kMaxMonsterRows];
	int g_monsterCount = 0;

	void CollectMonsters()
	{
		g_monsterCount = 0;
		if (!g_hasOps || !g_ops.monsterCount || !g_ops.getMonster)
			return;
		const u32 slots = g_ops.monsterCount();
		for (u32 slot = 0; slot < slots && g_monsterCount < kMaxMonsterRows; ++slot)
		{
			MonsterDebugInfo info = {};
			if (g_ops.getMonster(slot, &info))
				g_monsters[g_monsterCount++] = info;
		}
	}

	const MonsterDebugInfo* FindMonster(EntityHandle handle)
	{
		for (int i = 0; i < g_monsterCount; ++i)
		{
			if (g_monsters[i].handle == handle)
				return &g_monsters[i];
		}
		return nullptr;
	}

	// A checkbox bound to an integer cvar; greyed out text when the game has not registered it
	void CvarCheckbox(const char* label, const char* cvarName, int onValue = 1)
	{
		Cvar* cvar = Cvar_Find(cvarName);
		if (!cvar)
		{
			ImGui::TextDisabled("%s (cvar %s is not there)", label, cvarName);
			return;
		}
		bool on = onValue == 1 ? cvar->intValue != 0 : cvar->intValue >= onValue;
		if (ImGui::Checkbox(label, &on))
		{
			char value[16];
			std::snprintf(value, sizeof(value), "%d", on ? onValue : 0);
			Cvar_Set(*cvar, value, false);
		}
		if (ImGui::IsItemHovered())
			ImGui::SetTooltip("%s: %s", cvarName, cvar->description.c_str());
	}

	void DrawToggles()
	{
		CvarCheckbox("God mode", "god");
		CvarCheckbox("No target (monsters ignore the player)", "notarget");
		CvarCheckbox("Draw hit boxes", "r_drawhitboxes");
		CvarCheckbox("Draw walking graph (ai_debug_paths 2)", "ai_debug_paths", 2);
		CvarCheckbox("Draw senses", "ai_debug_senses");
		CvarCheckbox("Log monster decisions", "ai_debug_log");
		CvarCheckbox("Freeze monster brains (ai_think 0)", "ai_think", 0);
	}

	void DrawEntities()
	{
		ImGui::Checkbox("Only what takes damage", &g_onlyDamageable);
		ImGui::SameLine();
		ImGui::SetNextItemWidth(160.0f);
		ImGui::InputText("class filter", g_filter, sizeof(g_filter));

		if (ImGui::BeginTable("entities", 7, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_Borders | ImGuiTableFlags_SizingFixedFit,
			ImVec2(0.0f, 220.0f)))
		{
			ImGui::TableSetupScrollFreeze(0, 1);
			ImGui::TableSetupColumn("#");
			ImGui::TableSetupColumn("class");
			ImGui::TableSetupColumn("health");
			ImGui::TableSetupColumn("mood");
			ImGui::TableSetupColumn("intent");
			ImGui::TableSetupColumn("enemy");
			ImGui::TableSetupColumn("origin");
			ImGui::TableHeadersRow();
			const u32 count = Entity_Count();
			for (u32 i = 1; i < count; ++i)
			{
				const Entity* entity = Entity_ByIndex(i);
				if (!entity || entity->IsRemoved())
					continue;
				if (g_onlyDamageable && !entity->takeDamage)
					continue;
				if (!ContainsNoCase(entity->classname, g_filter))
					continue;
				const MonsterDebugInfo* monster = FindMonster(entity->Handle());
				ImGui::TableNextRow();
				ImGui::TableSetColumnIndex(0);
				char id[16];
				std::snprintf(id, sizeof(id), "%u", i);
				if (ImGui::Selectable(id, g_selected == i, ImGuiSelectableFlags_SpanAllColumns))
					g_selected = i;
				ImGui::TableSetColumnIndex(1);
				ImGui::TextUnformatted(entity->classname.c_str());
				ImGui::TableSetColumnIndex(2);
				ImGui::Text("%.0f%s", entity->health, entity->deadFlag ? " dead" : "");
				ImGui::TableSetColumnIndex(3);
				ImGui::TextUnformatted(monster ? monster->mood : "-");
				ImGui::TableSetColumnIndex(4);
				ImGui::TextUnformatted(monster ? monster->intent : "-");
				ImGui::TableSetColumnIndex(5);
				if (monster && monster->enemy != INVALID_HANDLE)
					ImGui::Text("%u (%.0f)", monster->enemy & (ENTITY_MAX - 1), monster->enemyDistance);
				else
					ImGui::TextUnformatted("-");
				ImGui::TableSetColumnIndex(6);
				ImGui::Text("%.0f %.0f %.0f", entity->origin[0], entity->origin[1], entity->origin[2]);
			}
			ImGui::EndTable();
		}

		// What the chosen monster senses
		const Entity* chosen = Entity_ByIndex(g_selected);
		const MonsterDebugInfo* monster = chosen ? FindMonster(chosen->Handle()) : nullptr;
		if (!monster)
		{
			ImGui::TextDisabled("Pick a monster in the list to see what it senses.");
			return;
		}
		ImGui::Separator();
		ImGui::Text("%s #%u: %s, intent %s%s%s", monster->classname, g_selected, monster->mood, monster->intent,
			monster->scripted ? ", scripted" : "", monster->dead ? ", dead" : "");
		ImGui::Text("health %.0f   eye height %.0f   view range %.0f   field of view %.0f   hearing x%.2f (x%.2f behind walls)",
			monster->health, monster->eyeHeight, monster->viewRange, monster->fieldOfView, monster->hearingScale, monster->occludedHearing);
		if (monster->enemy != INVALID_HANDLE)
			ImGui::Text("enemy #%u at %.0f units, %s", monster->enemy & (ENTITY_MAX - 1), monster->enemyDistance, monster->enemyVisible ? "in sight" : "out of sight");
		else
			ImGui::TextUnformatted("no enemy");
		if (monster->memoryAge >= 0.0f)
			ImGui::Text("last saw its enemy %.1f s ago", monster->memoryAge);
		else
			ImGui::TextUnformatted("remembers no sighting");
		if (monster->heardAge >= 0.0f)
			ImGui::Text("last noise heard %.1f s ago", monster->heardAge);
		else
			ImGui::TextUnformatted("has heard nothing");
	}

	void DrawTunables()
	{
		if (g_tunables.empty())
		{
			ImGui::TextDisabled("The game registered no values.");
			return;
		}
		ImGui::TextWrapped("Sliders write into the running game. A reload_config (or a change of the file) puts the file's values back.");
		std::string group;
		bool groupOpen = false;
		for (size_t i = 0; i < g_tunables.size(); ++i)
		{
			Tunable& t = g_tunables[i];
			if (t.group != group)
			{
				group = t.group;
				if (i == 0)
					ImGui::SetNextItemOpen(true, ImGuiCond_Once); // the first group open, so the sliders are seen at once
				groupOpen = ImGui::CollapsingHeader(group.c_str());
			}
			if (!groupOpen)
				continue;
			ImGui::PushID(static_cast<int>(i));
			ImGui::SetNextItemWidth(260.0f);
			if (t.type == TUNABLE_DOUBLE)
			{
				double min = t.minValue, max = t.maxValue;
				ImGui::SliderScalar(t.name.c_str(), ImGuiDataType_Double, t.value, &min, &max, "%.3f");
			}
			else
			{
				ImGui::SliderFloat(t.name.c_str(), static_cast<float*>(t.value), static_cast<float>(t.minValue), static_cast<float>(t.maxValue), "%.3f");
			}
			ImGui::PopID();
		}
	}

	void QueueBox(const float corners[8][3], const float color[4])
	{
		// Edges: the corners that differ in one bit
		static const int kEdges[12][2] = { { 0, 1 }, { 2, 3 }, { 4, 5 }, { 6, 7 }, { 0, 2 }, { 1, 3 }, { 4, 6 }, { 5, 7 }, { 0, 4 }, { 1, 5 }, { 2, 6 }, { 3, 7 } };
		for (const auto& edge : kEdges)
			Effects_AddDebugLine(corners[edge[0]], corners[edge[1]], color);
	}
}

// ---- Commands ----

void DebugPanel_RegisterCommands(Console& console)
{
	g_drawHitboxes = Cvar_Register("r_drawhitboxes", "0", CVAR_NONE, "Draw the hit boxes of entities that take damage (coloured by hit group)");
	console.RegisterCommand("debugpanel", [](const std::vector<std::string>& args)
		{
			g_open = args.size() > 1 ? std::atoi(args[1].c_str()) != 0 : !g_open;
			if (args.size() > 2)
			{
				// A script can pick the tab, as it cannot click
				static const char* const kTabs[] = { "entities", "values", "toggles" };
				for (int i = 0; i < 3; ++i)
					g_showTab = EqualsNoCase(args[2].c_str(), kTabs[i]) ? i : g_showTab;
			}
			Log_Printf(LogLevel::Info, "Debug panel %s", g_open ? "on (open the console to click it)" : "off");
		}, "Show or hide the debug panel: debugpanel [0|1] [entities|values|toggles]");
}

// ---- Drawing ----

void DebugPanel_Draw()
{
	if (!g_open)
		return;
	ImGui::SetNextWindowPos(ImVec2(16.0f, 16.0f), ImGuiCond_FirstUseEver);
	ImGui::SetNextWindowSize(ImVec2(620.0f, 520.0f), ImGuiCond_FirstUseEver);
	if (!ImGui::Begin("Debug panel", &g_open))
	{
		ImGui::End();
		return;
	}
	const MapData* map = Map_GetCurrent();
	ImGui::Text("map: %s   entities: %u", map ? map->name.c_str() : "(none)", Entity_Count());
	CollectMonsters();
	if (ImGui::BeginTabBar("debugtabs"))
	{
		const ImGuiTabItemFlags select0 = g_showTab == 0 ? ImGuiTabItemFlags_SetSelected : 0;
		const ImGuiTabItemFlags select1 = g_showTab == 1 ? ImGuiTabItemFlags_SetSelected : 0;
		const ImGuiTabItemFlags select2 = g_showTab == 2 ? ImGuiTabItemFlags_SetSelected : 0;
		g_showTab = -1;
		if (ImGui::BeginTabItem("Entities", nullptr, select0))
		{
			DrawEntities();
			ImGui::EndTabItem();
		}
		if (ImGui::BeginTabItem("Values", nullptr, select1))
		{
			DrawTunables();
			ImGui::EndTabItem();
		}
		if (ImGui::BeginTabItem("Toggles", nullptr, select2))
		{
			DrawToggles();
			ImGui::EndTabItem();
		}
		ImGui::EndTabBar();
	}
	ImGui::End();
}

void DebugPanel_DrawWorldOverlays()
{
	if (!g_drawHitboxes || g_drawHitboxes->intValue == 0 || !Map_GetCurrent())
		return;
	static const float kGroupColors[HITGROUP_COUNT][4] = {
		{ 0.6f, 0.6f, 0.6f, 1.0f }, // generic
		{ 1.0f, 0.2f, 0.2f, 1.0f }, // head
		{ 1.0f, 0.7f, 0.1f, 1.0f }, // chest
		{ 1.0f, 1.0f, 0.2f, 1.0f }, // stomach
		{ 0.2f, 1.0f, 0.4f, 1.0f }, // left arm
		{ 0.2f, 1.0f, 0.8f, 1.0f }, // right arm
		{ 0.3f, 0.5f, 1.0f, 1.0f }, // left leg
		{ 0.7f, 0.3f, 1.0f, 1.0f }, // right leg
	};
	static float corners[kMaxHitboxesPerEntity][8][3];
	static int groups[kMaxHitboxesPerEntity];
	int drawn = 0;
	const u32 count = Entity_Count();
	for (u32 i = 1; i < count && drawn < kMaxDrawnHitboxes; ++i)
	{
		const Entity* entity = Entity_ByIndex(i);
		if (!entity || entity->IsRemoved() || !entity->takeDamage)
			continue;
		int boxes = 0;
		if (entity->modelKind == EntityModelKind::Studio && entity->renderHandle != 0)
			boxes = Studio_GetHitboxCorners(entity->renderHandle, corners, groups, kMaxHitboxesPerEntity);
		for (int b = 0; b < boxes && drawn < kMaxDrawnHitboxes; ++b, ++drawn)
		{
			const int group = groups[b] >= 0 && groups[b] < HITGROUP_COUNT ? groups[b] : 0;
			QueueBox(corners[b], kGroupColors[group]);
		}
		if (boxes == 0 && i != ENTITY_PLAYER)
		{
			// No hit boxes: bullets use the entity's own box, so that is what to show
			float box[8][3];
			for (int corner = 0; corner < 8; ++corner)
			{
				box[corner][0] = (corner & 1) ? entity->absmax[0] : entity->absmin[0];
				box[corner][1] = (corner & 2) ? entity->absmax[1] : entity->absmin[1];
				box[corner][2] = (corner & 4) ? entity->absmax[2] : entity->absmin[2];
			}
			QueueBox(box, kGroupColors[0]);
			++drawn;
		}
	}
}

void DebugPanel_GameUnloading()
{
	g_tunables.clear();
	g_hasOps = false;
	g_ops = DebugPanelOps();
	for (GameCommand& command : g_gameCommands)
		command.function = nullptr;
}

// ---- EngineAPI ----

u32 DebugApi_ReadTextFile(const char* path, char* outText, u32 outSize)
{
	if (!outText || outSize == 0)
		return 0;
	outText[0] = '\0';
	if (!path)
		return 0;
	std::vector<uint8_t> data;
	if (!FS_ReadFile(path, data) || data.empty())
		return 0;
	const size_t length = (std::min)(data.size(), static_cast<size_t>(outSize - 1));
	std::memcpy(outText, data.data(), length);
	outText[length] = '\0';
	return static_cast<u32>(length);
}

bool DebugApi_GetFileTime(const char* path, u64* outTime)
{
	uint64_t time = 0;
	if (!path || !outTime || !FS_FileTime(path, time))
		return false;
	*outTime = time;
	return true;
}

u32 DebugApi_GetMapName(char* outName, u32 outSize)
{
	if (!outName || outSize == 0)
		return 0;
	outName[0] = '\0';
	const MapData* map = Map_GetCurrent();
	if (!map)
		return 0;
	std::snprintf(outName, outSize, "%s", map->name.c_str());
	return static_cast<u32>(std::strlen(outName));
}

bool DebugApi_RegisterCommand(const char* name, GameCommandFunc_a function, const char* description)
{
	Console* console = GetAppContext().console;
	if (!console || !name || name[0] == '\0' || !function)
		return false;
	for (GameCommand& command : g_gameCommands)
	{
		if (EqualsNoCase(command.name.c_str(), name))
		{
			command.function = function; // the game came back after a reload: same console entry
			return true;
		}
	}
	if (console->HasCommand(name))
	{
		Log_Printf(LogLevel::Warning, "The game could not add the command %s: the name is taken", name);
		return false;
	}
	const size_t slot = g_gameCommands.size();
	g_gameCommands.push_back({ name, function });
	console->RegisterCommand(name, [slot](const std::vector<std::string>& args)
		{
			if (slot >= g_gameCommands.size() || !g_gameCommands[slot].function)
				return;
			const char* argv[16] = {};
			int argc = 0;
			for (const std::string& arg : args)
			{
				if (argc < 16)
					argv[argc++] = arg.c_str();
			}
			g_gameCommands[slot].function(argc, argv);
		}, description ? description : "");
	return true;
}

bool DebugApi_RegisterTunable(const char* group, const char* name, i32 type, void* value, f64 minValue, f64 maxValue)
{
	if (!group || !name || !value || (type != TUNABLE_FLOAT && type != TUNABLE_DOUBLE) || !(minValue < maxValue))
		return false;
	Tunable tunable;
	tunable.group = group;
	tunable.name = name;
	tunable.type = type;
	tunable.value = value;
	tunable.minValue = minValue;
	tunable.maxValue = maxValue;
	g_tunables.push_back(std::move(tunable));
	return true;
}

void DebugApi_ClearTunables()
{
	g_tunables.clear();
}

void DebugApi_SetPanelOps(const DebugPanelOps* ops)
{
	g_hasOps = ops != nullptr;
	g_ops = ops ? *ops : DebugPanelOps();
}
