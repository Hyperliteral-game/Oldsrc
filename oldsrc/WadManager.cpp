#include "WadManager.h"
#include "Console.h"
#include "FileSystem.h"
#include "Log.h"
#include "WadGS.h"

#include <algorithm>
#include <cctype>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <system_error>
#include <unordered_map>
#include <vector>

namespace fs = std::filesystem;

namespace
{
	struct WadFile
	{
		std::string name; // as first asked for, for messages
		fs::path fullPath;
		size_t fileSize = 0;
		fs::file_time_type writeTime{};
		uint32_t textureCount = 0;
		// Lower-case name -> lump
		Wad3LumpIndex lumps;
	};

	// Key: lower-case full path, so "test.wad" and "TEST.WAD" share one entry
	std::unordered_map<std::wstring, std::unique_ptr<WadFile>> g_wads;
	std::vector<WadFile*> g_mounted;

	std::wstring PathKey(const fs::path& path)
	{
		std::error_code ec;
		const fs::path canonical = fs::weakly_canonical(path, ec);
		std::wstring key = ec ? path.native() : canonical.native();
		for (wchar_t& c : key)
		{
			c = static_cast<wchar_t>(std::towlower(c));
		}
		return key;
	}

	size_t GetStreamSize(std::ifstream& file)
	{
		file.seekg(0, std::ios::end);
		const std::streamoff end = file.tellg();
		return end > 0 ? static_cast<size_t>(end) : 0;
	}

	// The file's bytes for the shared WAD3 code in WadGS.cpp, which the fuzz test also runs
	Wad3ReadFunc StreamReader(std::ifstream& file)
	{
		return [&file](size_t offset, size_t size, std::vector<uint8_t>& out)
			{
				out.resize(size);
				file.clear(); // A short read earlier leaves eof set, which would fail this seek
				file.seekg(static_cast<std::streamoff>(offset), std::ios::beg);
				return static_cast<bool>(file.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(size)));
			};
	}

	// Reads the header and the lump directory; the lump data stays on disk
	bool ReadDirectory(std::ifstream& file, WadFile& wad)
	{
		wad.fileSize = 0;
		const size_t fileSize = GetStreamSize(file);
		if (!Wad3_ReadDirectory(StreamReader(file), fileSize, wad.lumps, wad.textureCount))
		{
			return false;
		}
		wad.fileSize = fileSize;
		return true;
	}

	WadFile* OpenWad(const char* path)
	{
		const fs::path fullPath = FS_FindFile(path);
		if (fullPath.empty())
		{
			Log_Printf(LogLevel::Warning, "WAD %s not found", path);
			return nullptr;
		}

		const std::wstring key = PathKey(fullPath);
		const auto found = g_wads.find(key);
		if (found != g_wads.end())
		{
			return found->second.get();
		}

		auto wad = std::make_unique<WadFile>();
		wad->name = path;
		wad->fullPath = fullPath;
		std::ifstream file(fullPath, std::ios::binary);
		if (!file || !ReadDirectory(file, *wad))
		{
			Log_Printf(LogLevel::Warning, "%s is not a valid WAD3 file", FS_DisplayPath(fullPath).c_str());
			return nullptr;
		}
		std::error_code ec;
		wad->writeTime = fs::last_write_time(fullPath, ec);

		Log_Printf(LogLevel::Info, "Opened %s: %u textures (%s)", path, wad->textureCount, FS_DisplayPath(fullPath).c_str());
		WadFile* result = wad.get();
		g_wads.emplace(key, std::move(wad));
		return result;
	}

	bool ReadTexture(WadFile& wad, const char* textureName, IndexedTexture8& outTexture)
	{
		// Checked before looking the name up: offsets from an old directory would read the wrong
		// bytes after a WAD tool saved, and a texture added since would never be found. Only a
		// stat, so a search through several mounted WADs does not open every file.
		std::error_code sizeError;
		std::error_code timeError;
		const uintmax_t diskSize = fs::file_size(wad.fullPath, sizeError);
		const fs::file_time_type writeTime = fs::last_write_time(wad.fullPath, timeError);
		const bool changed = sizeError || timeError || diskSize != wad.fileSize || writeTime != wad.writeTime;

		const std::string key = Wad3_LumpKey(textureName);
		if (!changed && wad.lumps.find(key) == wad.lumps.end())
		{
			return false;
		}

		std::ifstream file(wad.fullPath, std::ios::binary);
		if (!file)
		{
			return false;
		}

		if (changed)
		{
			// A failed read leaves fileSize 0, so the next lookup tries again (the file may have
			// been caught half written)
			wad.writeTime = writeTime;
			if (!ReadDirectory(file, wad))
			{
				Log_Printf(LogLevel::Warning, "%s changed on disk and is no longer a valid WAD3 file", wad.name.c_str());
				return false;
			}
			Log_Printf(LogLevel::Info, "%s changed on disk, read its directory again", wad.name.c_str());
		}

		return Wad3_ReadTexture(StreamReader(file), wad.fileSize, wad.lumps, textureName, outTexture);
	}
}

bool Wad_Mount(const char* path)
{
	if (!path || path[0] == '\0')
	{
		return false;
	}
	WadFile* wad = OpenWad(path);
	if (!wad)
	{
		return false;
	}
	if (std::find(g_mounted.begin(), g_mounted.end(), wad) == g_mounted.end())
	{
		g_mounted.push_back(wad);
	}
	return true;
}

namespace
{
	// The mounted entry for path, or g_mounted.end(). Only looks in the cache, so asking about a
	// WAD that was never opened does not open (or warn about) it.
	std::vector<WadFile*>::iterator FindMounted(const char* path)
	{
		const fs::path fullPath = (path && path[0] != '\0') ? FS_FindFile(path) : fs::path();
		if (fullPath.empty())
		{
			return g_mounted.end();
		}
		const auto found = g_wads.find(PathKey(fullPath));
		if (found == g_wads.end())
		{
			return g_mounted.end();
		}
		return std::find(g_mounted.begin(), g_mounted.end(), found->second.get());
	}
}

bool Wad_Unmount(const char* path)
{
	const auto it = FindMounted(path);
	if (it == g_mounted.end())
	{
		return false;
	}
	g_mounted.erase(it);
	return true;
}

bool Wad_IsMounted(const char* path)
{
	return FindMounted(path) != g_mounted.end();
}

void Wad_UnmountAll()
{
	g_mounted.clear();
}

bool Wad_FindTexture(const char* textureName, IndexedTexture8& outTexture)
{
	if (!textureName || textureName[0] == '\0')
	{
		return false;
	}
	for (WadFile* wad : g_mounted)
	{
		if (ReadTexture(*wad, textureName, outTexture))
		{
			return true;
		}
	}
	return false;
}

void Wad_RegisterCommands(Console& console)
{
	console.RegisterCommand("wad_add", [](const std::vector<std::string>& args)
		{
			if (args.size() < 2)
			{
				Log_Write(LogLevel::Info, "Usage: wad_add <file.wad> [more files]");
				return;
			}
			for (size_t i = 1; i < args.size(); ++i)
			{
				if (Wad_Mount(args[i].c_str()))
					Log_Printf(LogLevel::Info, "Mounted %s", args[i].c_str());
			}
		}, "Add WAD files to the texture search list: wad_add <file.wad> [more files]");

	console.RegisterCommand("wadlist", [](const std::vector<std::string>&)
		{
			if (g_mounted.empty())
			{
				Log_Write(LogLevel::Info, "No WADs mounted (wad_add <file.wad>)");
			}
			for (size_t i = 0; i < g_mounted.size(); ++i)
			{
				const WadFile& wad = *g_mounted[i];
				Log_Printf(LogLevel::Info, "  %zu. %s - %u textures, %zu lumps (%s)", i + 1, wad.name.c_str(),
					wad.textureCount, wad.lumps.size(), FS_DisplayPath(wad.fullPath).c_str());
			}
			Log_Printf(LogLevel::Info, "%zu mounted, %zu open", g_mounted.size(), g_wads.size());
		}, "List the mounted WADs in search order");
}

void Wad_Shutdown()
{
	g_mounted.clear();
	g_wads.clear();
}

bool LoadWad3TextureByName(
	const char* wadPath,
	const char* textureName,
	IndexedTexture8& outTexture)
{
	if (!wadPath || wadPath[0] == '\0' || !textureName || textureName[0] == '\0')
	{
		return false;
	}
	WadFile* wad = OpenWad(wadPath);
	return wad && ReadTexture(*wad, textureName, outTexture);
}
