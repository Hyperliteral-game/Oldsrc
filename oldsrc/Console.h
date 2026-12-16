#pragma once

#include <functional>
#include <map>
#include <string>
#include <vector>

class Input;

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

	// Forward from glfwSetCharCallback before ImGui_ImplGlfw_CharCallback
	// Returns true if the character was consumed
	bool OnChar(unsigned int codepoint);

	// Register a command (e.g., "help", "clear", "echo"); the description shows up in cmdlist
	void RegisterCommand(const std::string& name, CommandCallback callback, const std::string& description = "");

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

private:
	struct LogEntry
	{
		std::string text;
		int level; // 0 = info, 1 = warning, 2 = error
	};

	void ExecuteCommand(const std::string& rawInput);
	static std::vector<std::string> Tokenize(const std::string& input);
	// Handles "name" (print) and "name value" (set) for cvars; false if no cvar has that name
	bool HandleCvarCommand(const std::vector<std::string>& tokens);

	static int InputCallbackStub(struct ImGuiInputTextCallbackData* data);
	int OnInputCallback(struct ImGuiInputTextCallbackData* data);

private:
	Input* m_input = nullptr;

	bool m_isOpen = false;
	bool m_requestFocusInput = false;
	bool m_ignoreNextTildeChar = false;
	bool m_restoreCursorOnClose = false;
	bool m_clearedAfterOpenFrames = false;
	int m_framesSinceOpen = 0;

	float m_slideProgress = 0.0f; // 0.0 = hidden above top, 1.0 = fully slid down
	float m_slideSpeed = 10.0f;

	char m_inputBuffer[512] = { 0 };
	std::vector<std::string> m_history;
	int m_historyIndex = -1; // -1 means not browsing history

	std::vector<LogEntry> m_logs;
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