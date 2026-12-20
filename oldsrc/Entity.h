#pragma once

#include <api.h>

#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

class FgdDatabase;

// The entity system: every entity of the loaded map (worldspawn is entity 0, the player entity
// 1, then the entities lump in file order) plus what the engine, the game or the console spawn
// later. Entities are plain data with all their map keys; classes give them behaviour through a
// spawn function that sets think, touch and use callbacks, as GoldSrc's game DLL does.
// Engine classes register with LINK_ENTITY_TO_CLASS (EntityClasses.cpp), game.dll's through
// EngineAPI. This file has no renderer or file system dependencies: what it needs from the
// rest of the engine comes through EntityHost, so the entity test can run it on its own.

using EntityKeyValues = std::vector<std::pair<std::string, std::string>>;

enum class EntityModelKind
{
	None,
	Brush,  // "*N": brush model N of the map
	Studio, // ".mdl"
	Sprite, // ".spr"
};

// State an engine class keeps beyond the common fields (a door's positions, a multi_manager's
// targets); freed with the entity
struct EntityClassData
{
	virtual ~EntityClassData() = default;
};

// A handle is the serial above the slot index. 13 bits of index are the 8192 slots
// (ENTITY_MAX); the other 19 make a slot go through half a million entities before a stale
// handle could match again.
constexpr u32 ENTITY_INDEX_BITS = 13;
constexpr u32 ENTITY_INDEX_MASK = (1u << ENTITY_INDEX_BITS) - 1;
constexpr u32 ENTITY_SERIAL_MASK = 0xFFFFFFFFu >> ENTITY_INDEX_BITS;

struct Entity
{
	// Slot. index and serial make the handle; serial changes every time the slot is freed.
	u32 index = 0;
	u32 serial = 1;
	bool used = false;
	// Entity time the slot was freed at; Entity_Alloc leaves it alone for a while after
	double freeTime = 0.0;

	std::string classname;
	std::string targetname;
	std::string target;
	std::string killtarget;
	std::string netname;
	std::string message;

	float origin[3] = {};
	float angles[3] = {}; // pitch yaw roll in degrees
	float velocity[3] = {};
	float avelocity[3] = {};

	std::string model; // as given: "models/x.mdl", "sprites/x.spr", "*3" or empty
	EntityModelKind modelKind = EntityModelKind::None;
	int modelIndex = 0; // slot in the model precache list (1 = the world, 2.. = *1.., then the rest)
	int brushModel = -1; // N of "*N", -1 for other models

	int sequence = 0;
	float frame = 0.0f; // studio: where the sequence starts (0..256 of its length); sprite: current frame
	float framerate = 1.0f;
	// Changes every time a class starts its sequence again from the first frame, so the renderer
	// restarts it even when the sequence number stays the same (an idle chosen twice in a row)
	u32 sequenceStarts = 0;
	int skin = 0;
	int body = 0;
	float scale = 1.0f;
	int rendermode = kRenderNormal;
	float renderamt = 0.0f; // 0..255
	float rendercolor[3] = {}; // 0..255
	int renderfx = 0;

	int spawnflags = 0;
	int solid = SOLID_NOT;
	int movetype = MOVETYPE_NONE;
	u32 effects = 0;
	u32 flags = 0;
	float mins[3] = {};
	float maxs[3] = {};
	float absmin[3] = {}; // world bounds, updated whenever the origin, model or size changes
	float absmax[3] = {};
	float health = 0.0f;
	// Whether Damage_Apply hurts it (the "takedamage" key). Set by the player, and by the game
	// through SetEntityDamageHandlers_a.
	int takeDamage = 0;
	// 0 alive, 1 dead: health reached 0 (the "deadflag" key). A dead entity takes no more damage.
	int deadFlag = 0;
	// Damage_Apply ignores it (the "godmode" key): the debug god mode of the player, and anything a
	// map wants to keep alive
	int godMode = 0;
	float speed = 0.0f;
	float delay = 0.0f; // SUB_UseTargets waits this long before firing (through a DelayedUse entity)

	double nextthink = 0.0; // entity time, or ltime for MOVETYPE_PUSH; 0 = no think
	double ltime = 0.0; // a pusher's own clock, which only runs while it moves or waits to think

	// Every key of the map entity (or of the spawn call), in order, duplicates included
	EntityKeyValues keyValues;

	// Behaviour set by engine classes
	void (*think)(Entity& self) = nullptr;
	void (*touch)(Entity& self, Entity& other) = nullptr;
	void (*use)(Entity& self, Entity* activator, Entity* caller, int useType, float value) = nullptr;
	// A brush mover ran into other and could not push it out of the way (GoldSrc's Blocked)
	void (*blocked)(Entity& self, Entity& other) = nullptr;
	// Behaviour set by game.dll; called instead of the engine's when set
	EntityThinkFunc_a gameThink = nullptr;
	EntityTouchFunc_a gameTouch = nullptr;
	EntityUseFunc_a gameUse = nullptr;
	EntityDamagedFunc_a gameDamaged = nullptr;
	EntityKilledFunc_a gameKilled = nullptr;
	bool gameClass = false; // spawned by a class game.dll registered
	// The game-class entity whose spawn function made this one, INVALID_HANDLE for the others.
	// After a game.dll reload that entity's spawn makes it again, so the old one goes.
	EntityHandle spawnOwner = INVALID_HANDLE;
	std::unique_ptr<EntityClassData> classData;

	// The keys the FGD filled in at spawn (missing keys with a default, the model, the size):
	// keyValues[fgdFirstDefault .. fgdFirstDefault + fgdDefaults)
	int fgdDefaults = 0;
	int fgdFirstDefault = 0;
	// The keys the class defaults filled in (EntityDefaults.h): the model and the box,
	// keyValues[classFirstDefault .. classFirstDefault + classDefaults)
	int classDefaults = 0;
	int classFirstDefault = 0;

	// Renderer state, owned by EntityWorld.cpp: the studio instance or sprite drawn for the
	// model, and the model it was made for
	u32 renderHandle = 0;
	std::string renderModel;
	bool renderFailed = false;

	EntityHandle Handle() const { return (serial << ENTITY_INDEX_BITS) | index; }
	bool IsRemoved() const { return !used || (flags & FL_KILLME) != 0; }
};

// One sequence of a studio model, as classes need it to pick and time animations
struct EntitySequenceInfo
{
	std::string name;
	int activity = 0; // ACT_* number studiomdl stored
	int activityWeight = 0; // odds among the sequences of the same activity
	int frameCount = 0;
	float fps = 0.0f;
	bool looping = false;
};

// Where a box moving from start to end stops (EntityHost::traceBox)
struct EntityTrace
{
	bool allSolid = false; // the whole move was inside solid
	bool startSolid = false;
	float fraction = 1.0f; // 1 = nothing hit
	float endPos[3] = {};
};

// What the entity system needs from the engine. Unset functions mean "not available".
struct EntityHost
{
	// Bounds of brush model N of the map (0 = the world); false if there is no such model
	bool (*brushModelBounds)(int model, float mins[3], float maxs[3]) = nullptr;
	// Whether a world-space box is inside brush model N placed at origin and angles, tested
	// through the clip hull for the box's size as GoldSrc's SV_TouchLinks does for trigger
	// brushes. Unset: trigger brushes count as their bounding box.
	bool (*brushModelHasBox)(int model, const float origin[3], const float angles[3], const float boxMins[3], const float boxMaxs[3]) = nullptr;
	// Frames of a sprite (loading it if needed), 0 if it cannot be loaded
	int (*spriteFrameCount)(const char* path) = nullptr;
	// The sequences of a studio model (loading it if needed); false if it cannot be loaded, which
	// the host reports once per model rather than once per entity
	bool (*studioSequences)(const char* path, std::vector<EntitySequenceInfo>& outSequences) = nullptr;
	// Moves a box (mins and maxs relative to the position) from start to end through the world
	// and the solid brush entities, as GoldSrc's SV_Move does for monsters. Unset: nothing to hit.
	void (*traceBox)(const float start[3], const float end[3], const float mins[3], const float maxs[3], EntityTrace& out) = nullptr;
	void (*setLightStyle)(int style, const char* pattern) = nullptr;
	// light_environment: the sky light's colour (0..255) and the direction it comes from
	void (*setSkyLight)(const float color[3], const float direction[3]) = nullptr;
	void (*playSound)(const char* sample, const float origin[3], float volume, float attenuation) = nullptr;
	// A brush mover (MOVETYPE_PUSH, SOLID_BSP) has just moved by move and turned by amove
	// (pitch yaw roll, about its origin) this tick: push what it ran into or carries along the
	// same way. False if something could not be moved out
	// of its way, with that entity in outBlocker: the mover then goes back and stays where it was
	// this tick (its clock does not advance either) and its blocked callback runs, so a door
	// either turns back (GoldSrc's CBaseDoor::Blocked) or waits until the way is clear. Unset:
	// movers pass through everything.
	bool (*pushEntities)(Entity& pusher, const float move[3], const float amove[3], EntityHandle* outBlocker) = nullptr;
	// An entity is about to be freed or changed its model: release what was made for it
	void (*releaseRender)(Entity& entity) = nullptr;
	// trigger_changelevel fired: go to map, keeping the player's place relative to the
	// info_landmark named landmark, then fire changeTarget there after changeDelay seconds.
	// Only queued: the entities of this map are freed by the change, so it must not happen
	// inside the touch or use that asked for it. Unset: level changes are ignored.
	void (*changeLevel)(const char* map, const char* landmark, const char* changeTarget, float changeDelay) = nullptr;
	// Messages (0 info, 1 warning, 2 error); dropped when unset
	void (*print)(int level, const char* text) = nullptr;
};

void Entity_SetHost(const EntityHost& host);
const EntityHost& Entity_GetHost();
// Through EntityHost::print
void Entity_Printf(int level, const char* format, ...);
// Classes whose definitions give default keys, models and sizes; nullptr for none
void Entity_SetFgd(const FgdDatabase* fgd);
// developer 1 logs what is useful when debugging a map: unknown classes, killtargets, FGD defaults
void Entity_SetDeveloper(int level);

// ---- Lifetime ----

constexpr u32 ENTITY_MAX = 1u << ENTITY_INDEX_BITS;
constexpr u32 ENTITY_WORLD = 0;
constexpr u32 ENTITY_PLAYER = 1;

// Frees every entity and resets entity time and the model precache list (map unload)
void Entity_Clear();
// Starts a map: entity time from 1 (0 means "never" for nextthink), the precache list with the
// world and its brush models
void Entity_BeginMap(const char* worldModelPath, int brushModelCount);
// Spawns the entities lump: the first must be worldspawn (entity 0), then the player (entity 1)
// is made, then the rest in order. Classes without a spawn function are kept as plain entities
// and named once per class (with developer 1). Returns the number spawned.
size_t Entity_SpawnMapEntities(const std::vector<EntityKeyValues>& entities);
// A new entity from keys (classname among them): FGD defaults, the common fields, then its class's
// spawn function. nullptr if the list is full; the result may already be marked for removal.
Entity* Entity_SpawnFromKeys(const EntityKeyValues& keys);
// A free slot with only the classname set, nothing spawned (for helpers such as DelayedUse)
Entity* Entity_Alloc(const char* classname);
// Marks for removal at the end of the tick: it stops thinking and touching at once
void Entity_Remove(Entity& entity);
// Frees what was marked for removal (end of every tick)
void Entity_FreeRemoved();

// ---- Lookup ----

Entity* Entity_FromHandle(EntityHandle handle); // nullptr when free or stale
Entity* Entity_ByIndex(u32 index); // nullptr when free
u32 Entity_Count(); // highest used index + 1
// Next match after "after" (nullptr = from entity 0), skipping entities marked for removal
Entity* Entity_FindByClassname(Entity* after, const char* classname);
Entity* Entity_FindByTargetname(Entity* after, const char* targetname);
Entity* Entity_FindInSphere(Entity* after, const float origin[3], float radius);
void Entity_ForEach(const std::function<void(Entity&)>& visit);

// ---- Keys ----

// The stored text of a key (case-insensitive), nullptr when missing
const std::string* Entity_FindKey(const Entity& entity, const char* key);
// Common fields (origin, angles, model, rendermode, velocity, nextthink ...) give their current
// value, other keys their stored text. False when the entity has neither.
bool Entity_GetKeyValue(const Entity& entity, const char* key, std::string& outValue);
// Keys that set one of the common fields above rather than something only a class reads
bool Entity_IsCommonKey(const char* key);
// Stores the key (replacing the first one of that name, else appending) and updates the field it names
void Entity_SetKeyValue(Entity& entity, const char* key, const char* value);
float Entity_KeyFloat(const Entity& entity, const char* key, float fallback);
int Entity_KeyInt(const Entity& entity, const char* key, int fallback);

// ---- Fields ----

bool Entity_SetModel(Entity& entity, const char* model);
void Entity_SetSize(Entity& entity, const float mins[3], const float maxs[3]);
void Entity_SetOrigin(Entity& entity, const float origin[3]);
void Entity_UpdateAbsBounds(Entity& entity);
// Slot in the model precache list, added if new
int Entity_PrecacheModel(const char* path);
const std::vector<std::string>& Entity_PrecacheList();

// ---- Logic ----

// Entity time in seconds. Inside a think callback it is the time the think was due.
double Entity_Time();
// One fixed tick: movement and think of every entity, touches, then the time advances and
// what was removed is freed
void Entity_RunFrame(float dt);
void Entity_Use(Entity& target, Entity* activator, Entity* caller, int useType, float value);
void Entity_Touch(Entity& self, Entity& other);
// GoldSrc's SV_Impact, for two entities the movement code found colliding: each one that is
// not SOLID_NOT touches the other
void Entity_Impact(Entity& a, Entity& b);
// The touch hook of the movement code (GoldSrc's SV_TouchLinks): every SOLID_TRIGGER entity
// whose bounds overlap absmin..absmax is touched by toucher. A trigger brush also needs the box
// inside the brush itself (EntityHost::brushModelHasBox), so a sloped or diagonal trigger only
// fires where it really is.
void Entity_TouchTriggers(const float absmin[3], const float absmax[3], Entity& toucher);
// The same with the mover's own bounds
void Entity_TouchTriggers(Entity& mover);
// Whether the mover's box is in the trigger's volume, as Entity_TouchTriggers decides it, whether
// or not the trigger can be touched right now
bool Entity_IsInTrigger(const Entity& trigger, const Entity& mover);
// Whether two world-space boxes overlap, touching faces included
bool Entity_BoxesOverlap(const float minsA[3], const float maxsA[3], const float minsB[3], const float maxsB[3]);
// GoldSrc's SUB_UseTargets: waits self.delay (through a DelayedUse entity), then removes the
// killtarget entities and uses every entity whose targetname is self.target
void Entity_UseTargets(Entity& self, Entity* activator, int useType, float value);
// Uses every entity named targetname, in index order
void Entity_FireTargets(const char* targetname, Entity* activator, Entity* caller, int useType, float value);
// GoldSrc's ShouldToggle: whether a use of useType changes something that is currentlyOn
bool Entity_ShouldToggle(int useType, bool currentlyOn);
// GoldSrc's AngleVectors: unit forward, right and up for pitch yaw roll in degrees
void Entity_AngleVectors(const float angles[3], float forward[3], float right[3], float up[3]);

// ---- Collision ----

// A brush entity the movement code has to trace against: SOLID_BSP with a brush model of the
// map. Positions are world space; the brush model's own vertices are relative to origin.
struct EntitySolidBrush
{
	EntityHandle handle = INVALID_HANDLE;
	int brushModel = 0; // N of "*N"
	float origin[3] = {};
	float angles[3] = {};
	float absmin[3] = {};
	float absmax[3] = {};
};

// Visits every solid brush entity (worldspawn, model 0, left out: the world is traced on its own)
void Entity_ForEachSolid(const std::function<void(const EntitySolidBrush&)>& visit);
void Entity_GetSolidBrushes(std::vector<EntitySolidBrush>& outBrushes);

// ---- Classes ----

using EntitySpawnFn = void (*)(Entity& self);

struct EntityClassRegistrar
{
	EntityClassRegistrar(const char* classname, EntitySpawnFn spawn);
};

// GoldSrc's LINK_ENTITY_TO_CLASS: the map's classname spawns through spawnFunction
#define LINK_ENTITY_TO_CLASS(mapClassName, spawnFunction) \
	static EntityClassRegistrar g_entityClass_##mapClassName(#mapClassName, spawnFunction)

// game.dll's classes win over the engine's of the same name
bool Entity_RegisterGameClass(const char* classname, EntitySpawnFunc_a spawn);
bool Entity_HasClass(const char* classname); // engine, game or class defaults (EntityDefaults.h)
bool Entity_HasEngineClass(const char* classname); // LINK_ENTITY_TO_CLASS only
bool Entity_IsGameClass(const char* classname);
// Visits every registered class name with whether game.dll registered it
void Entity_ForEachClass(const std::function<void(const std::string& name, bool game)>& visit);

// Before game.dll is unloaded: forget its classes and every callback into it
void Entity_GameUnloading();
// After a (re)loaded game.dll initialised: entities of its classes are spawned again from their
// keys, and what their spawn functions made last time is removed (spawning them makes it again)
void Entity_GameLoaded();

// ---- Scripted sequences ----

// How scripts drive the monsters of game.dll (EngineAPI::SetScriptActorOps_a). The table is
// the game's own and is forgotten with the game; nullptr when it gave none.
void Entity_SetScriptActorOps(const ScriptActorOps* ops);
const ScriptActorOps* Entity_GetScriptActorOps();
