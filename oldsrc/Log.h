#pragma once

class Console;

// Engine-wide logger. Every message goes to oldsrc.log, the debugger output, stdout
// (the AllocConsole window) and the in-game Console. Safe to call from any thread.
enum class LogLevel
{
	Info,
	Warning,
	Error,
};

void Log_Write(LogLevel level, const char* message);
void Log_Printf(LogLevel level, const char* fmt, ...);

// Messages logged before a console is attached are kept and replayed into it,
// so early startup messages are visible in the in-game console too.
void Log_AttachConsole(Console* console);
void Log_DetachConsole();

// Hands queued messages to the attached console. Call on the main thread once per
// frame: Console is not thread-safe, so other threads only ever touch the queue.
void Log_FlushToConsole();

void Log_Shutdown();
