#pragma once

// GoldSrc BSP version 30 parser.
// Pure parsing code: no renderer or platform headers, so it can be unit tested on its own
// and wired into the engine later. Everything is parsed from a memory buffer with strict
// bounds checks; the result is plain structs that own their data.

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

constexpr int32_t BSP_VERSION = 30;
constexpr int BSP_NUM_LUMPS = 15;
constexpr int BSP_MAX_HULLS = 4;
constexpr int BSP_MAX_LIGHTSTYLES = 4;
constexpr int BSP_MIP_LEVELS = 4;

enum BspLump
{
	BSP_LUMP_ENTITIES = 0,
	BSP_LUMP_PLANES,
	BSP_LUMP_TEXTURES,
	BSP_LUMP_VERTICES,
	BSP_LUMP_VISIBILITY,
	BSP_LUMP_NODES,
	BSP_LUMP_TEXINFO,
	BSP_LUMP_FACES,
	BSP_LUMP_LIGHTING,
	BSP_LUMP_CLIPNODES,
	BSP_LUMP_LEAFS,
	BSP_LUMP_MARKSURFACES,
	BSP_LUMP_EDGES,
	BSP_LUMP_SURFEDGES,
	BSP_LUMP_MODELS,
};

// Leaf / clipnode contents values.
enum BspContents : int32_t
{
	BSP_CONTENTS_EMPTY = -1,
	BSP_CONTENTS_SOLID = -2,
	BSP_CONTENTS_WATER = -3,
	BSP_CONTENTS_SLIME = -4,
	BSP_CONTENTS_LAVA = -5,
	BSP_CONTENTS_SKY = -6,
};

struct BspVec3
{
	float x = 0.0f;
	float y = 0.0f;
	float z = 0.0f;
};

struct BspPlane
{
	BspVec3 normal;
	float dist = 0.0f;
	int32_t type = 0; // 0..2 axial X/Y/Z, 3..5 non-axial, nearest to X/Y/Z
};

struct BspMipTexture
{
	std::string name;
	uint32_t width = 0;
	uint32_t height = 0;
	// False when the BSP only stores the name and the pixels live in a WAD.
	bool embedded = false;
	// Only filled when embedded: 4 mip levels of 8-bit indices and the 256-entry RGB palette.
	std::array<std::vector<uint8_t>, BSP_MIP_LEVELS> mips;
	std::vector<uint8_t> palette;
};

struct BspNode
{
	int32_t planeNum = 0;
	// >= 0: node index; < 0: leaf index is -(child + 1).
	int16_t children[2] = {};
	int16_t mins[3] = {};
	int16_t maxs[3] = {};
	uint16_t firstFace = 0;
	uint16_t numFaces = 0;
};

struct BspTexInfo
{
	// s = dot(pos, vecs[0].xyz) + vecs[0][3], t likewise with vecs[1].
	float vecs[2][4] = {};
	int32_t mipTex = 0;
	int32_t flags = 0;
};

struct BspFace
{
	uint16_t planeNum = 0;
	int16_t side = 0;
	int32_t firstEdge = 0;
	int16_t numEdges = 0;
	int16_t texInfo = 0;
	uint8_t styles[BSP_MAX_LIGHTSTYLES] = {};
	int32_t lightOffset = -1; // byte offset into the lighting lump, -1 = no lightmap
};

struct BspClipNode
{
	int32_t planeNum = 0;
	// >= 0: clipnode index; < 0: contents value.
	int16_t children[2] = {};
};

struct BspLeaf
{
	int32_t contents = 0;
	int32_t visOffset = -1; // byte offset into the visibility lump, -1 = no PVS
	int16_t mins[3] = {};
	int16_t maxs[3] = {};
	uint16_t firstMarkSurface = 0;
	uint16_t numMarkSurfaces = 0;
	uint8_t ambientLevel[4] = {};
};

struct BspEdge
{
	uint16_t v[2] = {};
};

struct BspModel
{
	BspVec3 mins;
	BspVec3 maxs;
	BspVec3 origin;
	int32_t headNode[BSP_MAX_HULLS] = {}; // hull 0 indexes nodes, hulls 1..3 index clipnodes
	int32_t visLeafs = 0; // leaves covered by the PVS, leaf 0 excluded
	int32_t firstFace = 0;
	int32_t numFaces = 0;
};

struct BspEntity
{
	// Kept in file order; duplicate keys are preserved.
	std::vector<std::pair<std::string, std::string>> keyValues;

	// First value for the key, or nullptr.
	const std::string* Find(const std::string& key) const;
};

struct BspFile
{
	std::string entityText;
	std::vector<BspEntity> entities;
	std::vector<BspPlane> planes;
	std::vector<BspMipTexture> textures;
	// Raw miptex offsets; -1 entries mark missing textures and have an empty, non-embedded slot.
	std::vector<int32_t> textureOffsets;
	std::vector<BspVec3> vertices;
	std::vector<uint8_t> visibility;
	std::vector<BspNode> nodes;
	std::vector<BspTexInfo> texInfos;
	std::vector<BspFace> faces;
	std::vector<uint8_t> lighting; // RGB triplets
	std::vector<BspClipNode> clipNodes;
	std::vector<BspLeaf> leafs;
	std::vector<uint16_t> markSurfaces;
	std::vector<BspEdge> edges;
	std::vector<int32_t> surfEdges;
	std::vector<BspModel> models;
};

struct BspFaceLightmapInfo
{
	int32_t textureMins[2] = {}; // floor(min / 16) * 16, in texture space
	int32_t extents[2] = {}; // (ceil(max / 16) - floor(min / 16)) * 16
	int32_t width = 0; // extents[0] / 16 + 1 luxels
	int32_t height = 0;
	int32_t numStyles = 0; // leading styles that are not 255
	// Byte offsets into BspFile::lighting for each used style, -1 for unused ones.
	int32_t styleOffsets[BSP_MAX_LIGHTSTYLES] = { -1, -1, -1, -1 };
};

// Parses a whole BSP file. On failure returns nullopt and, if given, fills outError.
std::optional<BspFile> ParseBsp(const uint8_t* data, size_t size, std::string* outError = nullptr);

// Parses entity text ("{ "key" "value" ... }" blocks). Returns false on malformed text.
bool ParseBspEntities(const std::string& text, std::vector<BspEntity>& outEntities, std::string* outError = nullptr);

// Positions of the face's vertices in winding order, resolved through surfedges and edges.
bool GetBspFaceVertices(const BspFile& bsp, size_t faceIndex, std::vector<BspVec3>& outVertices);

// Texture-space extents and lightmap layout of a face, using the GoldSrc 16-texel luxel rules.
bool GetBspFaceLightmapInfo(const BspFile& bsp, size_t faceIndex, BspFaceLightmapInfo& outInfo);

// Decompressed PVS row for a leaf: one bit per leaf 1..visLeafs (bit 0 = leaf 1).
// Leaves without visibility data see everything. Returns false on corrupt data.
bool DecompressBspPVS(const BspFile& bsp, size_t leafIndex, std::vector<uint8_t>& outRow);

// Leaf index containing the point, walking the hull 0 nodes of the given model.
std::optional<int32_t> FindBspLeaf(const BspFile& bsp, const BspVec3& point, size_t modelIndex = 0);

// Contents at the point for a hull: hull 0 uses nodes/leafs, hulls 1..3 use clipnodes.
std::optional<int32_t> GetBspHullPointContents(const BspFile& bsp, int hull, const BspVec3& point, size_t modelIndex = 0);
