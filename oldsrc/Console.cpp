#include "Console.h"
#include "Cvar.h"
#include "Input.h"
#include "Log.h"

#include "imgui.h"
#include <GLFW/glfw3.h>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <sstream>

void Console::Init(Input* input)
{
	m_input = input;

	RegisterCommand("help", [this](const std::vector<std::string>&)
		{
			Log("Available commands (cmdlist / cvarlist for details):");
			for (const auto& [name, _] : m_commands)
			{
				Log("  " + name);
			}
		}, "List commands");

	RegisterCommand("clear", [this](const std::vector<std::string>&)
		{
			ClearLog();
		}, "Clear the console output");

	RegisterCommand("echo", [this](const std::vector<std::string>& args)
		{
			if (args.size() <= 1)
			{
				Log("");
				return;
			}
			std::string combined;
			for (size_t i = 1; i < args.size(); ++i)
			{
				if (i > 1) combined += " ";
				combined += args[i];
			}
			Log(combined);
		}, "Print the arguments");

	// Both take an optional prefix filter, like "cvarlist r_"
	RegisterCommand("cmdlist", [this](const std::vector<std::string>& args)
		{
			const std::string prefix = args.size() > 1 ? args[1] : "";
			int count = 0;
			for (const auto& [name, entry] : m_commands)
			{
				if (name.compare(0, prefix.size(), prefix) != 0)
					continue;
				Log(entry.description.empty() ? "  " + name : "  " + name + " - " + entry.description);
				++count;
			}
			Log(std::to_string(count) + " commands");
		}, "List commands with descriptions: cmdlist [prefix]");

	RegisterCommand("cvarlist", [this](const std::vector<std::string>& args)
		{
			const std::string prefix = args.size() > 1 ? args[1] : "";
			int count = 0;
			Cvar_ForEach([&](const Cvar& cvar)
				{
					if (cvar.name.compare(0, prefix.size(), prefix) != 0)
						return;
					std::string flags;
					flags += (cvar.flags & CVAR_ARCHIVE) ? 'A' : ' ';
					flags += (cvar.flags & CVAR_CHEAT) ? 'C' : ' ';
					flags += (cvar.flags & CVAR_READONLY) ? 'R' : ' ';
					Log("  " + flags + " " + cvar.name + " \"" + cvar.value + "\" - " + cvar.description);
					++count;
				});
			Log(std::to_string(count) + " cvars (A = saved to config.cfg, C = cheat, R = read-only)");
		}, "List cvars with values: cvarlist [prefix]");

	Cvar_Register("sv_cheats", "0", CVAR_NONE, "Allow changing cheat-protected cvars");

	Log("Developer console initialized. Press ~ to toggle.");
}

void Console::Update(float deltaTime)
{
	if (m_input)
	{
		// Temporarily allow reading the console toggle/close keys even when gameplay input is blocked
		const bool wasBlocked = m_input->IsInputBlocked();
		m_input->SetInputBlocked(false);

		if (m_input->IsKeyPressed(GLFW_KEY_GRAVE_ACCENT))
		{
			SetOpen(!m_isOpen);
			if (m_isOpen)
			{
				m_ignoreNextTildeChar = true;
			}
		}
		else if (m_isOpen && m_input->IsKeyPressed(GLFW_KEY_ESCAPE))
		{
			SetOpen(false);
		}

		// Keep gameplay input blocked while the console is open
		m_input->SetInputBlocked(wasBlocked || m_isOpen);
	}

	if (m_isOpen)
	{
		++m_framesSinceOpen;

		if (m_framesSinceOpen >= 5 && !m_clearedAfterOpenFrames)
		{
			m_inputBuffer[0] = '\0';
			m_historyIndex = -1;
			m_clearedAfterOpenFrames = true;
		}
	}

	const float target = m_isOpen ? 1.0f : 0.0f;
	if (m_slideProgress != target)
	{
		const float step = m_slideSpeed * std::max(0.0f, deltaTime);
		if (m_slideProgress < target)
			m_slideProgress = std::min(target, m_slideProgress + step);
		else
			m_slideProgress = std::max(target, m_slideProgress - step);
	}
}

bool Console::OnChar(unsigned int codepoint)
{
	const bool isConsoleTriggerChar = (codepoint == '`' || codepoint == '~' || codepoint == '^');
	if (!isConsoleTriggerChar)
	{
		return false;
	}

	const bool inputIsEmpty = (m_inputBuffer[0] == '\0');
	const bool withinOpenGraceFrames = m_isOpen && (m_framesSinceOpen <= 5);

	if (m_ignoreNextTildeChar || withinOpenGraceFrames || inputIsEmpty)
	{
		m_ignoreNextTildeChar = false;
		return true;
	}

	return false;
}

void Console::SetOpen(bool open)
{
	if (m_isOpen == open)
		return;

	m_isOpen = open;

	if (m_isOpen)
	{
		m_framesSinceOpen = 0;
		m_clearedAfterOpenFrames = false;
		m_requestFocusInput = true;
		m_scrollToBottom = true;

		// Release captured camera cursor so you can interact with the console
		if (m_input && m_input->IsCursorCaptured())
		{
			m_restoreCursorOnClose = true;
			m_input->SetCursorCaptured(false);
		}
	}
	else
	{
		m_framesSinceOpen = 0;
		m_clearedAfterOpenFrames = false;
		m_ignoreNextTildeChar = false;

		if (m_input && m_restoreCursorOnClose)
		{
			m_restoreCursorOnClose = false;
			m_input->SetCursorCaptured(true);
		}
	}
}

void Console::RegisterCommand(const std::string& name, CommandCallback callback, const std::string& description)
{
	std::string lower = name;
	std::transform(lower.begin(), lower.end(), lower.begin(),
		[](unsigned char c) { return static_cast<char>(std::tolower(c)); });
	m_commands[lower] = { std::move(callback), description };
}

void Console::Log(const std::string& message)
{
	Log_Write(LogLevel::Info, message.c_str());
}

void Console::LogWarning(const std::string& message)
{
	Log_Write(LogLevel::Warning, message.c_str());
}

void Console::LogError(const std::string& message)
{
	Log_Write(LogLevel::Error, message.c_str());
}

void Console::AppendEntry(const std::string& text, int level)
{
	if (level == 1)
		m_logs.push_back({ "[WARN] " + text, 1 });
	else if (level == 2)
		m_logs.push_back({ "[ERR]  " + text, 2 });
	else
		m_logs.push_back({ text, 0 });
	if (m_autoScroll) m_scrollToBottom = true;
}

void Console::ClearLog()
{
	m_logs.clear();
}

void Console::Render()
{
	// Skip rendering once completely slid out of view
	if (m_slideProgress <= 0.001f && !m_isOpen)
		return;

	const ImGuiViewport* viewport = ImGui::GetMainViewport();
	const float consoleHeight = std::max(180.0f, viewport->WorkSize.y * 0.42f);
	const float hiddenY = viewport->WorkPos.y - consoleHeight;
	const float shownY = viewport->WorkPos.y;
	const float currentY = hiddenY + (shownY - hiddenY) * m_slideProgress;

	ImGui::SetNextWindowPos(ImVec2(viewport->WorkPos.x, currentY), ImGuiCond_Always);
	ImGui::SetNextWindowSize(ImVec2(viewport->WorkSize.x, consoleHeight), ImGuiCond_Always);

	ImGuiWindowFlags flags =
		ImGuiWindowFlags_NoTitleBar |
		ImGuiWindowFlags_NoResize |
		ImGuiWindowFlags_NoMove |
		ImGuiWindowFlags_NoCollapse |
		ImGuiWindowFlags_NoSavedSettings;

	ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
	ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.08f, 0.09f, 0.11f, 0.94f));

	if (ImGui::Begin("##DevConsole", nullptr, flags))
	{
		const float styleSpacing = ImGui::GetStyle().ItemSpacing.y;
		const float inputBarHeight = ImGui::GetFrameHeightWithSpacing();
		const float logRegionHeight = std::max(40.0f, ImGui::GetContentRegionAvail().y - inputBarHeight - styleSpacing);

		// Top bar: scrollable output area
		ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.05f, 0.055f, 0.07f, 0.95f));
		if (ImGui::BeginChild("##ConsoleOutput", ImVec2(0.0f, logRegionHeight), true,
			ImGuiWindowFlags_HorizontalScrollbar))
		{
			for (const auto& entry : m_logs)
			{
				ImVec4 color(0.88f, 0.90f, 0.93f, 1.0f);
				if (entry.level == 1)
					color = ImVec4(0.95f, 0.76f, 0.25f, 1.0f);
				else if (entry.level == 2)
					color = ImVec4(0.95f, 0.35f, 0.35f, 1.0f);

				ImGui::PushStyleColor(ImGuiCol_Text, color);
				ImGui::TextUnformatted(entry.text.c_str());
				ImGui::PopStyleColor();
			}

			if (m_scrollToBottom && m_autoScroll)
			{
				ImGui::SetScrollHereY(1.0f);
				m_scrollToBottom = false;
			}
		}
		ImGui::EndChild();
		ImGui::PopStyleColor();

		// Bottom bar: compact command input line
		ImGuiInputTextFlags inputFlags =
			ImGuiInputTextFlags_EnterReturnsTrue |
			ImGuiInputTextFlags_CallbackHistory;

		if (m_requestFocusInput && m_isOpen)
		{
			ImGui::SetKeyboardFocusHere();
			m_requestFocusInput = false;
		}

		ImGui::PushItemWidth(-1.0f);
		bool submitted = ImGui::InputText(
			"##ConsoleInput",
			m_inputBuffer,
			sizeof(m_inputBuffer),
			inputFlags,
			&Console::InputCallbackStub,
			this);
		ImGui::PopItemWidth();

		if (submitted)
		{
			std::string cmd(m_inputBuffer);
			m_inputBuffer[0] = '\0';
			m_historyIndex = -1;

			if (!cmd.empty())
			{
				ExecuteCommand(cmd);
			}

			// Keep focus in the input box after pressing Enter
			ImGui::SetKeyboardFocusHere(-1);
		}
	}
	ImGui::End();

	ImGui::PopStyleColor();
	ImGui::PopStyleVar();
}

void Console::ExecuteCommand(const std::string& rawInput)
{
	Log("> " + rawInput);

	if (m_history.empty() || m_history.back() != rawInput)
	{
		m_history.push_back(rawInput);
	}

	std::vector<std::string> tokens = Tokenize(rawInput);
	if (tokens.empty())
		return;

	std::string cmdName = tokens[0];
	std::transform(cmdName.begin(), cmdName.end(), cmdName.begin(),
		[](unsigned char c) { return static_cast<char>(std::tolower(c)); });

	auto it = m_commands.find(cmdName);
	if (it != m_commands.end())
	{
		it->second.callback(tokens);
	}
	else if (!HandleCvarCommand(tokens))
	{
		LogError("Unknown command: '" + tokens[0] + "' (type 'help' for commands)");
	}
}

bool Console::HandleCvarCommand(const std::vector<std::string>& tokens)
{
	Cvar* cvar = Cvar_Find(tokens[0].c_str());
	if (!cvar)
		return false;

	if (tokens.size() == 1)
	{
		Log("\"" + cvar->name + "\" is \"" + cvar->value + "\" (default \"" + cvar->defaultValue + "\")");
		if (!cvar->description.empty())
			Log("  " + cvar->description);
		return true;
	}

	// Extra tokens are joined so unquoted values with spaces still work: name some value
	std::string value = tokens[1];
	for (size_t i = 2; i < tokens.size(); ++i)
		value += " " + tokens[i];
	Cvar_Set(*cvar, value.c_str(), true);
	return true;
}

std::vector<std::string> Console::Tokenize(const std::string& input)
{
	std::vector<std::string> tokens;
	std::istringstream iss(input);
	std::string token;
	while (iss >> token)
	{
		tokens.push_back(token);
	}
	return tokens;
}

int Console::InputCallbackStub(ImGuiInputTextCallbackData* data)
{
	Console* console = static_cast<Console*>(data->UserData);
	return console ? console->OnInputCallback(data) : 0;
}

int Console::OnInputCallback(ImGuiInputTextCallbackData* data)
{
	if (data->EventFlag != ImGuiInputTextFlags_CallbackHistory || m_history.empty())
		return 0;

	const int prevIndex = m_historyIndex;

	if (data->EventKey == ImGuiKey_UpArrow)
	{
		if (m_historyIndex == -1)
			m_historyIndex = static_cast<int>(m_history.size()) - 1;
		else if (m_historyIndex > 0)
			m_historyIndex--;
	}
	else if (data->EventKey == ImGuiKey_DownArrow)
	{
		if (m_historyIndex != -1)
		{
			if (m_historyIndex + 1 < static_cast<int>(m_history.size()))
				m_historyIndex++;
			else
				m_historyIndex = -1;
		}
	}

	if (prevIndex != m_historyIndex)
	{
		const std::string replacement = (m_historyIndex >= 0) ? m_history[m_historyIndex] : "";
		data->DeleteChars(0, data->BufTextLen);
		data->InsertChars(0, replacement.c_str());
	}

	return 0;
}