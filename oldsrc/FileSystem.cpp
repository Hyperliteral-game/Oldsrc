#include "FileSystem.h"
#include "Console.h"
#include "Log.h"

#include <windows.h>

#include <cctype>
#include <fstream>
#include <map>
#include <system_error>

namespace fs = std::filesystem;

namespace
{
	// GoldSrc's base game folder name, so a Half-Life style install layout works as is
	const char* kBaseGameDir = "valve";

	fs::path g_rootDir; // folder of the executable
	std::string g_gameDir = kBaseGameDir;
	fs::path g_writeDir;
	std::vector<fs::path> g_searchPaths;

	// fs::path converts narrow strings with the ANSI code page and throws if it cannot
	bool ToPath(const char* text, fs::path& outPath)
	{
		if (!text || text[0] == '\0')
		{
			return false;
		}
		try
		{
			outPath = fs::path(text);
			return true;
		}
		catch (const std::exception&)
		{
			return false;
		}
	}

	// "C:\x", "\\server\x" and "\x" all name a fixed place; only "x\y" is searched
	bool IsAbsolute(const fs::path& path)
	{
		return path.has_root_name() || path.has_root_directory();
	}

	bool IsFile(const fs::path& path)
	{
		std::error_code ec;
		return fs::is_regular_file(path, ec);
	}

	// A plain folder name: -game must not be able to point outside the executable's folder
	bool IsValidGameDir(const std::string& name)
	{
		return !name.empty() && name != "." && name != ".." &&
			name.find_first_of("/\\:*?\"<>|") == std::string::npos;
	}

	fs::path GetExeDir()
	{
		std::wstring buffer(MAX_PATH, L'\0');
		for (;;)
		{
			const DWORD length = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
			if (length == 0)
			{
				return fs::current_path();
			}
			if (length < buffer.size())
			{
				buffer.resize(length);
				return fs::path(buffer).parent_path();
			}
			// Truncated: long paths need a bigger buffer
			buffer.resize(buffer.size() * 2);
		}
	}

	bool CreateParentFolders(const fs::path& path)
	{
		const fs::path parent = path.parent_path();
		if (parent.empty())
		{
			return true;
		}
		std::error_code ec;
		fs::create_directories(parent, ec);
		return fs::is_directory(parent, ec);
	}
}

bool FS_Init(const char* commandLine)
{
	g_rootDir = GetExeDir();
	g_gameDir = kBaseGameDir;

	const std::vector<std::string> tokens = Console::Tokenize(commandLine ? commandLine : "");
	for (size_t i = 0; i + 1 < tokens.size(); ++i)
	{
		if (_stricmp(tokens[i].c_str(), "-game") != 0)
			continue;
		if (IsValidGameDir(tokens[i + 1]))
			g_gameDir = tokens[i + 1];
		else
			Log_Printf(LogLevel::Warning, "-game %s: expected a folder name next to the executable, using %s",
				tokens[i + 1].c_str(), kBaseGameDir);
	}

	g_searchPaths.clear();
	const bool isMod = _stricmp(g_gameDir.c_str(), kBaseGameDir) != 0;
	if (isMod)
	{
		g_searchPaths.push_back(g_rootDir / g_gameDir);
	}
	g_searchPaths.push_back(g_rootDir / kBaseGameDir);
	g_searchPaths.push_back(g_rootDir);
	g_writeDir = g_rootDir / g_gameDir;

	std::error_code ec;
	if (isMod && !fs::is_directory(g_rootDir / g_gameDir, ec))
	{
		Log_Printf(LogLevel::Warning, "Game folder %s does not exist yet, files come from %s",
			FS_DisplayPath(g_rootDir / g_gameDir).c_str(), kBaseGameDir);
	}
	Log_Printf(LogLevel::Info, "File system: game \"%s\", root %s", g_gameDir.c_str(), FS_DisplayPath(g_rootDir).c_str());
	return true;
}

void FS_Shutdown()
{
	g_searchPaths.clear();
}

void FS_RegisterCommands(Console& console)
{
	console.RegisterCommand("path", [](const std::vector<std::string>&)
		{
			Log_Write(LogLevel::Info, "Search paths (the first folder with the file wins):");
			std::error_code ec;
			for (size_t i = 0; i < g_searchPaths.size(); ++i)
			{
				const bool exists = fs::is_directory(g_searchPaths[i], ec);
				Log_Printf(LogLevel::Info, "  %zu. %s%s", i + 1, FS_DisplayPath(g_searchPaths[i]).c_str(),
					exists ? "" : " (missing)");
			}
			Log_Printf(LogLevel::Info, "Write folder: %s", FS_DisplayPath(g_writeDir).c_str());
		}, "List the folders files are loaded from, in search order");
}

fs::path FS_FindFile(const char* path)
{
	fs::path relative;
	if (!ToPath(path, relative))
	{
		return {};
	}
	if (IsAbsolute(relative))
	{
		return IsFile(relative) ? relative : fs::path();
	}
	for (const fs::path& searchPath : g_searchPaths)
	{
		fs::path candidate = searchPath / relative;
		if (IsFile(candidate))
		{
			return candidate;
		}
	}
	return {};
}

bool FS_Exists(const char* path)
{
	return !FS_FindFile(path).empty();
}

bool FS_ReadFile(const char* path, std::vector<uint8_t>& outData)
{
	outData.clear();
	const fs::path fullPath = FS_FindFile(path);
	if (fullPath.empty())
	{
		return false;
	}

	std::ifstream file(fullPath, std::ios::binary | std::ios::ate);
	if (!file)
	{
		return false;
	}
	const std::streamoff size = file.tellg();
	if (size < 0)
	{
		return false;
	}
	outData.resize(static_cast<size_t>(size));
	file.seekg(0, std::ios::beg);
	if (size > 0 && !file.read(reinterpret_cast<char*>(outData.data()), static_cast<std::streamsize>(size)))
	{
		outData.clear();
		return false;
	}
	return true;
}

std::vector<std::string> FS_ListFiles(const char* directory, const char* extension)
{
	fs::path folder;
	if (!ToPath(directory, folder) || IsAbsolute(folder) || !extension)
	{
		return {};
	}
	const std::wstring wantedExtension = fs::path(extension).native();

	// Keyed by lower-case name: the same map in a mod and in valve is listed once
	std::map<std::string, std::string> names;
	for (const fs::path& searchPath : g_searchPaths)
	{
		std::error_code ec;
		for (fs::directory_iterator it(searchPath / folder, ec), end; !ec && it != end; it.increment(ec))
		{
			if (!it->is_regular_file(ec) || _wcsicmp(it->path().extension().c_str(), wantedExtension.c_str()) != 0)
			{
				continue;
			}
			const std::string name = FS_DisplayPath(it->path().filename());
			std::string key = name;
			for (char& c : key)
			{
				c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
			}
			names.emplace(key, name);
		}
	}

	std::vector<std::string> result;
	result.reserve(names.size());
	for (const auto& entry : names)
	{
		result.push_back(entry.second);
	}
	return result;
}

bool FS_FileTime(const char* path, uint64_t& outTime)
{
	const fs::path fullPath = FS_FindFile(path);
	if (fullPath.empty())
	{
		return false;
	}
	std::error_code ec;
	const fs::file_time_type time = fs::last_write_time(fullPath, ec);
	if (ec)
	{
		return false;
	}
	outTime = static_cast<uint64_t>(time.time_since_epoch().count());
	return true;
}

FILE* FS_Open(const char* path, const char* mode)
{
	if (!mode || mode[0] == '\0')
	{
		return nullptr;
	}
	const bool writes = strpbrk(mode, "wa+") != nullptr;
	const fs::path fullPath = writes ? FS_GetWritePath(path) : FS_FindFile(path);
	if (fullPath.empty())
	{
		return nullptr;
	}

	std::wstring wideMode;
	for (const char* c = mode; *c; ++c)
	{
		wideMode += static_cast<wchar_t>(static_cast<unsigned char>(*c));
	}
	FILE* file = nullptr;
	if (_wfopen_s(&file, fullPath.c_str(), wideMode.c_str()) != 0)
	{
		return nullptr;
	}
	return file;
}

fs::path FS_GetWritePath(const char* path)
{
	fs::path relative;
	if (!ToPath(path, relative))
	{
		return {};
	}
	// Writes stay inside the game's write folder whatever the name holds: an absolute path or a
	// ".." would let any command that passes on a user-typed name write anywhere on disk
	bool escapes = IsAbsolute(relative);
	for (const fs::path& part : relative)
	{
		escapes = escapes || part == "..";
	}
	if (escapes)
	{
		Log_Printf(LogLevel::Warning, "Refused to write %s: only paths inside the game folder can be written", path);
		return {};
	}
	const fs::path fullPath = g_writeDir / relative;
	if (!CreateParentFolders(fullPath))
	{
		return {};
	}
	return fullPath;
}

std::string FS_DisplayPath(const fs::path& path)
{
	const std::wstring& wide = path.native();
	if (wide.empty())
	{
		return {};
	}
	const int length = WideCharToMultiByte(CP_ACP, 0, wide.c_str(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
	std::string text(static_cast<size_t>(length > 0 ? length : 0), '\0');
	if (length > 0)
	{
		WideCharToMultiByte(CP_ACP, 0, wide.c_str(), static_cast<int>(wide.size()), text.data(), length, nullptr, nullptr);
	}
	return text;
}

const std::string& FS_GetGameDir()
{
	return g_gameDir;
}
