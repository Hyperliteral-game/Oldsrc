#pragma once

// GoldSrc studio model (MDL version 10) parser and animation sampler.
// Pure parsing code: no renderer or engine dependencies, so it can be tested on its own
// and wired into the engine later. Everything is read from memory buffers with bounds checks.

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

using StudioVec3 = std::array<float, 3>;

// Row-major 3x4 transform: m[row][0..2] rotation, m[row][3] translation (GoldSrc layout).
struct StudioMatrix3x4
{
	float m[3][4] = {};
};

// Texture flags stored in mstudiotexture_t::flags
enum StudioTextureFlags : int32_t
{
	StudioTex_FlatShade = 0x0001,
	StudioTex_Chrome = 0x0002,
	StudioTex_FullBright = 0x0004,
	StudioTex_NoMips = 0x0008,
	StudioTex_Alpha = 0x0010,
	StudioTex_Additive = 0x0020,
	StudioTex_Masked = 0x0040
};

// Motion / bone controller type bits (studio.h STUDIO_X ... STUDIO_RLOOP)
enum StudioMotionFlags : int32_t
{
	StudioMotion_X = 0x0001,
	StudioMotion_Y = 0x0002,
	StudioMotion_Z = 0x0004,
	StudioMotion_XR = 0x0008,
	StudioMotion_YR = 0x0010,
	StudioMotion_ZR = 0x0020,
	StudioMotion_Types = 0x7FFF,
	StudioMotion_RLoop = 0x8000
};

// Sequence flags
enum StudioSequenceFlags : int32_t
{
	StudioSeq_Looping = 0x0001
};

struct StudioBoneGS
{
	std::string name;
	int32_t parent = -1;            // Always lower than this bone's index, or -1
	int32_t flags = 0;
	int32_t boneController[6] = {}; // Index into boneControllers per channel, -1 = none
	float value[6] = {};            // Default X Y Z position and X Y Z rotation (radians)
	float scale[6] = {};            // Multiplier applied to the compressed animation values
};

struct StudioBoneControllerGS
{
	int32_t bone = 0;
	int32_t type = 0; // StudioMotionFlags
	float start = 0.0f;
	float end = 0.0f;
	int32_t rest = 0;
	int32_t index = 0; // 0..3 = controller slot, 4 = mouth
};

struct StudioHitboxGS
{
	int32_t bone = 0;
	int32_t group = 0;
	StudioVec3 bbMin = {};
	StudioVec3 bbMax = {};
};

struct StudioAttachmentGS
{
	std::string name;
	int32_t type = 0;
	int32_t bone = 0;
	StudioVec3 origin = {};
	StudioVec3 vectors[3] = {};
};

struct StudioEventGS
{
	int32_t frame = 0;
	int32_t event = 0;
	int32_t type = 0;
	std::string options;
};

// Decoded animation of one bone in one blend. An empty channel means the channel is
// not animated and the bone's default value is used for every frame.
struct StudioBoneAnimGS
{
	std::vector<int16_t> channels[6]; // numFrames raw values for X Y Z XR YR ZR
};

struct StudioSequenceGS
{
	std::string label;
	float fps = 0.0f;
	int32_t flags = 0;
	int32_t activity = 0;
	int32_t actWeight = 0;
	int32_t numFrames = 0;
	int32_t motionType = 0;
	int32_t motionBone = 0;
	StudioVec3 linearMovement = {};
	StudioVec3 bbMin = {};
	StudioVec3 bbMax = {};
	int32_t numBlends = 0;
	int32_t animIndex = 0; // Offset of the animation data inside its sequence group buffer
	int32_t blendType[2] = {};
	float blendStart[2] = {};
	float blendEnd[2] = {};
	int32_t blendParent = 0;
	int32_t seqGroup = 0;
	int32_t entryNode = 0;
	int32_t exitNode = 0;
	int32_t nodeFlags = 0;
	int32_t nextSeq = 0;
	std::vector<StudioEventGS> events;

	// False when the sequence lives in a sequence group file that was not supplied.
	bool animLoaded = false;
	std::vector<std::vector<StudioBoneAnimGS>> blends; // [blend][bone]
};

struct StudioSeqGroupGS
{
	std::string label;
	std::string name; // File name of the group, e.g. "models/foo01.mdl"
};

struct StudioTextureGS
{
	std::string name;
	int32_t flags = 0; // StudioTextureFlags
	int32_t width = 0;
	int32_t height = 0;
	std::vector<uint8_t> indices;       // width * height palette indices
	std::array<uint8_t, 256 * 3> palette = {}; // 256 RGB triplets
};

// One vertex of a triangle command: indices into the model's vertex and normal arrays
// plus texture coordinates in texels.
struct StudioTriVertexGS
{
	int16_t vertIndex = 0;
	int16_t normIndex = 0;
	int16_t s = 0;
	int16_t t = 0;
};

struct StudioTriCommandGS
{
	bool fan = false; // false = triangle strip, true = triangle fan
	std::vector<StudioTriVertexGS> verts;
};

struct StudioMeshGS
{
	int32_t numTris = 0;
	int32_t skinRef = 0;
	int32_t numNorms = 0;
	std::vector<StudioTriCommandGS> commands;
};

struct StudioSubModelGS
{
	std::string name;
	int32_t type = 0;
	float boundingRadius = 0.0f;
	std::vector<StudioVec3> vertices;   // Bone-local positions
	std::vector<uint8_t> vertexBones;   // Bone index per vertex
	std::vector<StudioVec3> normals;    // Bone-local normals
	std::vector<uint8_t> normalBones;   // Bone index per normal
	std::vector<StudioMeshGS> meshes;
};

struct StudioBodyPartGS
{
	std::string name;
	int32_t base = 0;
	std::vector<StudioSubModelGS> models;
};

struct StudioModelGS
{
	std::string name;
	int32_t version = 0;
	StudioVec3 eyePosition = {};
	StudioVec3 min = {};
	StudioVec3 max = {};
	StudioVec3 bbMin = {};
	StudioVec3 bbMax = {};
	int32_t flags = 0;

	std::vector<StudioBoneGS> bones;
	std::vector<StudioBoneControllerGS> boneControllers;
	std::vector<StudioHitboxGS> hitboxes;
	std::vector<StudioSequenceGS> sequences;
	std::vector<StudioSeqGroupGS> seqGroups;
	std::vector<StudioAttachmentGS> attachments;
	std::vector<StudioBodyPartGS> bodyParts;

	// Textures and skins come from the main file, or from the <name>T.mdl file when the
	// main file has none. texturesLoaded is false when they live in a file that was not supplied.
	bool texturesLoaded = false;
	std::vector<StudioTextureGS> textures;
	int32_t numSkinRef = 0;
	std::vector<std::vector<int16_t>> skinFamilies; // [family][skinRef] -> texture index
};

struct StudioBufferGS
{
	const uint8_t* data = nullptr;
	size_t size = 0;
};

// Parses a studio model.
// mainFile:      <name>.mdl
// textureFile:   optional <name>T.mdl, used when the main file has no textures (may be empty)
// seqGroupFiles: optional, indexed by sequence group number (<name>01.mdl is index 1);
//                index 0 is ignored because group 0 is the main file. Missing or empty
//                entries leave the matching sequences with animLoaded = false.
// Returns false on any malformed or truncated data; error (optional) receives the reason.
bool ParseStudioModelGS(
	StudioBufferGS mainFile,
	StudioBufferGS textureFile,
	std::span<const StudioBufferGS> seqGroupFiles,
	StudioModelGS& outModel,
	std::string* error = nullptr);

// Computes model-space bone transforms for a sequence at a (fractional) frame.
// frame is clamped to [0, numFrames - 1]; wrapping looping sequences is up to the caller.
// controllers (optional) holds normalized 0..1 values indexed by bone controller slot
// (StudioBoneControllerGS::index); when empty, controllers have no influence.
// Returns false if the sequence or blend is invalid or its animation is not loaded.
bool StudioSetupBonesGS(
	const StudioModelGS& model,
	int sequence,
	float frame,
	std::vector<StudioMatrix3x4>& outBones,
	int blend = 0,
	std::span<const float> controllers = {});

// Transforms one sub-model's vertices by the bone transforms (rigid skinning, one bone per vertex).
bool StudioSkinVerticesGS(
	const StudioModelGS& model,
	const std::vector<StudioMatrix3x4>& bones,
	int bodyPart,
	int subModel,
	std::vector<StudioVec3>& outPositions);

// Convenience: StudioSetupBonesGS followed by StudioSkinVerticesGS.
bool StudioSkinnedPositionsGS(
	const StudioModelGS& model,
	int sequence,
	float frame,
	int bodyPart,
	int subModel,
	std::vector<StudioVec3>& outPositions);

// Expands a mesh's strip/fan commands into a plain triangle list (3 vertices per triangle),
// keeping a consistent winding for strips.
void StudioMeshToTrianglesGS(const StudioMeshGS& mesh, std::vector<StudioTriVertexGS>& outTriangles);

// The events of a sequence passed while its playback went from previousFrame to currentFrame:
// those at a frame after previousFrame and up to currentFrame. previousFrame below 0 means the
// sequence has just started, so an event at frame 0 counts. For a looping sequence that wrapped
// (currentFrame below previousFrame) it is the rest of the sequence after previousFrame and then
// the start up to currentFrame, so an event at frame 0 fires on every lap. Events come out in the
// order they are passed.
void StudioEventsBetweenGS(const StudioSequenceGS& sequence, float previousFrame, float currentFrame,
	std::vector<const StudioEventGS*>& outEvents);
