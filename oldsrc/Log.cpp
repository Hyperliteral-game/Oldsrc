#include "Log.h"
#include "Console.h"

#include <cstdarg>
#include <cstdio>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace
{
	std::mutex g_logMutex;
	FILE* g_logFile = nullptr;
	bool g_logFileDisabled = false;

	Console* g_logConsole = nullptr;
	// Stays true until a console has come and gone, so nothing piles up after shutdown.
	bool g_queueForConsole = true;
	std::vector<std::pair<LogLevel, std::string>> g_consoleQueue;

	const char* LevelTag(LogLevel level)
	{
		switch (level)
		{
		case LogLevel::Warning: return "[WARN] ";
		case LogLevel::Error:   return "[ERROR] ";
		default:                return "[INFO] ";
		}
	}

	void DeliverToConsole(Console& console, LogLevel level, const std::string& text)
	{
		switch (level)
		{
		case LogLevel::Warning: console.AppendEntry(text, 1); break;
		case LogLevel::Error:   console.AppendEntry(text, 2); break;
		default:                console.AppendEntry(text, 0); break;
		}
	}
}

void Log_Write(LogLevel level, const char* message)
{
	std::string text = message ? message : "";
	// Callers used to end their lines with '\n' themselves; the logger adds its own.
	while (!text.empty() && (text.back() == '\n' || text.back() == '\r'))
	{
		text.pop_back();
	}

	const std::string line = std::string(LevelTag(level)) + text + "\n";

	std::lock_guard<std::mutex> lock(g_logMutex);

	if (!g_logFile && !g_logFileDisabled)
	{
		// Truncate on the first message so the file only holds the current run.
		if (fopen_s(&g_logFile, "oldsrc.log", "w") != 0)
		{
			g_logFile = nullptr;
			g_logFileDisabled = true;
		}
	}
	if (g_logFile)
	{
		fputs(line.c_str(), g_logFile);
		fflush(g_logFile); // keep the file complete if the process crashes
	}

#ifdef _WIN32
	OutputDebugStringA(line.c_str());
#endif

	fputs(line.c_str(), stdout);
	fflush(stdout);

	if (g_queueForConsole)
	{
		g_consoleQueue.emplace_back(level, std::move(text));
	}
}

void Log_Printf(LogLevel level, const char* fmt, ...)
{
	char buffer[2048];
	va_list args;
	va_start(args, fmt);
	vsnprintf(buffer, sizeof(buffer), fmt, args);
	va_end(args);
	Log_Write(level, buffer);
}

void Log_AttachConsole(Console* console)
{
	{
		std::lock_guard<std::mutex> lock(g_logMutex);
		g_logConsole = console;
		g_queueForConsole = true;
	}
	Log_FlushToConsole();
}

void Log_DetachConsole()
{
	std::lock_guard<std::mutex> lock(g_logMutex);
	g_logConsole = nullptr;
	g_queueForConsole = false;
	g_consoleQueue.clear();
}

void Log_FlushToConsole()
{
	std::vector<std::pair<LogLevel, std::string>> pending;
	Console* console = nullptr;
	{
		std::lock_guard<std::mutex> lock(g_logMutex);
		console = g_logConsole;
		if (!console)
		{
			return;
		}
		pending.swap(g_consoleQueue);
	}

	// Outside the lock: the console must be free to log again while handling entries.
	for (const auto& [level, text] : pending)
	{
		DeliverToConsole(*console, level, text);
	}
}

void Log_Shutdown()
{
	std::lock_guard<std::mutex> lock(g_logMutex);
	g_logConsole = nullptr;
	g_queueForConsole = false;
	g_consoleQueue.clear();
	if (g_logFile)
	{
		fclose(g_logFile);
		g_logFile = nullptr;
	}
	// Late messages must not reopen (and truncate) the file of this run.
	g_logFileDisabled = true;
}
