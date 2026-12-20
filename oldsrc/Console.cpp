#include "Console.h"
#include "Cvar.h"
#include "FileSystem.h"
#include "Input.h"
#include "KeyNames.h"
#include "Log.h"

#include "imgui.h"
#include <GLFW/glfw3.h>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <iterator>

namespace
{
	// Queued after the contents of an exec'd file; reaching it means that file is done. It
	// starts with a control character, so no typed or cfg command can look like it.
	const char* const kExecEndMarker = "\x01" "exec_end";
	// A cfg that execs itself stops here instead of growing the buffer forever
	constexpr int kMaxExecDepth = 32;

	// The command a key release runs: "-x" for every "+x" in the bind, so "+attack; +jump"
	// releases as "-attack; -jump". Other commands in the bind only run on press. Empty if the
	// bind has no "+" command.
	std::string MakeReleaseCommand(const std::string& command)
	{
		std::string release;
		size_t start = 0;
		bool inQuotes = false;
		for (size_t i = 0; i <= command.size(); ++i)
		{
			if (i < command.size() && command[i] == '"')
				inQuotes = !inQuotes;
			if (i < command.size() && (inQuotes || command[i] != ';'))
				continue;

			size_t first = start;
			while (first < i && std::isspace(static_cast<unsigned char>(command[first])))
				++first;
			if (first < i && command[first] == '+')
			{
				if (!release.empty())
					release += "; ";
				release += "-" + command.substr(first + 1, i - first - 1);
			}
			start = i + 1;
		}
		return release;
	}
}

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
	m_maxLines = Cvar_Register("con_maxlines", "2048", CVAR_ARCHIVE,
		"Lines kept in the console output, older ones are dropped (min 16)",
		[this](Cvar&) { TrimLog(); });

	RegisterCommand("exec", [this](const std::vector<std::string>& args)
		{
			if (args.size() < 2)
			{
				Log("Usage: exec <file.cfg>");
				return;
			}
			ExecFile(args[1]);
		}, "Run the commands in a cfg file: exec <file.cfg>");

	RegisterCommand("wait", [this](const std::vector<std::string>& args)
		{
			m_waitFrames = std::max(1, args.size() > 1 ? std::atoi(args[1].c_str()) : 1);
		}, "Pause the command buffer: wait [frames] (default 1)");

	RegisterBindCommands();

	RegisterCommand("host_writeconfig", [this](const std::vector<std::string>&)
		{
			if (WriteConfig())
				Log("Wrote config.cfg");
		}, "Save binds and archived cvars to config.cfg (also done on quit)");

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
		}
		else if (m_isOpen && m_input->IsKeyPressed(GLFW_KEY_ESCAPE))
		{
			SetOpen(false);
		}

		ProcessBinds(wasBlocked);

		// Keep gameplay input blocked while the console is open
		m_input->SetInputBlocked(wasBlocked || m_isOpen);
	}

	if (m_waitFrames > 0)
		--m_waitFrames;
	ExecuteBuffer();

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

void Console::SetOpen(bool open)
{
	if (m_isOpen == open)
		return;

	m_isOpen = open;

	if (m_isOpen)
	{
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

bool Console::HasCommand(const std::string& name) const
{
	std::string lower = name;
	std::transform(lower.begin(), lower.end(), lower.begin(),
		[](unsigned char c) { return static_cast<char>(std::tolower(c)); });
	return m_commands.find(lower) != m_commands.end();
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
	TrimLog();
	if (m_autoScroll) m_scrollToBottom = true;
}

void Console::TrimLog()
{
	const size_t maxLines = static_cast<size_t>(std::max(16, m_maxLines ? m_maxLines->intValue : 2048));
	while (m_logs.size() > maxLines)
	{
		m_logs.pop_front();
	}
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
			ImGuiInputTextFlags_CallbackHistory |
			ImGuiInputTextFlags_CallbackCompletion;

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

	// Typing is the way out of a long "wait N": otherwise this command, and every bind, would
	// sit behind it with no sign of why
	if (m_waitFrames > 0)
	{
		LogWarning("Ended a pending wait (" + std::to_string(m_waitFrames) + " frames left)");
		m_waitFrames = 0;
	}

	AddText(rawInput);
	ExecuteBuffer();
}

void Console::AddText(const std::string& text)
{
	m_commandBuffer += text;
	m_commandBuffer += '\n';
}

void Console::ExecuteBuffer()
{
	// Self-exec is stopped by kMaxExecDepth, but a cfg can still queue a huge number of commands
	// (one that execs itself twice doubles at every level). Running at most this many per frame
	// keeps the frame from hanging; the rest, including commands queued after it such as
	// command line "+quit", runs on the next frames instead of being thrown away.
	constexpr int kMaxCommandsPerRun = 10000;
	int executed = 0;

	while (!m_commandBuffer.empty() && m_waitFrames == 0)
	{
		if (++executed > kMaxCommandsPerRun)
		{
			if (!m_reportedBufferOverflow)
			{
				LogWarning("More than " + std::to_string(kMaxCommandsPerRun) + " commands queued, running the rest over the next frames");
				m_reportedBufferOverflow = true;
			}
			return;
		}

		// Find the end of the first command: newline, or ';' / "//" outside quotes
		size_t commandEnd = m_commandBuffer.size();
		size_t resume = m_commandBuffer.size();
		bool inQuotes = false;
		for (size_t i = 0; i < m_commandBuffer.size(); ++i)
		{
			const char c = m_commandBuffer[i];
			if (c == '\n')
			{
				commandEnd = i;
				resume = i + 1;
				break;
			}
			if (c == '"')
			{
				inQuotes = !inQuotes;
				continue;
			}
			if (inQuotes)
				continue;
			if (c == ';')
			{
				commandEnd = i;
				resume = i + 1;
				break;
			}
			if (c == '/' && i + 1 < m_commandBuffer.size() && m_commandBuffer[i + 1] == '/')
			{
				commandEnd = i;
				const size_t newline = m_commandBuffer.find('\n', i);
				resume = (newline == std::string::npos) ? m_commandBuffer.size() : newline + 1;
				break;
			}
		}

		// Remove it before running it, so an exec can insert its file at the front
		const std::string line = m_commandBuffer.substr(0, commandEnd);
		m_commandBuffer.erase(0, resume);
		if (line == kExecEndMarker)
		{
			if (m_execDepth > 0)
				--m_execDepth;
			continue;
		}
		ExecuteLine(line);
	}
	m_reportedBufferOverflow = false;
}

bool Console::ExecFile(const std::string& path)
{
	if (m_execDepth >= kMaxExecDepth)
	{
		LogError("Couldn't exec " + path + ": more than " + std::to_string(kMaxExecDepth) + " nested execs (a cfg exec'ing itself?)");
		return false;
	}

	// Through the file system, so a mod's cfg files override the base game's
	std::vector<uint8_t> data;
	if (!FS_ReadFile(path.c_str(), data))
	{
		LogError("Couldn't exec " + path);
		return false;
	}

	// Editors that save "UTF-8 with BOM" put EF BB BF in front of the first command
	size_t start = 0;
	if (data.size() >= 3 && data[0] == 0xEF && data[1] == 0xBB && data[2] == 0xBF)
		start = 3;
	std::string contents(data.begin() + start, data.end());
	Log("Executing " + path);
	m_commandBuffer.insert(0, contents + "\n" + kExecEndMarker + "\n");
	++m_execDepth;
	return true;
}

void Console::RunStartupConfigs()
{
	// config.cfg is what the engine saved on the last quit; autoexec.cfg is the player's own
	// file and runs second so it can override it. Neither has to exist.
	for (const char* name : { "config.cfg", "autoexec.cfg" })
	{
		if (FS_Exists(name))
		{
			AddText(std::string("exec ") + name);
		}
	}
	ExecuteBuffer();

	// The default movement keys, as GoldSrc's default.cfg binds them. Only when no key moves the
	// camera at all: that is the first start, or a config.cfg saved by a build that had no
	// movement commands yet (it starts with unbindall). A player who rebound some of them keeps
	// their choice, and a default key already in use for something else is left alone.
	static const char* const kDefaultBinds[][2] =
	{
		{ "w", "+forward" }, { "s", "+back" }, { "a", "+moveleft" }, { "d", "+moveright" },
		{ "space", "+jump" }, { "ctrl", "+duck" }, { "shift", "+speed" },
	};
	const bool anyMovementBound = std::any_of(m_binds.begin(), m_binds.end(), [](const auto& bind)
		{
			return std::any_of(std::begin(kDefaultBinds), std::end(kDefaultBinds),
				[&bind](const char* const (&entry)[2]) { return bind.second == entry[1]; });
		});
	if (!anyMovementBound)
	{
		for (const auto& [keyName, command] : kDefaultBinds)
		{
			const int key = KeyNames_FromName(keyName);
			if (key >= 0 && m_binds.find(key) == m_binds.end())
			{
				m_binds[key] = command;
			}
		}
	}

	// Builds without player movement bound Space and Ctrl to flying up and down. Those keys now
	// jump and crouch (which still fly up and down in noclip), and Shift walks; a config saved by
	// such a build gets them too, unless the player bound those keys to something else.
	static const char* const kMovedDefaults[][3] =
	{
		{ "space", "+moveup", "+jump" }, { "ctrl", "+movedown", "+duck" }, { "shift", "", "+speed" },
	};
	for (const auto& [keyName, oldCommand, command] : kMovedDefaults)
	{
		const char* newCommand = command;
		const bool bound = std::any_of(m_binds.begin(), m_binds.end(), [newCommand](const auto& bind) { return bind.second == newCommand; });
		const int key = KeyNames_FromName(keyName);
		if (bound || key < 0)
		{
			continue;
		}
		const auto existing = m_binds.find(key);
		if (existing == m_binds.end())
		{
			m_binds[key] = command;
		}
		else if (existing->second == oldCommand)
		{
			existing->second = command;
		}
	}

	// The weapon keys: fire on the left mouse button, secondary fire on the right, reload on R, use on E,
	// weapon slots on the number keys. Each default only goes in when nothing is bound to its
	// command yet and its key is free, so a player's own choices stay.
	static const char* const kWeaponDefaults[][2] =
	{
		{ "mouse1", "+attack" }, { "mouse2", "+attack2" }, { "r", "+reload" }, { "e", "+use" },
		{ "1", "slot1" }, { "2", "slot2" }, { "3", "slot3" }, { "4", "slot4" }, { "5", "slot5" }, { "q", "lastinv" },
	};
	for (const auto& [keyName, command] : kWeaponDefaults)
	{
		const std::string wanted = command;
		const bool bound = std::any_of(m_binds.begin(), m_binds.end(), [&wanted](const auto& bind) { return bind.second == wanted; });
		const int key = KeyNames_FromName(keyName);
		if (!bound && key >= 0 && m_binds.find(key) == m_binds.end())
		{
			m_binds[key] = command;
		}
	}
}

bool Console::WriteConfig()
{
	// Written to the game folder (the mod's with -game), where it is found first on the next start
	FILE* file = FS_Open("config.cfg", "w");
	if (!file)
	{
		LogError("Couldn't write config.cfg");
		return false;
	}

	fputs("// Written by the engine on quit, changes here are overwritten. Use autoexec.cfg for your own settings.\n", file);
	// unbindall first so a key unbound in this session stays unbound after a restart
	fputs("unbindall\n", file);
	for (const auto& [key, command] : m_binds)
	{
		// Quotes cannot nest, so a command that holds quoted arguments is written unquoted; bind
		// joins its tokens back up with the same quotes. (Such a command must not also contain
		// a ';' outside its quotes: that has no written form a cfg line can carry.)
		const bool hasQuotes = command.find('"') != std::string::npos;
		fprintf(file, hasQuotes ? "bind \"%s\" %s\n" : "bind \"%s\" \"%s\"\n", KeyNames_ToName(key).c_str(), command.c_str());
	}
	Cvar_WriteArchived(file);
	fclose(file);
	return true;
}

void Console::RegisterBindCommands()
{
	RegisterCommand("bind", [this](const std::vector<std::string>& args)
		{
			if (args.size() < 2)
			{
				Log("Usage: bind <key> [command]");
				return;
			}
			const int key = KeyNames_FromName(args[1]);
			if (key < 0)
			{
				LogError("Unknown key name: " + args[1]);
				return;
			}
			if (key == GLFW_KEY_ESCAPE)
			{
				LogError("ESCAPE is reserved (closes the console)");
				return;
			}
			if (args.size() == 2)
			{
				auto it = m_binds.find(key);
				Log(it != m_binds.end() ? "\"" + KeyNames_ToName(key) + "\" = \"" + it->second + "\""
					: "\"" + KeyNames_ToName(key) + "\" is not bound");
				return;
			}
			// bind k "a; b" arrives as one token and is stored as is; bind k echo "a b" arrives
			// as several, joined back up with the quotes they need so it still runs as typed
			std::string command = args[2];
			if (args.size() > 3)
			{
				command = QuoteArgument(args[2]);
				for (size_t i = 3; i < args.size(); ++i)
					command += " " + QuoteArgument(args[i]);
			}
			m_binds[key] = command;
		}, "Bind a key to a command: bind <key> <command>");

	RegisterCommand("unbind", [this](const std::vector<std::string>& args)
		{
			if (args.size() < 2)
			{
				Log("Usage: unbind <key>");
				return;
			}
			const int key = KeyNames_FromName(args[1]);
			if (key < 0)
			{
				LogError("Unknown key name: " + args[1]);
				return;
			}
			m_binds.erase(key);
		}, "Remove a key binding: unbind <key>");

	RegisterCommand("unbindall", [this](const std::vector<std::string>&)
		{
			m_binds.clear();
		}, "Remove every key binding");

	RegisterCommand("bindlist", [this](const std::vector<std::string>&)
		{
			for (const auto& [key, command] : m_binds)
			{
				Log("  " + KeyNames_ToName(key) + " \"" + command + "\"");
			}
			Log(std::to_string(m_binds.size()) + " bindings");
		}, "List key bindings");
}

bool Console::IsBindKeyPressed(int key) const
{
	if (key < kBindKeyMouseFirst)
		return m_input->IsKeyPressed(key);
	if (key < kBindKeyWheelUp)
		return m_input->IsMousePressed(key - kBindKeyMouseFirst);
	if (key == kBindKeyWheelUp)
		return m_input->GetScrollY() > 0.0;
	return m_input->GetScrollY() < 0.0;
}

bool Console::IsBindKeyReleased(int key) const
{
	if (key < kBindKeyMouseFirst)
		return m_input->IsKeyReleased(key);
	if (key < kBindKeyWheelUp)
		return m_input->IsMouseReleased(key - kBindKeyMouseFirst);
	// A wheel step has no hold time: it is released in the frame it happens
	return IsBindKeyPressed(key);
}

void Console::ProcessBinds(bool gameplayBlocked)
{
	// Releases first, and even while the console is open: a "+command" started before the
	// console opened still has to be stopped when its key comes up.
	for (auto it = m_pendingReleases.begin(); it != m_pendingReleases.end();)
	{
		if (IsBindKeyReleased(it->first))
		{
			AddText(it->second);
			it = m_pendingReleases.erase(it);
		}
		else
		{
			++it;
		}
	}

	if (m_isOpen || gameplayBlocked)
		return;

	for (const auto& [key, command] : m_binds)
	{
		if (!IsBindKeyPressed(key))
			continue;

		AddText(command);
		const std::string release = MakeReleaseCommand(command);
		if (!release.empty())
		{
			if (key >= kBindKeyWheelUp)
				AddText(release);
			else
				m_pendingReleases[key] = release;
		}
	}
}

void Console::ExecuteLine(const std::string& line)
{
	std::vector<std::string> tokens = Tokenize(line);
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

std::vector<std::string> Console::Tokenize(const std::string& input, std::vector<bool>* outQuoted)
{
	std::vector<std::string> tokens;
	if (outQuoted)
		outQuoted->clear();
	const size_t size = input.size();
	size_t i = 0;
	while (i < size)
	{
		while (i < size && std::isspace(static_cast<unsigned char>(input[i])))
			++i;
		if (i >= size)
			break;

		if (input[i] == '"')
		{
			// An unterminated quote runs to the end of the line
			size_t close = input.find('"', i + 1);
			if (close == std::string::npos)
				close = size;
			tokens.push_back(input.substr(i + 1, close - i - 1));
			i = close + 1;
			if (outQuoted)
				outQuoted->push_back(true);
		}
		else
		{
			const size_t start = i;
			while (i < size && !std::isspace(static_cast<unsigned char>(input[i])) && input[i] != '"')
				++i;
			tokens.push_back(input.substr(start, i - start));
			if (outQuoted)
				outQuoted->push_back(false);
		}
	}
	return tokens;
}

std::string Console::QuoteArgument(const std::string& argument)
{
	const bool needsQuotes = argument.empty() || argument.find_first_of(" \t;") != std::string::npos ||
		argument.find("//") != std::string::npos;
	return needsQuotes ? "\"" + argument + "\"" : argument;
}

int Console::InputCallbackStub(ImGuiInputTextCallbackData* data)
{
	Console* console = static_cast<Console*>(data->UserData);
	return console ? console->OnInputCallback(data) : 0;
}

void Console::CompleteInput(ImGuiInputTextCallbackData* data)
{
	// The word under the cursor
	const char* buffer = data->Buf;
	const int cursor = data->CursorPos;
	int wordStart = cursor;
	while (wordStart > 0 && buffer[wordStart - 1] != ' ' && buffer[wordStart - 1] != '\t' && buffer[wordStart - 1] != ';')
		--wordStart;
	// A unique match replaces the rest of the word after the cursor too, or "fps_m|ax" would
	// become "fps_max ax"; a partial completion leaves it, so nothing typed is lost
	int wordEnd = cursor;
	while (wordEnd < data->BufTextLen && buffer[wordEnd] != ' ' && buffer[wordEnd] != '\t' && buffer[wordEnd] != ';')
		++wordEnd;

	// Only the first word of a command is a command or cvar name
	int before = wordStart;
	while (before > 0 && (buffer[before - 1] == ' ' || buffer[before - 1] == '\t'))
		--before;
	if (before > 0 && buffer[before - 1] != ';')
		return;

	// Matched on the part before the cursor, as typed so far
	std::string prefix(buffer + wordStart, buffer + cursor);
	std::transform(prefix.begin(), prefix.end(), prefix.begin(),
		[](unsigned char c) { return static_cast<char>(std::tolower(c)); });

	std::vector<std::string> matches;
	for (const auto& [name, _] : m_commands)
	{
		if (name.compare(0, prefix.size(), prefix) == 0)
			matches.push_back(name);
	}
	Cvar_ForEach([&](const Cvar& cvar)
		{
			if (cvar.name.compare(0, prefix.size(), prefix) == 0)
				matches.push_back(cvar.name);
		});
	if (matches.empty())
		return;
	std::sort(matches.begin(), matches.end());

	std::string completion;
	if (matches.size() == 1)
	{
		completion = matches[0] + " ";
	}
	else
	{
		// List the candidates and complete as far as they all agree
		Log("> " + prefix);
		completion = matches[0];
		for (const std::string& match : matches)
		{
			Log("  " + match);
			size_t common = 0;
			while (common < completion.size() && common < match.size() && completion[common] == match[common])
				++common;
			completion.resize(common);
		}
	}

	const int replaceEnd = matches.size() == 1 ? wordEnd : cursor;
	data->DeleteChars(wordStart, replaceEnd - wordStart);
	data->InsertChars(wordStart, completion.c_str());
}

int Console::OnInputCallback(ImGuiInputTextCallbackData* data)
{
	// The console key's own character never gets here: the window's char callback (Init.cpp)
	// drops it before ImGui sees it, whatever the keyboard layout makes that key type.

	if (data->EventFlag == ImGuiInputTextFlags_CallbackCompletion)
	{
		CompleteInput(data);
		return 0;
	}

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