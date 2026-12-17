#pragma once

#include "Texture.h"

class Console;

// Keeps every WAD that was opened, by full path, so each file is read and its directory parsed
// only once. The lump directory is kept in a hash map (lower-case name -> lump); lumps are read
// on demand. Mounted WADs form an ordered search list for textures: the ones a map names in
// its "wad" key, and any added with "wad_add <file>".
//
// Lump reads re-open the file instead of keeping a handle: textures are only read while
// loading, the extra open is cheap there, and no WAD stays locked while a WAD tool edits it.
// If the file's size or time changed since its directory was read, the directory is read again.

// Opens path (through the file system) if needed and appends it to the search list.
// True if it is mounted, including when it already was.
bool Wad_Mount(const char* path);

// Takes one WAD out of the search list (it stays cached). False if it was not mounted.
bool Wad_Unmount(const char* path);

// True if path names a WAD in the search list
bool Wad_IsMounted(const char* path);

// Empties the search list. Opened WADs stay cached for the next mount.
void Wad_UnmountAll();

// Searches the mounted WADs in mount order; the first one with the texture wins
bool Wad_FindTexture(const char* textureName, IndexedTexture8& outTexture);

// Adds wad_add and wadlist
void Wad_RegisterCommands(Console& console);

// Closes everything (cache and search list)
void Wad_Shutdown();

// One texture from one WAD file, which is opened and cached as above but not mounted
bool LoadWad3TextureByName(
	const char* wadPath,
	const char* textureName,
	IndexedTexture8& outTexture);
