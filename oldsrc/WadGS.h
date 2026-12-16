#pragma once

#include "IndexedTexture.h"

#include <cstddef>
#include <cstdint>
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

// A whole WAD file in memory: finds the first miptex named textureName (case-insensitive)
bool Wad3_LoadTextureFromMemory(
	const uint8_t* data,
	size_t size,
	const char* textureName,
	IndexedTexture8& outTexture);
