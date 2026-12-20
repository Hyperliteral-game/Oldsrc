#pragma once

#include <deque>
#include <functional>
#include <map>
#include <string>
#include <vector>

class Input;
struct Cvar;

class Console
{
public:
	using CommandCallback = std::function<void(const std::vector<std::string>& args)>;

	Console() = default;
	~Console() = default;

	// Call once after initializing Input and ImGui
	void Init(Input* input);

	// Call once per frame after Input::BeginFrame() + glfwPollEvents()
	void Update(float deltaTime);

	// Call inside your ImGui frame (between ImGui::NewFrame() and ImGui::Render())
	void Render();

	// Register a command (e.g., "help", "clear", "echo"); the description shows up in cmdlist
	void RegisterCommand(const std::string& name, CommandCallback callback, const std::string& description = "");

	// Whether a command of that name exists (case-insensitive)
	bool HasCommand(const std::string& name) const;

	// Command buffer: text is split into commands on newlines and ';' (outside quotes), and
	// "//" starts a comment. AddText queues at the end, ExecuteBuffer runs what is queued.
	// Update() runs the buffer every frame, so queued text runs at the latest on the next frame.
	// "wait [frames]" pauses the buffer for that many frames (default 1), as in GoldSrc, so
	// scripts can let the game run between commands (e.g. +wait 60 +screenshot +quit).
	void AddText(const std::string& text);
	void ExecuteBuffer();

	// Queues "exec config.cfg" and "exec autoexec.cfg" (each only if present) and runs them
	void RunStartupConfigs();

	// Saves binds and archived cvars to config.cfg so they come back on the next start
	bool WriteConfig();

	// Append messages to the output log
	// These go through the engine logger, so they also reach oldsrc.log and the debugger.
	void Log(const std::string& message);
	void LogWarning(const std::string& message);
	void LogError(const std::string& message);
	void ClearLog();

	// Called by the engine logger only; level 0 = info, 1 = warning, 2 = error
	void AppendEntry(const std::string& text, int level);

	bool IsOpen() const { return m_isOpen; }
	void SetOpen(bool open);

	// Splits on whitespace; "double quoted text" is one argument (quotes removed).
	// outQuoted, if given, receives for each token whether it was written in quotes.
	static std::vector<std::string> Tokenize(const std::string& input, std::vector<bool>* outQuoted = nullptr);

	// Puts quotes around an argument that the command buffer would otherwise split or cut
	// (empty, whitespace, ';' or "//"), for rebuilding a command line from Tokenize's output
	static std::string QuoteArgument(const std::string& argument);

private:
	struct LogEntry
	{
		std::string text;
		int level; // 0 = info, 1 = warning, 2 = error
	};

	// Typed input: echoed, added to history, then run through the command buffer. It also ends
	// a pending "wait", so a mistyped "wait 100000" cannot lock the console.
	void ExecuteCommand(const std::string& rawInput);
	// Runs one already split command line
	void ExecuteLine(const std::string& line);
	// Queues a cfg file's contents in front of the rest of the buffer, like GoldSrc's exec
	bool ExecFile(const std::string& path);
	void CompleteInput(struct ImGuiInputTextCallbackData* data);
	void RegisterBindCommands();
	// Drops the oldest entries beyond con_maxlines
	void TrimLog();
	// Runs bound commands for keys pressed this frame; call while input is not blocked
	void ProcessBinds(bool gameplayBlocked);
	bool IsBindKeyPressed(int key) const;
	bool IsBindKeyReleased(int key) const;
	// Handles "name" (print) and "name value" (set) for cvars; false if no cvar has that name
	bool HandleCvarCommand(const std::vector<std::string>& tokens);

	static int InputCallbackStub(struct ImGuiInputTextCallbackData* data);
	int OnInputCallback(struct ImGuiInputTextCallbackData* data);

private:
	Input* m_input = nullptr;

	bool m_isOpen = false;
	bool m_requestFocusInput = false;
	bool m_restoreCursorOnClose = false;

	float m_slideProgress = 0.0f; // 0.0 = hidden above top, 1.0 = fully slid down
	float m_slideSpeed = 10.0f;

	char m_inputBuffer[512] = { 0 };
	std::vector<std::string> m_history;
	int m_historyIndex = -1; // -1 means not browsing history

	std::string m_commandBuffer;
	int m_waitFrames = 0;
	int m_execDepth = 0; // exec'd files whose commands are still in the buffer
	bool m_reportedBufferOverflow = false;

	// Key code (see KeyNames.h) -> command text
	std::map<int, std::string> m_binds;
	// Keys whose "+command" ran: key -> "-command" to run on release
	std::map<int, std::string> m_pendingReleases;

	// Ring buffer: a long session or a spammy loop must not grow memory and slow the
	// output view forever, so the oldest lines are dropped past con_maxlines
	std::deque<LogEntry> m_logs;
	const Cvar* m_maxLines = nullptr;
	bool m_autoScroll = true;
	bool m_scrollToBottom = false;

	struct CommandEntry
	{
		CommandCallback callback;
		std::string description;
	};
	// Sorted, so help/cmdlist print in name order
	std::map<std::string, CommandEntry> m_commands;
};