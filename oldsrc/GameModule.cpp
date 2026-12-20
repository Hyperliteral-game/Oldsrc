#include "GameModule.h"
#include "Cvar.h"
#include "DebugPanel.h"
#include "Entity.h"
#include "Log.h"
#include "Render2D.h"
#include "Sound.h"
#include "StudioModel.h"

#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace
{
	// A loaded game.dll with its exports resolved and its API version checked.
	struct GameModule
	{
		HMODULE dll = nullptr;
		std::wstring path; // The copy that is actually loaded
		GameInitFunc init = nullptr;
		GameUpdateFunc update = nullptr;
		GameRenderFunc render = nullptr;
		GameShutdownFunc shutdown = nullptr;
		GameLevelChangedFunc levelChanged = nullptr; // optional export
	};

	constexpr double kPollInterval = 0.5;
	constexpr u32 kMaxCopySlots = 64;

	EngineAPI* g_engineApi = nullptr;
	GameModule g_game;
	std::wstring g_binDir;
	std::wstring g_sourcePath;
	u32 g_nextCopyIndex = 0;

	FILETIME g_loadedWriteTime = {};
	FILETIME g_pendingWriteTime = {};
	bool g_hasPending = false;
	FILETIME g_reportedFailureTime = {};
	// A build that loaded but was refused (API version, missing exports) stays refused, so it is
	// not copied and loaded again on every poll; only a new build is tried.
	FILETIME g_rejectedWriteTime = {};
	double g_nextPollTime = 0.0;

	bool SameTime(const FILETIME& a, const FILETIME& b)
	{
		return a.dwLowDateTime == b.dwLowDateTime && a.dwHighDateTime == b.dwHighDateTime;
	}

	bool GetWriteTime(const std::wstring& path, FILETIME& outTime)
	{
		WIN32_FILE_ATTRIBUTE_DATA data = {};
		if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data))
		{
			return false;
		}
		outTime = data.ftLastWriteTime;
		return true;
	}

	// File offset of an RVA, or 0 if no section holds rva + size bytes
	size_t RvaToFileOffset(const std::vector<uint8_t>& image, const IMAGE_NT_HEADERS64& nt, size_t sectionsOffset, DWORD rva, DWORD size)
	{
		for (WORD i = 0; i < nt.FileHeader.NumberOfSections; ++i)
		{
			const size_t at = sectionsOffset + i * sizeof(IMAGE_SECTION_HEADER);
			if (at + sizeof(IMAGE_SECTION_HEADER) > image.size())
			{
				return 0;
			}
			IMAGE_SECTION_HEADER section;
			std::memcpy(&section, image.data() + at, sizeof(section));
			if (rva >= section.VirtualAddress && rva - section.VirtualAddress + size <= section.SizeOfRawData)
			{
				const size_t offset = section.PointerToRawData + static_cast<size_t>(rva - section.VirtualAddress);
				return offset + size <= image.size() ? offset : 0;
			}
		}
		return 0;
	}

	// A debugger attached to the engine opens the PDB that the loaded dll names, and keeps it
	// open. If that were Game.pdb, the next link of Game would fail to write it (LNK1201) and hot
	// reload would stop working exactly while debugging. So each copy gets its own copy of the
	// PDB, and the copy's CodeView record is pointed at it. Only the file name is written: it
	// always fits in place of the original full path, and debuggers look for it next to the dll.
	void GiveCopyItsOwnPdb(const std::wstring& dllCopyPath, const std::wstring& pdbCopyPath)
	{
		std::vector<uint8_t> image;
		{
			std::ifstream file(dllCopyPath, std::ios::binary);
			if (!file)
			{
				return;
			}
			image.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
		}

		IMAGE_DOS_HEADER dos;
		IMAGE_NT_HEADERS64 nt;
		if (image.size() < sizeof(dos))
		{
			return;
		}
		std::memcpy(&dos, image.data(), sizeof(dos));
		const size_t ntOffset = static_cast<size_t>(dos.e_lfanew);
		if (dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew < 0 || ntOffset + sizeof(nt) > image.size())
		{
			return;
		}
		std::memcpy(&nt, image.data() + ntOffset, sizeof(nt));
		if (nt.Signature != IMAGE_NT_SIGNATURE || nt.OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC ||
			nt.OptionalHeader.NumberOfRvaAndSizes <= IMAGE_DIRECTORY_ENTRY_DEBUG)
		{
			return;
		}
		const size_t sectionsOffset = ntOffset + offsetof(IMAGE_NT_HEADERS64, OptionalHeader) + nt.FileHeader.SizeOfOptionalHeader;
		const IMAGE_DATA_DIRECTORY debugDir = nt.OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_DEBUG];
		const size_t dirOffset = RvaToFileOffset(image, nt, sectionsOffset, debugDir.VirtualAddress, debugDir.Size);
		if (debugDir.Size == 0 || dirOffset == 0)
		{
			return;
		}

		// RSDS record: signature, GUID, age, then the null-terminated UTF-8 PDB path
		constexpr size_t kPathOffset = 4 + 16 + 4;
		for (size_t i = 0; i < debugDir.Size / sizeof(IMAGE_DEBUG_DIRECTORY); ++i)
		{
			IMAGE_DEBUG_DIRECTORY entry;
			std::memcpy(&entry, image.data() + dirOffset + i * sizeof(entry), sizeof(entry));
			const size_t record = entry.PointerToRawData;
			if (entry.Type != IMAGE_DEBUG_TYPE_CODEVIEW || entry.SizeOfData <= kPathOffset ||
				record + entry.SizeOfData > image.size() || std::memcmp(image.data() + record, "RSDS", 4) != 0)
			{
				continue;
			}

			char* path = reinterpret_cast<char*>(image.data() + record + kPathOffset);
			const size_t capacity = entry.SizeOfData - kPathOffset;
			const std::string originalPdb(path, strnlen(path, capacity));
			const std::wstring copyName = pdbCopyPath.substr(pdbCopyPath.find_last_of(L"\\/") + 1u);
			std::string newName; // Game_loaded_<n>.pdb is plain ASCII
			for (const wchar_t c : copyName)
			{
				newName += static_cast<char>(c);
			}
			if (originalPdb.empty() || newName.size() >= capacity)
			{
				return;
			}

			// The original path is where the linker wrote it; fall back to the dll's folder
			std::wstring source;
			const int length = MultiByteToWideChar(CP_UTF8, 0, originalPdb.c_str(), -1, nullptr, 0);
			if (length > 0)
			{
				source.resize(static_cast<size_t>(length));
				MultiByteToWideChar(CP_UTF8, 0, originalPdb.c_str(), -1, source.data(), length);
				source.resize(static_cast<size_t>(length - 1));
			}
			if (source.empty() || GetFileAttributesW(source.c_str()) == INVALID_FILE_ATTRIBUTES)
			{
				source = g_binDir + source.substr(source.find_last_of(L"\\/") + 1u);
			}
			if (!CopyFileW(source.c_str(), pdbCopyPath.c_str(), FALSE))
			{
				return; // No symbols for this copy, nothing worse
			}

			std::memset(path, 0, capacity);
			std::memcpy(path, newName.c_str(), newName.size());
			std::ofstream out(dllCopyPath, std::ios::binary | std::ios::trunc);
			out.write(reinterpret_cast<const char*>(image.data()), static_cast<std::streamsize>(image.size()));
			if (!out)
			{
				DeleteFileW(pdbCopyPath.c_str());
			}
			return;
		}
	}

	std::wstring PdbPathOf(const std::wstring& dllPath)
	{
		return dllPath.substr(0, dllPath.size() - 4) + L".pdb";
	}

	// Copies Game.dll to the first free Game_loaded_<n>.dll. A slot can be taken by another
	// running engine instance, whose copy is locked, so keep looking.
	bool CopyGameDll(std::wstring& outPath)
	{
		for (u32 attempt = 0; attempt < kMaxCopySlots; ++attempt)
		{
			const u32 index = (g_nextCopyIndex + attempt) % kMaxCopySlots;
			const std::wstring path = g_binDir + L"Game_loaded_" + std::to_wstring(index) + L".dll";
			if (path == g_game.path)
			{
				continue;
			}
			if (CopyFileW(g_sourcePath.c_str(), path.c_str(), FALSE))
			{
				GiveCopyItsOwnPdb(path, PdbPathOf(path));
				g_nextCopyIndex = (index + 1u) % kMaxCopySlots;
				outPath = path;
				return true;
			}
		}
		return false;
	}

	// Removes copies left behind by a previous run that did not shut down cleanly.
	// Copies still loaded by another engine instance (or PDBs a debugger holds) are locked and stay.
	void DeleteStaleCopies()
	{
		for (const wchar_t* pattern : { L"Game_loaded_*.dll", L"Game_loaded_*.pdb" })
		{
			WIN32_FIND_DATAW found = {};
			HANDLE find = FindFirstFileW((g_binDir + pattern).c_str(), &found);
			if (find == INVALID_HANDLE_VALUE)
			{
				continue;
			}
			do
			{
				DeleteFileW((g_binDir + found.cFileName).c_str());
			} while (FindNextFileW(find, &found));
			FindClose(find);
		}
	}

	// Loads the dll, resolves every export and compares its GameInfo with this engine.
	// On any failure nothing stays loaded; the reason is logged when reportErrors is set.
	bool LoadModule(GameModule& module, const std::wstring& dllPath, bool reportErrors)
	{
		module = GameModule{};

		HMODULE dll = LoadLibraryW(dllPath.c_str());
		if (!dll)
		{
			if (reportErrors)
			{
				Log_Printf(LogLevel::Error, "Failed to load %ls (error %lu)", dllPath.c_str(), GetLastError());
			}
			return false;
		}

		// Check the version before touching anything else: a game built against another
		// EngineAPI layout would read the wrong function pointers and crash later.
		auto getInfo = reinterpret_cast<GetGameInfoFunc>(GetProcAddress(dll, "GetGameInfo"));
		if (!getInfo)
		{
			if (reportErrors)
			{
				Log_Write(LogLevel::Error, "Game.dll has no GetGameInfo export; it was built for an older engine, rebuild Game");
			}
			FreeLibrary(dll);
			return false;
		}

		GameInfo info = {};
		getInfo(&info);
		if (info.apiVersion != ENGINE_API_VERSION || info.engineApiSize != sizeof(EngineAPI))
		{
			if (reportErrors)
			{
				Log_Printf(LogLevel::Error,
					"Game.dll was built against engine API version %u (EngineAPI %u bytes), this engine is version %u (%u bytes); rebuild Game",
					info.apiVersion, info.engineApiSize,
					ENGINE_API_VERSION, static_cast<u32>(sizeof(EngineAPI)));
			}
			FreeLibrary(dll);
			return false;
		}

		module.init = reinterpret_cast<GameInitFunc>(GetProcAddress(dll, "Game_Init"));
		module.update = reinterpret_cast<GameUpdateFunc>(GetProcAddress(dll, "Game_Update"));
		module.render = reinterpret_cast<GameRenderFunc>(GetProcAddress(dll, "Game_Render"));
		module.shutdown = reinterpret_cast<GameShutdownFunc>(GetProcAddress(dll, "Game_Shutdown"));
		if (!module.init || !module.update || !module.render || !module.shutdown)
		{
			if (reportErrors)
			{
				Log_Write(LogLevel::Error, "Game.dll is missing Game_Init, Game_Update, Game_Render or Game_Shutdown");
			}
			FreeLibrary(dll);
			module = GameModule{};
			return false;
		}

		module.levelChanged = reinterpret_cast<GameLevelChangedFunc>(GetProcAddress(dll, "Game_LevelChanged"));
		module.dll = dll;
		module.path = dllPath;
		return true;
	}

	void UnloadModule(GameModule& module)
	{
		if (module.dll)
		{
			FreeLibrary(module.dll);
			DeleteFileW(module.path.c_str());
			// Fails while a debugger still holds it; DeleteStaleCopies gets it on the next start
			DeleteFileW(PdbPathOf(module.path).c_str());
		}
		module = GameModule{};
	}

	void ShutdownGame()
	{
		if (!g_game.dll)
		{
			return;
		}
		g_game.shutdown();
		Cvar_ClearGameCallbacks();
		DebugPanel_GameUnloading();
		Entity_GameUnloading();
		if (const u32 leaked = Render2D_FreeAll())
		{
			Log_Printf(LogLevel::Warning, "Game left %u textures/sprites allocated; freed them", leaked);
		}
		if (const u32 leaked = Studio_FreeOwner(StudioOwner::Game))
		{
			Log_Printf(LogLevel::Warning, "Game left %u models/model instances allocated; freed them", leaked);
		}
		if (const u32 playing = Sound_StopGameChannels())
		{
			Log_Printf(LogLevel::Warning, "Game left %u sounds playing; stopped them", playing);
		}
		UnloadModule(g_game);
	}

	enum class LoadResult
	{
		Loaded,
		CopyFailed, // Usually the linker still holds Game.dll: worth trying again
		Rejected,   // The copy did not load or was refused: the same file will fail again
	};

	// Copies and loads the current Game.dll into outModule (not yet initialised).
	LoadResult LoadCurrentCopy(GameModule& outModule, bool reportErrors)
	{
		std::wstring copyPath;
		if (!CopyGameDll(copyPath))
		{
			if (reportErrors)
			{
				Log_Printf(LogLevel::Error, "Failed to copy %ls (error %lu)", g_sourcePath.c_str(), GetLastError());
			}
			return LoadResult::CopyFailed;
		}
		if (!LoadModule(outModule, copyPath, reportErrors))
		{
			DeleteFileW(copyPath.c_str());
			DeleteFileW(PdbPathOf(copyPath).c_str());
			return LoadResult::Rejected;
		}
		return LoadResult::Loaded;
	}

	void Reload(const FILETIME& writeTime)
	{
		// Report a failure once per build of Game.dll, not on every retry
		const bool reportErrors = !SameTime(writeTime, g_reportedFailureTime);

		GameModule next;
		const LoadResult result = LoadCurrentCopy(next, reportErrors);
		if (result == LoadResult::Rejected)
		{
			Log_Write(LogLevel::Warning, "Game.dll changed but was refused; keeping the current game until Game.dll is rebuilt");
			g_rejectedWriteTime = writeTime;
			return;
		}
		if (result != LoadResult::Loaded)
		{
			if (reportErrors)
			{
				Log_Write(LogLevel::Warning, "Game.dll changed but could not be copied; keeping the current game and retrying");
				g_reportedFailureTime = writeTime;
			}
			return;
		}

		ShutdownGame();
		g_game = next;
		g_loadedWriteTime = writeTime;

		if (!g_game.init(g_engineApi))
		{
			Log_Write(LogLevel::Error, "Game_Init failed after reload; running without a game until Game.dll changes again");
			ShutdownGame();
			return;
		}
		// The map's entities of the game's classes are spawned again by the new code
		Entity_GameLoaded();
		Log_Printf(LogLevel::Info, "Reloaded Game.dll (%ls)", g_game.path.c_str() + g_binDir.size());
	}
}

bool GameHost_Start(EngineAPI* engineApi)
{
	g_engineApi = engineApi;

	// Game.dll is looked up next to the executable, as LoadLibrary("game.dll") did
	wchar_t exePath[MAX_PATH] = {};
	const DWORD length = GetModuleFileNameW(nullptr, exePath, MAX_PATH);
	if (length == 0 || length >= MAX_PATH)
	{
		Log_Write(LogLevel::Error, "Could not get the executable path");
		return false;
	}
	g_binDir.assign(exePath, length);
	g_binDir.resize(g_binDir.find_last_of(L"\\/") + 1u);
	g_sourcePath = g_binDir + L"Game.dll";

	DeleteStaleCopies();

	if (!GetWriteTime(g_sourcePath, g_loadedWriteTime))
	{
		Log_Printf(LogLevel::Error, "%ls not found", g_sourcePath.c_str());
		return false;
	}
	if (LoadCurrentCopy(g_game, true) != LoadResult::Loaded)
	{
		return false;
	}
	if (!g_game.init(engineApi))
	{
		Log_Write(LogLevel::Error, "Game_Init failed");
		ShutdownGame();
		return false;
	}
	return true;
}

void GameHost_Poll(double now)
{
	if (now < g_nextPollTime)
	{
		return;
	}
	g_nextPollTime = now + kPollInterval;

	FILETIME writeTime = {};
	if (!GetWriteTime(g_sourcePath, writeTime))
	{
		return; // Missing while the linker replaces it; look again next poll
	}
	if (SameTime(writeTime, g_loadedWriteTime) || SameTime(writeTime, g_rejectedWriteTime))
	{
		g_hasPending = false;
		return;
	}

	// Only reload once the write time has stayed the same for a whole poll interval,
	// so a dll the linker is still writing is not picked up.
	if (!g_hasPending || !SameTime(writeTime, g_pendingWriteTime))
	{
		g_pendingWriteTime = writeTime;
		g_hasPending = true;
		return;
	}

	Reload(writeTime);
}

void GameHost_Update(float fixedDt)
{
	if (g_game.dll)
	{
		g_game.update(fixedDt);
	}
}

void GameHost_Render(float alpha)
{
	if (g_game.dll)
	{
		g_game.render(alpha);
	}
}

void GameHost_LevelChanged(const char* previousMap, const char* map, const char* landmark)
{
	if (g_game.dll && g_game.levelChanged)
	{
		g_game.levelChanged(previousMap ? previousMap : "", map ? map : "", landmark ? landmark : "");
	}
}

void GameHost_Stop()
{
	ShutdownGame();
	g_hasPending = false;
}
