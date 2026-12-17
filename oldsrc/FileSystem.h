#pragma once

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

class Console;

// Virtual file system. Relative paths ("sprites/fire.spr", "config.cfg") are looked up in a
// list of search paths and the first folder that has the file wins, so a mod only ships the
// files it changes and inherits the rest from the base game. Search order:
//   1. <exe folder>/<mod>    only with -game <mod>
//   2. <exe folder>/valve    the base game folder
//   3. <exe folder>          so files dropped next to Launcher.exe keep working
// Absolute paths ("C:\maps\test.wad") skip the search paths, for tools and quick tests.
// Files the engine writes (config.cfg, screenshots) go to the game folder: the mod's with -game.

// Reads -game <dir> from the command line and builds the search paths. Call before anything
// loads a file.
bool FS_Init(const char* commandLine);
void FS_Shutdown();

// Adds the "path" command, which prints the search paths and the write folder
void FS_RegisterCommands(Console& console);

// Full path of the first match in the search paths, empty if the file is not found.
// An absolute path is returned as is if the file exists.
std::filesystem::path FS_FindFile(const char* path);
bool FS_Exists(const char* path);

// Reads the whole file into outData (cleared first). False if it is missing or unreadable.
bool FS_ReadFile(const char* path, std::vector<uint8_t>& outData);

// Names of the files in a folder of every search path whose extension matches (e.g. ".bsp",
// any case), each name once and sorted, for listings such as "maps". Folder names are left out.
std::vector<std::string> FS_ListFiles(const char* directory, const char* extension);

// Last write time in 100 ns ticks; only meaningful compared with other FS_FileTime values
bool FS_FileTime(const char* path, uint64_t& outTime);

// fopen through the file system: read modes ("r", "rb") search the search paths, any mode that
// writes ("w", "a", "+") opens the file in the write folder, creating missing folders.
// Returns nullptr on failure. Close with fclose.
FILE* FS_Open(const char* path, const char* mode);

// Full path for writing path (relative to the write folder), creating missing folders.
// Absolute paths and paths with ".." are refused (empty result), so nothing is written outside
// the write folder. Empty on failure.
std::filesystem::path FS_GetWritePath(const char* path);

// Path as text for messages (characters the ANSI code page lacks become '?')
std::string FS_DisplayPath(const std::filesystem::path& path);

// Folder name of the game being run, e.g. "valve" or the -game mod
const std::string& FS_GetGameDir();
