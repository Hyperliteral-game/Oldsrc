#include "Cvar.h"
#include "Log.h"

#include <algorithm>
#include <cctype>
#include <climits>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>

namespace
{
	// unique_ptr keeps Cvar* stable for callers that cache it; std::map keeps cvarlist sorted.
	std::map<std::string, std::unique_ptr<Cvar>>& Registry()
	{
		static std::map<std::string, std::unique_ptr<Cvar>> registry;
		return registry;
	}

	std::string ToLower(const char* text)
	{
		std::string lower = text ? text : "";
		std::transform(lower.begin(), lower.end(), lower.begin(),
			[](unsigned char c) { return static_cast<char>(std::tolower(c)); });
		return lower;
	}

	void ParseValue(Cvar& cvar)
	{
		const double parsed = std::strtod(cvar.value.c_str(), nullptr);
		cvar.floatValue = static_cast<float>(parsed);
		// Converting an out-of-range value to int is undefined (MSVC gives INT_MIN, so
		// "con_maxlines 3e9" would mean the minimum); clamp it instead, NaN reads as 0
		if (parsed != parsed)
			cvar.intValue = 0;
		else if (parsed >= static_cast<double>(INT_MAX))
			cvar.intValue = INT_MAX;
		else if (parsed <= static_cast<double>(INT_MIN))
			cvar.intValue = INT_MIN;
		else
			cvar.intValue = static_cast<int>(parsed);
	}
}

Cvar* Cvar_Register(const char* name, const char* defaultValue, u32 flags, const char* description,
	std::function<void(Cvar&)> onChange)
{
	if (!name || !name[0])
	{
		return nullptr;
	}

	const std::string key = ToLower(name);
	auto& registry = Registry();
	auto it = registry.find(key);
	if (it != registry.end())
	{
		Cvar& existing = *it->second;
		if (onChange)
		{
			existing.onChange = std::move(onChange);
		}
		return &existing;
	}

	auto cvar = std::make_unique<Cvar>();
	cvar->name = key;
	cvar->defaultValue = defaultValue ? defaultValue : "";
	cvar->value = cvar->defaultValue;
	cvar->description = description ? description : "";
	cvar->flags = flags;
	cvar->onChange = std::move(onChange);
	ParseValue(*cvar);

	Cvar* result = cvar.get();
	registry.emplace(key, std::move(cvar));
	return result;
}

Cvar* Cvar_Find(const char* name)
{
	auto& registry = Registry();
	auto it = registry.find(ToLower(name));
	return it != registry.end() ? it->second.get() : nullptr;
}

bool Cvar_Set(Cvar& cvar, const char* value, bool fromConsole)
{
	if (fromConsole)
	{
		if (cvar.flags & CVAR_READONLY)
		{
			Log_Printf(LogLevel::Warning, "%s is read-only", cvar.name.c_str());
			return false;
		}
		if ((cvar.flags & CVAR_CHEAT) && Cvar_GetInt("sv_cheats") == 0)
		{
			Log_Printf(LogLevel::Warning, "%s is cheat protected (set sv_cheats 1)", cvar.name.c_str());
			return false;
		}
	}

	const std::string newValue = value ? value : "";
	if (newValue == cvar.value)
	{
		return true;
	}

	cvar.value = newValue;
	ParseValue(cvar);

	if (cvar.onChange)
	{
		cvar.onChange(cvar);
	}
	if (cvar.gameCallback)
	{
		cvar.gameCallback(cvar.name.c_str(), cvar.value.c_str(), cvar.gameUserData);
	}
	return true;
}

bool Cvar_Set(const char* name, const char* value, bool fromConsole)
{
	Cvar* cvar = Cvar_Find(name);
	return cvar ? Cvar_Set(*cvar, value, fromConsole) : false;
}

float Cvar_GetFloat(const char* name, float fallback)
{
	const Cvar* cvar = Cvar_Find(name);
	return cvar ? cvar->floatValue : fallback;
}

int Cvar_GetInt(const char* name, int fallback)
{
	const Cvar* cvar = Cvar_Find(name);
	return cvar ? cvar->intValue : fallback;
}

void Cvar_ForEach(const std::function<void(const Cvar&)>& visit)
{
	for (const auto& [key, cvar] : Registry())
	{
		visit(*cvar);
	}
}

void Cvar_WriteArchived(FILE* file)
{
	for (const auto& [key, cvar] : Registry())
	{
		// config.cfg is run like typed commands, which may not set CHEAT (sv_cheats is not saved)
		// or READONLY cvars: saving them would only print a refusal on every start
		if ((cvar->flags & CVAR_ARCHIVE) && !(cvar->flags & (CVAR_CHEAT | CVAR_READONLY)))
		{
			fprintf(file, "%s \"%s\"\n", cvar->name.c_str(), cvar->value.c_str());
		}
	}
}

void Cvar_ClearGameCallbacks()
{
	for (auto& [key, cvar] : Registry())
	{
		cvar->gameCallback = nullptr;
		cvar->gameUserData = nullptr;
	}
}

bool Cvar_RegisterForGame(const char* name, const char* defaultValue, u32 flags, const char* description,
	CvarChangedFunc_a onChange, void* userData)
{
	Cvar* cvar = Cvar_Register(name, defaultValue, flags, description);
	if (!cvar)
	{
		return false;
	}
	cvar->gameCallback = onChange;
	cvar->gameUserData = userData;
	return true;
}

bool Cvar_SetForGame(const char* name, const char* value)
{
	return Cvar_Set(name, value, false);
}

f32 Cvar_GetFloatForGame(const char* name)
{
	return Cvar_GetFloat(name);
}

i32 Cvar_GetIntForGame(const char* name)
{
	return Cvar_GetInt(name);
}

bool Cvar_GetBoolForGame(const char* name)
{
	return Cvar_GetFloat(name) != 0.0f;
}

u32 Cvar_GetStringForGame(const char* name, char* outBuffer, u32 bufferSize)
{
	const Cvar* cvar = Cvar_Find(name);
	const std::string empty;
	const std::string& value = cvar ? cvar->value : empty;
	if (outBuffer && bufferSize > 0)
	{
		const size_t count = std::min<size_t>(value.size(), bufferSize - 1);
		memcpy(outBuffer, value.data(), count);
		outBuffer[count] = '\0';
	}
	return cvar ? static_cast<u32>(value.size()) : 0u;
}
