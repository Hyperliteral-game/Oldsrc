#pragma once

#include "BspGS.h"

#include <api.h>

#include <string>
#include <vector>

class Console;

// An entity drawn with one of the map's brush models ("model" "*N"). The render modes
// (rendermode key) are RenderMode in api.h.
struct MapBrushEntity
{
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

// An entity drawn with a sprite ("model" "sprites/x.spr"): a camera-facing quad, or one turned
// by its angles for oriented sprites
struct MapSpriteEntity
{
	std::string model;
	float origin[3] = {};
	float angles[3] = {};
	int frame = 0; // image index, frame groups counted image by image
	float scale = 1.0f;
	int renderMode = kRenderNormal;
	float renderAmount = 255.0f; // 0..255
	float renderColor[3] = {}; // 0..255, all 0 = white
};

// The map that is loaded: the parsed BSP plus what the renderer and camera need from its
// entities. The entity lists are rebuilt from the entity system (EntityWorld.cpp) every frame,
// so they always show where the entities are now; studio models are drawn as instances of
// StudioModel.cpp instead.
struct MapData
{
	std::string name; // without "maps/" and ".bsp"
	BspFile bsp;
	std::vector<MapBrushEntity> brushEntities;
	std::vector<MapSpriteEntity> sprites;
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

// Loads maps/<name>.bsp through the file system, spawns its entities, mounts the WADs its
// worldspawn names, builds the renderer's data and puts the camera at info_player_start. A map
// that is missing or does not parse leaves the current one running; one whose renderer data
// cannot be built fails after the current one was unloaded, leaving no map.
bool Map_Load(const char* name);
void Map_Unload();

// nullptr when no map is loaded
const MapData* Map_GetCurrent();
// Goes up whenever a map is loaded or unloaded, so something kept from one map (a queued level
// change, the frame clock) can tell that the map it belonged to is gone, even if it had the same name
unsigned Map_GetChangeCount();

// The map name in "maps/foo.bsp", "foo.bsp" or "foo": "foo"
std::string Map_BaseName(const char* name);

// Brightness of every light style (index 0..255) at a time in seconds, as the factor the
// lightmap of that style is scaled by: about 1 for normal ('m'), 0 for dark ('a'). The style
// patterns animate at 10 letters per second; the unused-slot marker (255) is 0.
void Map_GetLightStyleValues(double time, float outValues[256]);

// Sets light style 0..63 to a pattern of letters a-z (light entities switching on and off)
void Map_SetLightStyle(int style, const char* pattern);
