#pragma once

#include "IndexedTexture.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

// WAD3 parsing on bytes in memory, with no file access, so the WAD manager can read only the
// parts it needs and tests can feed it any buffer. Every offset and size read from the data is
// bounds checked: corrupt input returns false, it never reads outside the buffer.

constexpr size_t WAD3_HEADER_SIZE = 12;      // "WAD3", lump count, directory offset
constexpr size_t WAD3_LUMP_ENTRY_SIZE = 32;  // one directory entry
constexpr uint8_t WAD3_TYPE_MIPTEX = 0x43;

struct Wad3Lump
{
	uint32_t offset;    // from the start of the file
	uint32_t diskSize;  // bytes stored in the file
	uint32_t size;      // uncompressed size
	uint8_t type;       // WAD3_TYPE_MIPTEX for textures
	uint8_t compression;
	char name[17];      // the 16-byte name, always null-terminated here
};

// Reads the header from the first WAD3_HEADER_SIZE bytes of data. False unless the magic is
// "WAD3", there is at least one lump and the directory fits in a file of fileSize bytes.
bool Wad3_ParseHeader(
	const uint8_t* data,
	size_t size,
	size_t fileSize,
	uint32_t& outNumLumps,
	uint32_t& outDirOffset);

// Decodes numLumps directory entries (numLumps * WAD3_LUMP_ENTRY_SIZE bytes)
bool Wad3_ParseDirectory(
	const uint8_t* data,
	size_t size,
	uint32_t numLumps,
	std::vector<Wad3Lump>& outLumps);

// An uncompressed miptex lump that lies inside a file of fileSize bytes
bool Wad3_IsTextureLump(const Wad3Lump& lump, size_t fileSize);

// Decodes one miptex lump (header, 4 mips, palette). textureName starting with '{' marks a
// transparent texture, as does the name stored in the lump.
bool Wad3_ParseMipTex(
	const uint8_t* data,
	size_t size,
	const char* textureName,
	IndexedTexture8& outTexture);

// Lookup key of a lump name: lower case, at most the 16 characters the file stores
std::string Wad3_LumpKey(const char* name);

// Lump directory keyed by Wad3_LumpKey
using Wad3LumpIndex = std::unordered_map<std::string, Wad3Lump>;

// Reads size bytes at offset of a WAD file into out (resized to size); false if it cannot.
// Lets the same directory and texture code run on a file on disk and on bytes in memory.
using Wad3ReadFunc = std::function<bool(size_t offset, size_t size, std::vector<uint8_t>& out)>;

// Reads the header and directory of a file of fileSize bytes and indexes its lumps by name.
// The first lump of a name wins, except that a texture beats an earlier non-texture lump,
// which matches a linear search for the first texture with the name. outTextureCount is the
// number of texture lumps.
bool Wad3_ReadDirectory(const Wad3ReadFunc& read, size_t fileSize, Wad3LumpIndex& outIndex, uint32_t& outTextureCount);

// Reads and decodes textureName using an index from Wad3_ReadDirectory of the same file
bool Wad3_ReadTexture(
	const Wad3ReadFunc& read,
	size_t fileSize,
	const Wad3LumpIndex& index,
	const char* textureName,
	IndexedTexture8& outTexture);

// A whole WAD file in memory, through the same Wad3_ReadDirectory / Wad3_ReadTexture code the
// WAD manager uses for files on disk
bool Wad3_LoadTextureFromMemory(
	const uint8_t* data,
	size_t size,
	const char* textureName,
	IndexedTexture8& outTexture);
