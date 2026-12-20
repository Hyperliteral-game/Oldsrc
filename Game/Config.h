#pragma once

#include <cstddef>

// A small reader for the game's text config files (config/weapons.cfg and the others), free of
// the engine so the config test can run it on its own.
//
// Format, one entry per line:
//
//     // a comment, to the end of the line
//     [block_name]          starts a block; entries below belong to it
//     key value             the value is the rest of the line, quotes around it are dropped
//
// Config_Parse only splits the text; it hands every entry to a function that decides whether the
// key exists and the value fits. Bad lines never stop the parse: each is skipped and logged with
// the file name and line number.

constexpr size_t kConfigMaxLine = 256;  // longer lines are rejected whole
constexpr size_t kConfigMaxName = 48;   // block and key names, with the terminator
constexpr size_t kConfigMaxValue = 200; // with the terminator
constexpr int kConfigMaxLoggedProblems = 24;

struct ConfigStats
{
	int lines = 0;
	int entries = 0;  // accepted by the entry function
	int rejected = 0; // bad lines and entries the entry function refused
	int blocks = 0;
};

// Returns nullptr when it took the entry, else the reason it did not (shown in the log)
using ConfigEntryFn = const char* (*)(void* user, const char* block, const char* key, const char* value);
using ConfigLogFn = void (*)(void* user, const char* message);

struct ConfigReader
{
	const char* fileName = "";   // for messages only
	ConfigEntryFn entry = nullptr;
	void* entryUser = nullptr;
	ConfigLogFn log = nullptr;   // may be null: nothing is reported
	void* logUser = nullptr;
};

// Any bytes are fine: random data, a missing final newline, CR or CRLF line ends, a leading UTF-8
// mark. A line with a control character other than a tab is rejected.
ConfigStats Config_Parse(const char* text, size_t size, const ConfigReader& reader);

// ---- Fields: the numbers a block can set ----

enum class FieldType
{
	Float,
	Double,
	Int,
	Bool,
	Text,
	Choice, // one of a list of names, stored as an int (also an enum class of int size)
};

struct ConfigField
{
	char key[kConfigMaxName] = {};
	FieldType type = FieldType::Float;
	void* target = nullptr;
	double minValue = 0.0;
	double maxValue = 0.0;
	size_t textSize = 0;
	const char* const* choices = nullptr; // Choice: the names, in value order
	int choiceCount = 0;
	bool tunable = false;                 // shown as a slider in the debug panel
};

// The keys of one block and where their values go. Built fresh when a file is applied, over the
// live objects, so a value read from the file lands directly in the running game.
class FieldSet
{
public:
	static constexpr int kCapacity = 112;

	void Clear() { count = 0; }
	// A key added twice, an empty or over-long key, or a full set returns false and is ignored
	bool Float(const char* key, float* target, float minValue, float maxValue, bool tunable = true);
	bool Double(const char* key, double* target, double minValue, double maxValue, bool tunable = true);
	bool Int(const char* key, int* target, int minValue, int maxValue);
	bool Bool(const char* key, bool* target);
	bool Text(const char* key, char* target, size_t size);
	template <typename Enum>
	bool Choice(const char* key, Enum* target, const char* const* names, int nameCount)
	{
		static_assert(sizeof(Enum) == sizeof(int), "a choice is stored as an int");
		return AddChoice(key, target, names, nameCount);
	}

	// Parses value into the field named key (case-insensitive). nullptr on success, else the
	// reason, in a buffer that stays valid until the next call.
	const char* Set(const char* key, const char* value) const;
	bool Has(const char* key) const { return Find(key) != nullptr; }
	int Count() const { return count; }
	const ConfigField& At(int index) const { return fields[index]; }

private:
	const ConfigField* Find(const char* key) const;
	bool Add(const char* key, FieldType type, void* target);
	bool AddChoice(const char* key, void* target, const char* const* names, int nameCount);
	ConfigField fields[kCapacity];
	int count = 0;
};

// Number and word parsing the fields use, strict: the whole text must be the value
bool Config_ParseDouble(const char* text, double& out);
bool Config_ParseBool(const char* text, bool& out); // 0/1, true/false, on/off, yes/no
