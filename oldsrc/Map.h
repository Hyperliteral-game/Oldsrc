#pragma once

#include "BspGS.h"

#include <string>
#include <vector>

class Console;

// GoldSrc entity render modes (the "rendermode" key)
enum MapRenderMode
{
	kRenderNormal = 0,
	kRenderTransColor,
	kRenderTransTexture,
	kRenderGlow,
	kRenderTransAlpha,
	kRenderTransAdd,
};

// An entity drawn with one of the map's brush models ("model" "*N")
struct MapBrushEntity
{
	std::string classname; // lower case
	size_t model = 0;
	float origin[3] = {};
	float angles[3] = {};
	int renderMode = kRenderNormal;
	float renderAmount = 0.0f; // "renderamt", 0..255
	float renderColor[3] = {}; // "rendercolor", 0..255: the flat colour of kRenderTransColor
	// "frame" not 0: animated textures show their other frame set (+a..+j instead of +0..+9,
	// or the other way round), as GoldSrc does for buttons that are switched on
	bool alternateFrames = false;
};

// An entity drawn with a studio model ("model" "models/x.mdl"), whatever its class: GoldSrc's
// game code spawns cyclers, env_models and monsters with them
struct MapModelEntity
{
	std::string classname;
	std::string model;
	float origin[3] = {};
	float angles[3] = {};
	int sequence = 0;
	float frame = 0.0f;
	float framerate = 1.0f;
	int skin = 0;
	int body = 0;
	float scale = 1.0f;
	int renderMode = kRenderNormal;
	float renderAmount = 0.0f; // "renderamt", 0..255
};

// The map that is loaded: the parsed BSP plus what the renderer and camera need from its entities
struct MapData
{
	std::string name; // without "maps/" and ".bsp"
	BspFile bsp;
	std::vector<MapBrushEntity> brushEntities;
	std::vector<MapModelEntity> modelEntities;
	// worldspawn "skyname": the sky is gfx/env/<skyName><side>.tga
	std::string skyName;
	bool hasSpawn = false;
	float spawnOrigin[3] = {};
	float spawnAngles[3] = {};
};

// GoldSrc has 64 light styles; style 255 in a face marks an unused slot
constexpr int MAP_MAX_LIGHTSTYLES = 64;
constexpr int MAP_LIGHTSTYLE_UNUSED = 255;

// map, disconnect, maps and lightstyle
void Map_RegisterCommands(Console& console);

// Loads maps/<name>.bsp through the file system, mounts the WADs its worldspawn names, builds
// the renderer's data and puts the camera at info_player_start. A map that is missing or does
// not parse leaves the current one running.
bool Map_Load(const char* name);
void Map_Unload();

// nullptr when no map is loaded
const MapData* Map_GetCurrent();

// Brightness of every light style (index 0..255) at a time in seconds, as the factor the
// lightmap of that style is scaled by: about 1 for normal ('m'), 0 for dark ('a'). The style
// patterns animate at 10 letters per second; the unused-slot marker (255) is 0.
void Map_GetLightStyleValues(double time, float outValues[256]);
