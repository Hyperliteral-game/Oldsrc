#include "Config.h"

#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace
{
	char g_error[160];

	bool IsBlank(char c)
	{
		return c == ' ' || c == '\t';
	}

	// Writes a message about one line of a file through the reader's log, within its budget
	struct Reporter
	{
		const ConfigReader& reader;
		int logged = 0;
		int suppressed = 0;

		void Problem(int line, const char* text)
		{
			if (!reader.log)
				return;
			if (logged >= kConfigMaxLoggedProblems)
			{
				++suppressed;
				return;
			}
			++logged;
			char message[kConfigMaxLine + 160];
			std::snprintf(message, sizeof(message), "%s:%d: %s", reader.fileName, line, text);
			reader.log(reader.logUser, message);
		}

		void Finish()
		{
			if (!reader.log || suppressed == 0)
				return;
			char message[160];
			std::snprintf(message, sizeof(message), "%s: %d more problems not shown", reader.fileName, suppressed);
			reader.log(reader.logUser, message);
		}
	};

	// Cuts a "//" comment that is not inside quotes
	void StripComment(char* line)
	{
		bool quoted = false;
		for (char* p = line; *p; ++p)
		{
			if (*p == '"')
				quoted = !quoted;
			else if (!quoted && p[0] == '/' && p[1] == '/')
			{
				*p = '\0';
				return;
			}
		}
	}

	char* Trim(char* text)
	{
		while (IsBlank(*text))
			++text;
		char* end = text + std::strlen(text);
		while (end > text && IsBlank(end[-1]))
			*--end = '\0';
		return text;
	}

	bool EqualNoCase(const char* a, const char* b)
	{
		for (; *a && *b; ++a, ++b)
		{
			if (std::tolower(static_cast<unsigned char>(*a)) != std::tolower(static_cast<unsigned char>(*b)))
				return false;
		}
		return *a == *b;
	}

	void Message(const char* format, const char* a = "", double b = 0.0, double c = 0.0)
	{
		std::snprintf(g_error, sizeof(g_error), format, a, b, c);
	}
}

ConfigStats Config_Parse(const char* text, size_t size, const ConfigReader& reader)
{
	ConfigStats stats;
	Reporter report{ reader };
	if (!text || size == 0)
		return stats;
	// A byte order mark in front of the first line is not part of it
	if (size >= 3 && static_cast<unsigned char>(text[0]) == 0xEF && static_cast<unsigned char>(text[1]) == 0xBB && static_cast<unsigned char>(text[2]) == 0xBF)
	{
		text += 3;
		size -= 3;
	}

	char block[kConfigMaxName] = {};
	size_t position = 0;
	int lineNumber = 0;
	while (position < size)
	{
		// One line, up to CR, LF or CRLF; what does not fit in the buffer is dropped and the line rejected
		char line[kConfigMaxLine];
		size_t length = 0;
		bool tooLong = false;
		bool bad = false;
		while (position < size && text[position] != '\n' && text[position] != '\r')
		{
			const unsigned char c = static_cast<unsigned char>(text[position++]);
			if (c < 0x20 && c != '\t')
				bad = true;
			if (length + 1 < sizeof(line))
				line[length++] = static_cast<char>(c);
			else
				tooLong = true;
		}
		if (position < size)
		{
			if (text[position] == '\r' && position + 1 < size && text[position + 1] == '\n')
				++position;
			++position;
		}
		line[length] = '\0';
		++lineNumber;
		++stats.lines;

		StripComment(line);
		char* start = Trim(line);
		if (*start == '\0' && !tooLong && !bad)
			continue;
		if (tooLong)
		{
			++stats.rejected;
			report.Problem(lineNumber, "line is too long and was skipped");
			continue;
		}
		if (bad)
		{
			++stats.rejected;
			report.Problem(lineNumber, "line has a control character and was skipped");
			continue;
		}

		if (*start == '[')
		{
			char* close = std::strchr(start, ']');
			if (!close || *Trim(close + 1) != '\0')
			{
				++stats.rejected;
				report.Problem(lineNumber, "block header needs the form [name]");
				continue;
			}
			*close = '\0';
			char* name = Trim(start + 1);
			if (*name == '\0' || std::strlen(name) >= kConfigMaxName)
			{
				++stats.rejected;
				report.Problem(lineNumber, "block name is empty or too long");
				continue;
			}
			std::snprintf(block, sizeof(block), "%s", name);
			++stats.blocks;
			continue;
		}

		char* key = start;
		char* value = key;
		while (*value && !IsBlank(*value))
			++value;
		if (*value)
			*value++ = '\0';
		value = Trim(value);
		if (std::strlen(key) >= kConfigMaxName)
		{
			++stats.rejected;
			report.Problem(lineNumber, "key is too long");
			continue;
		}
		if (*value == '\0')
		{
			++stats.rejected;
			char text2[kConfigMaxName + 48];
			std::snprintf(text2, sizeof(text2), "key '%s' has no value", key);
			report.Problem(lineNumber, text2);
			continue;
		}
		// Quotes around the whole value are dropped
		const size_t valueLength = std::strlen(value);
		if (valueLength >= 2 && value[0] == '"' && value[valueLength - 1] == '"')
		{
			value[valueLength - 1] = '\0';
			++value;
		}
		if (std::strlen(value) >= kConfigMaxValue)
		{
			++stats.rejected;
			report.Problem(lineNumber, "value is too long");
			continue;
		}
		const char* why = reader.entry ? reader.entry(reader.entryUser, block, key, value) : "nothing reads this file";
		if (why)
		{
			++stats.rejected;
			char text2[kConfigMaxLine + 128];
			std::snprintf(text2, sizeof(text2), "[%s] %s: %s", block, key, why);
			report.Problem(lineNumber, text2);
			continue;
		}
		++stats.entries;
	}
	report.Finish();
	return stats;
}

// ---- Parsing ----

bool Config_ParseDouble(const char* text, double& out)
{
	if (!text || *text == '\0')
		return false;
	char* end = nullptr;
	const double value = std::strtod(text, &end);
	if (end == text || *end != '\0' || !std::isfinite(value))
		return false;
	out = value;
	return true;
}

bool Config_ParseBool(const char* text, bool& out)
{
	static const char* const kTrue[] = { "1", "true", "on", "yes" };
	static const char* const kFalse[] = { "0", "false", "off", "no" };
	for (const char* word : kTrue)
	{
		if (EqualNoCase(text, word))
		{
			out = true;
			return true;
		}
	}
	for (const char* word : kFalse)
	{
		if (EqualNoCase(text, word))
		{
			out = false;
			return true;
		}
	}
	return false;
}

// ---- Fields ----

const ConfigField* FieldSet::Find(const char* key) const
{
	for (int i = 0; i < count; ++i)
	{
		if (EqualNoCase(fields[i].key, key))
			return &fields[i];
	}
	return nullptr;
}

bool FieldSet::Add(const char* key, FieldType type, void* target)
{
	if (!key || !target || count >= kCapacity || *key == '\0' || std::strlen(key) >= kConfigMaxName || Find(key))
		return false;
	ConfigField& field = fields[count++];
	field = ConfigField();
	std::snprintf(field.key, sizeof(field.key), "%s", key);
	field.type = type;
	field.target = target;
	return true;
}

bool FieldSet::Float(const char* key, float* target, float minValue, float maxValue, bool tunable)
{
	if (!Add(key, FieldType::Float, target))
		return false;
	fields[count - 1].minValue = minValue;
	fields[count - 1].maxValue = maxValue;
	fields[count - 1].tunable = tunable;
	return true;
}

bool FieldSet::Double(const char* key, double* target, double minValue, double maxValue, bool tunable)
{
	if (!Add(key, FieldType::Double, target))
		return false;
	fields[count - 1].minValue = minValue;
	fields[count - 1].maxValue = maxValue;
	fields[count - 1].tunable = tunable;
	return true;
}

bool FieldSet::Int(const char* key, int* target, int minValue, int maxValue)
{
	if (!Add(key, FieldType::Int, target))
		return false;
	fields[count - 1].minValue = minValue;
	fields[count - 1].maxValue = maxValue;
	return true;
}

bool FieldSet::Bool(const char* key, bool* target)
{
	return Add(key, FieldType::Bool, target);
}

bool FieldSet::Text(const char* key, char* target, size_t size)
{
	if (size < 2 || !Add(key, FieldType::Text, target))
		return false;
	fields[count - 1].textSize = size;
	return true;
}

bool FieldSet::AddChoice(const char* key, void* target, const char* const* names, int nameCount)
{
	if (!names || nameCount <= 0 || !Add(key, FieldType::Choice, target))
		return false;
	fields[count - 1].choices = names;
	fields[count - 1].choiceCount = nameCount;
	return true;
}

const char* FieldSet::Set(const char* key, const char* value) const
{
	const ConfigField* field = Find(key);
	if (!field)
	{
		Message("unknown key");
		return g_error;
	}
	switch (field->type)
	{
	case FieldType::Float:
	case FieldType::Double:
	{
		double number = 0.0;
		if (!Config_ParseDouble(value, number))
		{
			Message("'%s' is not a number", value);
			return g_error;
		}
		if (number < field->minValue || number > field->maxValue)
		{
			Message("%.60s is outside the range %g to %g", value, field->minValue, field->maxValue);
			return g_error;
		}
		if (field->type == FieldType::Float)
			*static_cast<float*>(field->target) = static_cast<float>(number);
		else
			*static_cast<double*>(field->target) = number;
		return nullptr;
	}
	case FieldType::Int:
	{
		double number = 0.0;
		if (!Config_ParseDouble(value, number) || number != std::floor(number))
		{
			Message("'%s' is not a whole number", value);
			return g_error;
		}
		if (number < field->minValue || number > field->maxValue)
		{
			Message("%.60s is outside the range %g to %g", value, field->minValue, field->maxValue);
			return g_error;
		}
		*static_cast<int*>(field->target) = static_cast<int>(number);
		return nullptr;
	}
	case FieldType::Bool:
	{
		bool flag = false;
		if (!Config_ParseBool(value, flag))
		{
			Message("'%s' is not a yes/no value (use 0, 1, true or false)", value);
			return g_error;
		}
		*static_cast<bool*>(field->target) = flag;
		return nullptr;
	}
	case FieldType::Text:
		if (std::strlen(value) >= field->textSize)
		{
			std::snprintf(g_error, sizeof(g_error), "text is longer than %d characters", static_cast<int>(field->textSize - 1));
			return g_error;
		}
		std::snprintf(static_cast<char*>(field->target), field->textSize, "%s", value);
		return nullptr;
	case FieldType::Choice:
		for (int i = 0; i < field->choiceCount; ++i)
		{
			if (EqualNoCase(field->choices[i], value))
			{
				*static_cast<int*>(field->target) = i;
				return nullptr;
			}
		}
		Message("'%s' is not one of the allowed names", value);
		return g_error;
	}
	return "unsupported field";
}
