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
		std::unordered_map<std::string, Wad3Lump> lumps;
	};

	// Key: lower-case full path, so "test.wad" and "TEST.WAD" share one entry
	std::unordered_map<std::wstring, std::unique_ptr<WadFile>> g_wads;
	std::vector<WadFile*> g_mounted;

	// WAD names are compared case-insensitively over at most the 16 characters the file stores
	std::string LumpKey(const char* name)
	{
		std::string key;
		for (size_t i = 0; i < 16 && name[i] != '\0'; ++i)
		{
			key += static_cast<char>(std::tolower(static_cast<unsigned char>(name[i])));
		}
		return key;
	}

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

	// Reads the header and the lump directory; the lump data stays on disk
	bool ReadDirectory(std::ifstream& file, WadFile& wad)
	{
		wad.lumps.clear();
		wad.textureCount = 0;
		wad.fileSize = 0;

		const size_t fileSize = GetStreamSize(file);
		uint8_t header[WAD3_HEADER_SIZE] = {};
		uint32_t numLumps = 0;
		uint32_t dirOffset = 0;
		file.seekg(0, std::ios::beg);
		if (fileSize < sizeof(header) ||
			!file.read(reinterpret_cast<char*>(header), sizeof(header)) ||
			!Wad3_ParseHeader(header, sizeof(header), fileSize, numLumps, dirOffset))
		{
			return false;
		}

		// Wad3_ParseHeader checked that the directory fits in the file
		std::vector<uint8_t> directory(static_cast<size_t>(numLumps) * WAD3_LUMP_ENTRY_SIZE);
		file.seekg(static_cast<std::streamoff>(dirOffset), std::ios::beg);
		std::vector<Wad3Lump> lumps;
		if (!file.read(reinterpret_cast<char*>(directory.data()), static_cast<std::streamsize>(directory.size())) ||
			!Wad3_ParseDirectory(directory.data(), directory.size(), numLumps, lumps))
		{
			return false;
		}

		wad.lumps.reserve(lumps.size());
		for (const Wad3Lump& lump : lumps)
		{
			const bool isTexture = Wad3_IsTextureLump(lump, fileSize);
			auto [it, inserted] = wad.lumps.emplace(LumpKey(lump.name), lump);
			// The first lump of a name wins, except that a texture beats an earlier non-texture
			// lump, matching a linear search for the first texture with the name
			if (!inserted && isTexture && !Wad3_IsTextureLump(it->second, fileSize))
			{
				it->second = lump;
			}
			if (isTexture)
			{
				++wad.textureCount;
			}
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

		const std::string key = LumpKey(textureName);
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

		const auto it = wad.lumps.find(key);
		if (it == wad.lumps.end() || !Wad3_IsTextureLump(it->second, wad.fileSize))
		{
			return false;
		}

		std::vector<uint8_t> data(it->second.diskSize);
		file.seekg(static_cast<std::streamoff>(it->second.offset), std::ios::beg);
		if (!file.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(data.size())))
		{
			return false;
		}
		return Wad3_ParseMipTex(data.data(), data.size(), textureName, outTexture);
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
