#pragma once

#include <api.h>

#include <d3d11.h>

#include <string>
#include <vector>

struct AppContext;
class Console;

// GoldSrc studio models (.mdl, version 10) in the 3D view. Models are parsed once into a cache
// (with their <name>T.mdl textures and <name>01.mdl.. sequence groups, all through the file
// system) and drawn as instances: a model placed at an origin and angles, with its own
// sequence, frame, skin and body. Instances come from three owners, each of which clears only
// its own: the map's entities, the mdl_spawn console command and game.dll (EngineAPI).
//
// Skinning runs on the GPU: every instance uploads its bone matrices (at most 128, GoldSrc's
// limit) to a constant buffer and the vertex shader moves each vertex and normal with its own
// bone. Lighting is GoldSrc's per-vertex studio lighting, see StudioModel.cpp.

enum class StudioOwner
{
	Map,
	Console,
	Game,
};

struct StudioSpawnParams
{
	float origin[3] = {};
	float angles[3] = {}; // pitch yaw roll; a positive pitch raises the model's nose, as in GoldSrc
	float scale = 1.0f;
	int sequence = 0;
	float frame = 0.0f; // frame the sequence starts at
	// frame is GoldSrc's entity "frame" key instead: a position in the sequence from 0 (first
	// frame) to 256 (last), so a cycler can start part way through whatever its length
	bool frameIsCycle = false;
	float framerate = 1.0f; // multiplies the sequence's own frames per second
	// Map instances: a new value restarts the sequence from its first frame, like a new sequence
	u32 sequenceStarts = 0;
	int skin = 0;
	int body = 0;
	// GoldSrc's rendermode (RenderMode in api.h): anything but normal draws the whole model
	// blended, after everything opaque and without writing depth. Glow and additive add it to
	// the screen, the others mix it in; renderAmount (0..255) is its opacity, 0 hides it.
	int renderMode = 0;
	float renderAmount = 255.0f;
};

// What MapRender hands over for drawing; all in world space
struct StudioView
{
	float viewProjection[16]; // row-vector matrix, as the world shaders use it
	float eye[3];
	float right[3]; // the camera's right vector, for chrome
	ID3D11Buffer* gammaConstants; // MapRender's GammaConstants, bound at b2
	bool lightmapOnly; // r_lightmap 1: white instead of the textures
};

enum class StudioPass
{
	Opaque, // normal and masked meshes, writing depth
	Additive, // additive meshes and blended instances, after everything opaque, without writing depth
};

bool Studio_Init(AppContext& app);
void Studio_Shutdown();

// mdl_spawn, mdl_list and mdl_clear
void Studio_RegisterCommands(Console& console);

// Spawns an instance of a model file (loading it into the cache if needed). 0 if the model
// cannot be loaded (the reason is logged).
u32 Studio_Spawn(const char* path, const StudioSpawnParams& params, StudioOwner owner);

// Frees every instance of an owner (for StudioOwner::Game also its model handles), then drops
// cached models nothing uses any more. Returns the number of instances and handles freed.
u32 Studio_FreeOwner(StudioOwner owner);

// The map's entities move and change their instances every frame (EntityWorld.cpp): origin,
// angles, scale, skin, body, render mode and visibility follow params. A new sequence starts
// from its first frame; a new framerate carries on from the frame shown. Only StudioOwner::Map
// instances are changed or freed by these.
void Studio_UpdateMapInstance(u32 handle, const StudioSpawnParams& params, bool visible);
void Studio_FreeMapInstance(u32 handle);

// One sequence of a model, as the entity classes pick and time animations with it
struct StudioSequenceSummary
{
	std::string name;
	int activity = 0;
	int activityWeight = 0;
	int frameCount = 0;
	float fps = 0.0f;
	bool looping = false;
};

// The sequences of a model file, loading it into the cache if needed (it stays there for the
// instance that normally follows). False if it cannot be loaded; the loader logs why.
bool Studio_GetSequences(const char* path, std::vector<StudioSequenceSummary>& outSequences);

// True when at least one instance is visible, so a frame without a map still needs a 3D pass
bool Studio_HasVisibleInstances();

// Draws every visible instance's meshes of one pass at time (seconds, the clock that drives
// the animation). Expects the back buffer and depth buffer bound; sets its own pipeline state.
void Studio_Draw(const StudioView& view, StudioPass pass, double time);

// EngineAPI implementations (see api.h). Only instances spawned by the game can be changed
// through these: map and console instances are not the game's to touch.
ModelHandle Studio_LoadModelForGame(const char* path);
bool Studio_GetModelInfoForGame(ModelHandle model, ModelInfo* outInfo);
bool Studio_GetSequenceInfoForGame(ModelHandle model, u32 sequence, ModelSequenceInfo* outInfo);
void Studio_FreeModelForGame(ModelHandle model);
ModelInstanceHandle Studio_SpawnInstanceForGame(ModelHandle model, const f32* origin, const f32* angles);
void Studio_SetInstanceTransformForGame(ModelInstanceHandle instance, const f32* origin, const f32* angles, f32 scale);
void Studio_SetInstanceSequenceForGame(ModelInstanceHandle instance, i32 sequence, f32 frame, f32 framerate);
void Studio_SetInstanceAppearanceForGame(ModelInstanceHandle instance, i32 skin, i32 body);
void Studio_SetInstanceVisibleForGame(ModelInstanceHandle instance, bool visible);
f32 Studio_GetInstanceFrameForGame(ModelInstanceHandle instance);
void Studio_FreeInstanceForGame(ModelInstanceHandle instance);
