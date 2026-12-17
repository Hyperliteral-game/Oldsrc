#include "KeyNames.h"

#include <algorithm>
#include <cctype>
#include <string>

namespace
{
	struct NamedKey
	{
		const char* name;
		int key;
	};

	// Keys whose name is not a single letter or digit. The console toggle key (`) has no
	// name on purpose: binding it would make the console impossible to open.
	const NamedKey kNamedKeys[] =
	{
		{ "SPACE", GLFW_KEY_SPACE },
		{ "ENTER", GLFW_KEY_ENTER },
		{ "TAB", GLFW_KEY_TAB },
		{ "ESCAPE", GLFW_KEY_ESCAPE },
		{ "BACKSPACE", GLFW_KEY_BACKSPACE },
		{ "UPARROW", GLFW_KEY_UP },
		{ "DOWNARROW", GLFW_KEY_DOWN },
		{ "LEFTARROW", GLFW_KEY_LEFT },
		{ "RIGHTARROW", GLFW_KEY_RIGHT },
		{ "SHIFT", GLFW_KEY_LEFT_SHIFT },
		{ "RSHIFT", GLFW_KEY_RIGHT_SHIFT },
		{ "CTRL", GLFW_KEY_LEFT_CONTROL },
		{ "RCTRL", GLFW_KEY_RIGHT_CONTROL },
		{ "ALT", GLFW_KEY_LEFT_ALT },
		{ "RALT", GLFW_KEY_RIGHT_ALT },
		{ "INS", GLFW_KEY_INSERT },
		{ "DEL", GLFW_KEY_DELETE },
		{ "HOME", GLFW_KEY_HOME },
		{ "END", GLFW_KEY_END },
		{ "PGUP", GLFW_KEY_PAGE_UP },
		{ "PGDN", GLFW_KEY_PAGE_DOWN },
		{ "PAUSE", GLFW_KEY_PAUSE },
		{ "CAPSLOCK", GLFW_KEY_CAPS_LOCK },
		// ';' separates commands, so it needs a name to be bindable from a cfg
		{ "SEMICOLON", GLFW_KEY_SEMICOLON },
		{ "-", GLFW_KEY_MINUS },
		{ "=", GLFW_KEY_EQUAL },
		{ "[", GLFW_KEY_LEFT_BRACKET },
		{ "]", GLFW_KEY_RIGHT_BRACKET },
		{ "\\", GLFW_KEY_BACKSLASH },
		{ "'", GLFW_KEY_APOSTROPHE },
		{ ",", GLFW_KEY_COMMA },
		{ ".", GLFW_KEY_PERIOD },
		{ "/", GLFW_KEY_SLASH },
		{ "KP_ENTER", GLFW_KEY_KP_ENTER },
		{ "KP_PLUS", GLFW_KEY_KP_ADD },
		{ "KP_MINUS", GLFW_KEY_KP_SUBTRACT },
		{ "KP_MULTIPLY", GLFW_KEY_KP_MULTIPLY },
		{ "KP_SLASH", GLFW_KEY_KP_DIVIDE },
		{ "KP_DEL", GLFW_KEY_KP_DECIMAL },
		{ "MWHEELUP", kBindKeyWheelUp },
		{ "MWHEELDOWN", kBindKeyWheelDown },
	};

	std::string ToUpper(std::string text)
	{
		std::transform(text.begin(), text.end(), text.begin(),
			[](unsigned char c) { return static_cast<char>(std::toupper(c)); });
		return text;
	}

	// Parses the number after a prefix such as "F" or "MOUSE"; -1 if the rest is not a number
	int NumberAfter(const std::string& name, const char* prefix)
	{
		const size_t length = std::char_traits<char>::length(prefix);
		if (name.size() <= length || name.compare(0, length, prefix) != 0)
			return -1;
		int value = 0;
		for (size_t i = length; i < name.size(); ++i)
		{
			if (!std::isdigit(static_cast<unsigned char>(name[i])))
				return -1;
			value = value * 10 + (name[i] - '0');
		}
		return value;
	}
}

int KeyNames_FromName(const std::string& name)
{
	const std::string upper = ToUpper(name);

	if (upper.size() == 1)
	{
		const char c = upper[0];
		if (c >= 'A' && c <= 'Z')
			return GLFW_KEY_A + (c - 'A');
		if (c >= '0' && c <= '9')
			return GLFW_KEY_0 + (c - '0');
	}

	for (const NamedKey& named : kNamedKeys)
	{
		if (upper == named.name)
			return named.key;
	}

	const int function = NumberAfter(upper, "F");
	if (function >= 1 && function <= 12)
		return GLFW_KEY_F1 + (function - 1);

	const int keypad = NumberAfter(upper, "KP_");
	if (keypad >= 0 && keypad <= 9)
		return GLFW_KEY_KP_0 + keypad;

	const int mouse = NumberAfter(upper, "MOUSE");
	if (mouse >= 1 && mouse <= GLFW_MOUSE_BUTTON_LAST + 1)
		return kBindKeyMouseFirst + (mouse - 1);

	return -1;
}

std::string KeyNames_ToName(int key)
{
	if (key >= GLFW_KEY_A && key <= GLFW_KEY_Z)
		return std::string(1, static_cast<char>('a' + (key - GLFW_KEY_A)));
	if (key >= GLFW_KEY_0 && key <= GLFW_KEY_9)
		return std::string(1, static_cast<char>('0' + (key - GLFW_KEY_0)));
	if (key >= GLFW_KEY_F1 && key <= GLFW_KEY_F12)
		return "F" + std::to_string(key - GLFW_KEY_F1 + 1);
	if (key >= GLFW_KEY_KP_0 && key <= GLFW_KEY_KP_9)
		return "KP_" + std::to_string(key - GLFW_KEY_KP_0);
	if (key >= kBindKeyMouseFirst && key < kBindKeyWheelUp)
		return "MOUSE" + std::to_string(key - kBindKeyMouseFirst + 1);

	for (const NamedKey& named : kNamedKeys)
	{
		if (named.key == key)
			return named.name;
	}
	return "KEY" + std::to_string(key);
}
