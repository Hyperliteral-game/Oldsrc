#include "Map.h"
#include "AppContext.h"
#include "Camera.h"
#include "Console.h"
#include "FileSystem.h"
#include "Log.h"
#include "MapRender.h"
#include "StudioModel.h"
#include "WadManager.h"

#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace
{
	// Sky used when worldspawn has no "skyname", as in GoldSrc
	constexpr const char* kDefaultSkyName = "desert";

	// Eye height above the player origin (GoldSrc's VEC_VIEW), so the free camera starts where a
	// player standing on info_player_start would look from
	constexpr float kViewHeight = 28.0f;

	// The light style patterns every GoldSrc map starts with (set by the game in worldspawn):
	// 'a' is dark, 'm' normal, 'z' double brightness, one letter per tenth of a second.
	// 32..62 are for switchable lights and come from the map's light entities.
	const char* const kStandardLightStyles[] =
	{
		"m",                                                   // 0 normal
		"mmnmmommommnonmmonqnmmo",                             // 1 flicker A
		"abcdefghijklmnopqrstuvwxyzyxwvutsrqponmlkjihgfedcba", // 2 slow strong pulse
		"mmmmmaaaaammmmmaaaaaabcdefgabcdefg",                  // 3 candle A
		"mamamamamama",                                        // 4 fast strobe
		"jklmnopqrstuvwxyzyxwvutsrqponmlkj",                   // 5 gentle pulse
		"nmonqnmomnmomomno",                                   // 6 flicker B
		"mmmaaaabcdefgmmmmaaaammmaamm",                        // 7 candle B
		"mmmaaammmaaammmabcdefaaaammmmabcdefmmmaaaa",          // 8 candle C
		"aaaaaaaazzzzzzzz",                                    // 9 slow strobe
		"mmamammmmammamamaaamammma",                           // 10 fluorescent flicker
		"abcdefghijklmnopqrrqponmlkjihgfedcba",                // 11 slow pulse, no black
		"mmnnmmnnnmmnn",                                       // 12 underwater mutation
	};
	constexpr int kFirstSwitchableStyle = 32;
	constexpr int kLightStartOff = 1; // light spawnflags: starts switched off

	std::unique_ptr<MapData> g_map;
	std::string g_lightStyles[MAP_MAX_LIGHTSTYLES];
	// WADs this map mounted, so disconnect takes out only those and keeps any from wad_add
	std::vector<std::string> g_mountedWads;

	std::string ToLower(std::string text)
	{
		for (char& c : text)
		{
			c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
		}
		return text;
	}

	// "maps/foo.bsp", "foo.bsp" and "foo" all name map foo
	std::string MapBaseName(const std::string& name)
	{
		std::string base = name;
		const size_t slash = base.find_last_of("/\\");
		if (slash != std::string::npos)
		{
			base = base.substr(slash + 1);
		}
		if (base.size() > 4 && ToLower(base.substr(base.size() - 4)) == ".bsp")
		{
			base.resize(base.size() - 4);
		}
		return base;
	}

	// Up to three numbers from a key such as "origin" "-320 0 37"; missing ones stay as they are
	void ParseVector(const std::string* value, float out[3])
	{
		if (!value)
		{
			return;
		}
		const char* text = value->c_str();
		for (int i = 0; i < 3; ++i)
		{
			char* end = nullptr;
			const float number = std::strtof(text, &end);
			if (end == text)
			{
				return;
			}
			out[i] = std::isfinite(number) ? number : 0.0f;
			text = end;
		}
	}

	// "angles" "pitch yaw roll", or the older single "angle" yaw where -1 is up and -2 is down
	void ParseAngles(const BspEntity& entity, float out[3])
	{
		if (const std::string* angles = entity.Find("angles"))
		{
			ParseVector(angles, out);
			return;
		}
		if (const std::string* angle = entity.Find("angle"))
		{
			const float yaw = std::strtof(angle->c_str(), nullptr);
			if (yaw == -1.0f)
				out[0] = -90.0f;
			else if (yaw == -2.0f)
				out[0] = 90.0f;
			else
				out[1] = yaw;
		}
	}

	// The angles a brush entity is drawn with. The game DLL's movers (doors, buttons, plats,
	// conveyors) read "angle" as their move direction and then zero pev->angles, walls and
	// illusionaries zero them, and breakables clear the yaw they keep for their gibs. Rotating
	// these would turn their world space vertices about the map origin.
	void BrushEntityAngles(const std::string& classname, float angles[3])
	{
		static const char* const kAnglesCleared[] = {
			"func_door", "func_water", "momentary_door", "func_button", "func_conveyor",
			"func_plat", "func_platrot", "func_trackchange", "func_trackautochange",
			"func_wall", "func_wall_toggle", "func_illusionary",
		};
		for (const char* name : kAnglesCleared)
		{
			if (classname == name)
			{
				angles[0] = angles[1] = angles[2] = 0.0f;
				return;
			}
		}
		if (classname == "func_breakable")
		{
			angles[1] = 0.0f;
		}
	}

	int IntValue(const BspEntity& entity, const char* key, int fallback)
	{
		const std::string* value = entity.Find(key);
		return value ? std::atoi(value->c_str()) : fallback;
	}

	float FloatValue(const BspEntity& entity, const char* key, float fallback)
	{
		const std::string* value = entity.Find(key);
		const float number = value ? std::strtof(value->c_str(), nullptr) : fallback;
		return std::isfinite(number) ? number : fallback;
	}

	void ResetLightStyles()
	{
		for (int i = 0; i < MAP_MAX_LIGHTSTYLES; ++i)
		{
			g_lightStyles[i].clear();
		}
		for (int i = 0; i < static_cast<int>(sizeof(kStandardLightStyles) / sizeof(kStandardLightStyles[0])); ++i)
		{
			g_lightStyles[i] = kStandardLightStyles[i];
		}
		// Kept dark for testing, as in the game's worldspawn
		g_lightStyles[63] = "a";
	}

	// The game side of GoldSrc's light entities: a light with a switchable style (32 and up)
	// sets that style to its "pattern", to "a" when it starts off, or else to "m"
	void ApplyLightEntity(const BspEntity& entity)
	{
		const int style = IntValue(entity, "style", 0);
		if (style < kFirstSwitchableStyle || style >= MAP_MAX_LIGHTSTYLES)
		{
			return;
		}
		const std::string* pattern = entity.Find("pattern");
		if (IntValue(entity, "spawnflags", 0) & kLightStartOff)
			g_lightStyles[style] = "a";
		else if (pattern && !pattern->empty())
			g_lightStyles[style] = *pattern;
		else
			g_lightStyles[style] = "m";
	}

	// worldspawn's "wad" key lists the WADs the map was compiled with as the mapper's full paths
	// ("\half-life\valve\halflife.wad;..."). Only the file name is kept and looked up through the
	// search paths, as GoldSrc does, so the map works wherever the game is installed.
	void MountMapWads(const BspEntity& world)
	{
		const std::string* wadList = world.Find("wad");
		if (!wadList)
		{
			return;
		}
		size_t start = 0;
		while (start <= wadList->size())
		{
			size_t end = wadList->find(';', start);
			if (end == std::string::npos)
			{
				end = wadList->size();
			}
			std::string path = wadList->substr(start, end - start);
			start = end + 1;

			const size_t slash = path.find_last_of("/\\");
			if (slash != std::string::npos)
			{
				path = path.substr(slash + 1);
			}
			while (!path.empty() && std::isspace(static_cast<unsigned char>(path.back())))
			{
				path.pop_back();
			}
			if (path.empty() || Wad_IsMounted(path.c_str()))
			{
				continue;
			}
			// A missing WAD is only a warning: its textures show up as checkers
			if (Wad_Mount(path.c_str()))
			{
				g_mountedWads.push_back(path);
			}
		}
	}

	void ReadEntities(MapData& map)
	{
		const BspFile& bsp = map.bsp;
		const BspEntity* spawn = nullptr;
		for (const BspEntity& entity : bsp.entities)
		{
			const std::string* classnameValue = entity.Find("classname");
			const std::string classname = classnameValue ? ToLower(*classnameValue) : std::string();
			if (classname == "worldspawn")
			{
				const std::string* skyName = entity.Find("skyname");
				if (skyName && !skyName->empty())
				{
					map.skyName = *skyName;
				}
				continue;
			}
			if (classname == "info_player_start" || (classname == "info_player_deathmatch" && !spawn))
			{
				if (!spawn || classname == "info_player_start")
				{
					spawn = &entity;
				}
				continue;
			}
			if (classname == "light" || classname == "light_spot")
			{
				ApplyLightEntity(entity);
				continue;
			}

			const std::string* model = entity.Find("model");
			if (model && model->size() > 4 && ToLower(model->substr(model->size() - 4)) == ".mdl")
			{
				// The keys GoldSrc's cycler and env_model read; "scale" 0 means 1
				MapModelEntity studio;
				studio.classname = classname;
				studio.model = *model;
				ParseVector(entity.Find("origin"), studio.origin);
				ParseAngles(entity, studio.angles);
				studio.sequence = IntValue(entity, "sequence", 0);
				studio.frame = FloatValue(entity, "frame", 0.0f);
				studio.framerate = FloatValue(entity, "framerate", 1.0f);
				studio.skin = IntValue(entity, "skin", 0);
				studio.body = IntValue(entity, "body", 0);
				studio.scale = FloatValue(entity, "scale", 1.0f);
				studio.renderMode = IntValue(entity, "rendermode", kRenderNormal);
				if (studio.renderMode < kRenderNormal || studio.renderMode > kRenderTransAdd)
				{
					studio.renderMode = kRenderNormal;
				}
				const int amount = IntValue(entity, "renderamt", 0);
				studio.renderAmount = static_cast<float>(amount < 0 ? 0 : (amount > 255 ? 255 : amount));
				map.modelEntities.push_back(studio);
				continue;
			}
			if (!model || model->size() < 2 || (*model)[0] != '*')
			{
				continue;
			}
			// Triggers are invisible in game (the game DLL hides them), so they are not drawn
			if (classname.rfind("trigger_", 0) == 0)
			{
				continue;
			}
			const long modelIndex = std::strtol(model->c_str() + 1, nullptr, 10);
			if (modelIndex <= 0 || static_cast<size_t>(modelIndex) >= bsp.models.size())
			{
				Log_Printf(LogLevel::Warning, "%s: %s refers to brush model %s, which the map does not have",
					map.name.c_str(), classname.c_str(), model->c_str());
				continue;
			}

			MapBrushEntity brush;
			brush.classname = classname;
			brush.model = static_cast<size_t>(modelIndex);
			ParseVector(entity.Find("origin"), brush.origin);
			ParseAngles(entity, brush.angles);
			BrushEntityAngles(classname, brush.angles);
			brush.renderMode = IntValue(entity, "rendermode", kRenderNormal);
			if (brush.renderMode < kRenderNormal || brush.renderMode > kRenderTransAdd)
			{
				brush.renderMode = kRenderNormal;
			}
			const int amount = IntValue(entity, "renderamt", 0);
			brush.renderAmount = static_cast<float>(amount < 0 ? 0 : (amount > 255 ? 255 : amount));
			ParseVector(entity.Find("rendercolor"), brush.renderColor);
			for (float& channel : brush.renderColor)
			{
				channel = channel < 0.0f ? 0.0f : (channel > 255.0f ? 255.0f : channel);
			}
			const std::string* frame = entity.Find("frame");
			brush.alternateFrames = frame && std::strtof(frame->c_str(), nullptr) != 0.0f;
			map.brushEntities.push_back(brush);
		}

		if (spawn)
		{
			map.hasSpawn = true;
			ParseVector(spawn->Find("origin"), map.spawnOrigin);
			ParseAngles(*spawn, map.spawnAngles);
		}
	}

	void UnmountMapWads()
	{
		for (const std::string& path : g_mountedWads)
		{
			Wad_Unmount(path.c_str());
		}
		g_mountedWads.clear();
	}
}

bool Map_Load(const char* name)
{
	const std::string baseName = MapBaseName(name ? name : "");
	if (baseName.empty())
	{
		Log_Write(LogLevel::Warning, "map: no map name given");
		return false;
	}
	const std::string path = "maps/" + baseName + ".bsp";

	std::vector<uint8_t> data;
	if (!FS_ReadFile(path.c_str(), data))
	{
		Log_Printf(LogLevel::Error, "map: %s not found (\"maps\" lists the maps)", path.c_str());
		return false;
	}
	std::string error;
	std::optional<BspFile> bsp = ParseBsp(data.data(), data.size(), &error);
	if (!bsp)
	{
		Log_Printf(LogLevel::Error, "map: %s is not a valid BSP v30 file: %s", path.c_str(), error.c_str());
		return false;
	}
	if (bsp->models.empty())
	{
		Log_Printf(LogLevel::Error, "map: %s has no world model", path.c_str());
		return false;
	}

	Map_Unload();

	auto map = std::make_unique<MapData>();
	map->name = baseName;
	map->bsp = std::move(*bsp);
	ResetLightStyles();
	map->skyName = kDefaultSkyName;
	ReadEntities(*map);
	if (!map->bsp.entities.empty())
	{
		MountMapWads(map->bsp.entities[0]);
	}

	if (!MapRender_Load(*map))
	{
		Log_Printf(LogLevel::Error, "map: could not build the renderer data for %s", path.c_str());
		UnmountMapWads();
		return false;
	}
	g_map = std::move(map);

	// After g_map is set: the models sample its lightmaps
	size_t modelsSpawned = 0;
	for (const MapModelEntity& entity : g_map->modelEntities)
	{
		StudioSpawnParams params;
		memcpy(params.origin, entity.origin, sizeof(params.origin));
		memcpy(params.angles, entity.angles, sizeof(params.angles));
		params.scale = entity.scale;
		params.sequence = entity.sequence;
		params.frame = entity.frame;
		params.frameIsCycle = true;
		params.framerate = entity.framerate;
		params.skin = entity.skin;
		params.body = entity.body;
		params.renderMode = entity.renderMode;
		params.renderAmount = entity.renderAmount;
		if (Studio_Spawn(entity.model.c_str(), params, StudioOwner::Map) != INVALID_HANDLE)
		{
			++modelsSpawned;
		}
		else
		{
			Log_Printf(LogLevel::Warning, "%s: %s at %.0f %.0f %.0f is not drawn", path.c_str(), entity.classname.c_str(),
				entity.origin[0], entity.origin[1], entity.origin[2]);
		}
	}

	float origin[3] = { g_map->spawnOrigin[0], g_map->spawnOrigin[1], g_map->spawnOrigin[2] + kViewHeight };
	const float angles[3] = { g_map->spawnAngles[0], g_map->spawnAngles[1], 0.0f };
	if (!g_map->hasSpawn)
	{
		Log_Printf(LogLevel::Warning, "%s has no info_player_start, the camera starts at the origin", path.c_str());
		origin[2] = kViewHeight;
	}
	Camera_Set(origin, angles);

	const BspFile& loaded = g_map->bsp;
	Log_Printf(LogLevel::Info, "Map %s: %zu faces, %zu leaves, %zu brush entities, %zu studio models, %zu textures",
		g_map->name.c_str(), loaded.faces.size(), loaded.leafs.size(), g_map->brushEntities.size(), modelsSpawned, loaded.textures.size());

	// The console closes when a map starts, as in GoldSrc, so the view is not covered
	AppContext& app = GetAppContext();
	if (app.console)
	{
		app.console->SetOpen(false);
	}
	return true;
}

void Map_Unload()
{
	if (!g_map)
	{
		return;
	}
	Studio_FreeOwner(StudioOwner::Map);
	MapRender_Unload();
	UnmountMapWads();
	Log_Printf(LogLevel::Info, "Unloaded map %s", g_map->name.c_str());
	g_map.reset();
}

const MapData* Map_GetCurrent()
{
	return g_map.get();
}

void Map_GetLightStyleValues(double time, float outValues[256])
{
	// GoldSrc scales lightmaps by (letter - 'a') * 22 / 256, so 'm' is slightly above 1. Styles
	// that nothing set use 256 / 256, and the unused-slot marker adds nothing.
	const long long frame = static_cast<long long>(time * 10.0);
	for (int i = 0; i < 256; ++i)
	{
		float value = 1.0f;
		if (i < MAP_MAX_LIGHTSTYLES && !g_lightStyles[i].empty())
		{
			const std::string& pattern = g_lightStyles[i];
			const char letter = pattern[static_cast<size_t>(frame % static_cast<long long>(pattern.size()))];
			const int level = (letter >= 'a' && letter <= 'z') ? letter - 'a' : 12;
			value = static_cast<float>(level * 22) / 256.0f;
		}
		outValues[i] = value;
	}
	outValues[MAP_LIGHTSTYLE_UNUSED] = 0.0f;
}

void Map_RegisterCommands(Console& console)
{
	ResetLightStyles();

	console.RegisterCommand("map", [](const std::vector<std::string>& args)
		{
			if (args.size() < 2)
			{
				if (g_map)
					Log_Printf(LogLevel::Info, "Current map: %s", g_map->name.c_str());
				Log_Write(LogLevel::Info, "Usage: map <name> (loads maps/<name>.bsp)");
				return;
			}
			Map_Load(args[1].c_str());
		}, "Load a map: map <name> (maps/<name>.bsp)");

	console.RegisterCommand("disconnect", [](const std::vector<std::string>&)
		{
			if (!g_map)
			{
				Log_Write(LogLevel::Info, "No map loaded");
				return;
			}
			Map_Unload();
		}, "Unload the current map");

	console.RegisterCommand("maps", [](const std::vector<std::string>& args)
		{
			const std::string filter = args.size() > 1 ? ToLower(args[1]) : std::string();
			size_t count = 0;
			for (const std::string& file : FS_ListFiles("maps", ".bsp"))
			{
				const std::string base = MapBaseName(file);
				if (!filter.empty() && ToLower(base).find(filter) == std::string::npos)
				{
					continue;
				}
				Log_Printf(LogLevel::Info, "  %s", base.c_str());
				++count;
			}
			Log_Printf(LogLevel::Info, "%zu maps", count);
		}, "List the maps in the maps folders: maps [filter]");

	console.RegisterCommand("lightstyle", [](const std::vector<std::string>& args)
		{
			const int style = args.size() > 1 ? std::atoi(args[1].c_str()) : -1;
			if (style < 0 || style >= MAP_MAX_LIGHTSTYLES)
			{
				Log_Write(LogLevel::Info, "Usage: lightstyle <0-63> [pattern of letters a-z, a = dark, m = normal, z = bright]");
				return;
			}
			if (args.size() < 3)
			{
				Log_Printf(LogLevel::Info, "Light style %d is \"%s\"", style, g_lightStyles[style].c_str());
				return;
			}
			std::string pattern = ToLower(args[2]);
			for (char c : pattern)
			{
				if (c < 'a' || c > 'z')
				{
					Log_Write(LogLevel::Warning, "lightstyle: the pattern may only contain the letters a to z");
					return;
				}
			}
			g_lightStyles[style] = pattern;
		}, "Show or set a light style's pattern: lightstyle <0-63> [pattern]");
}
