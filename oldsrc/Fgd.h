#pragma once

#include <functional>
#include <map>
#include <string>
#include <vector>

// Valve FGD files (the entity definitions map editors such as Hammer, J.A.C.K. and newbspguy
// read): @BaseClass, @PointClass and @SolidClass entries with their keys, defaults and editor
// helpers. The engine uses them for what an editor would show but a map may leave out: the model
// of a point entity without a "model" key, its bounds and the default value of missing keys.
// Pure parsing, no engine dependencies, so the entity test can run it.

enum class FgdClassType
{
	Base,  // only inherited from, never placed
	Point,
	Solid, // brush entities
};

struct FgdChoice
{
	std::string value; // the key's value, or the bit for flags
	std::string label;
	bool flagDefault = false; // flags only: the bit is set by default
};

struct FgdKey
{
	std::string name; // lower case
	std::string type; // lower case: string, integer, choices, flags, studio, sprite, color255 ...
	std::string displayName;
	std::string defaultValue;
	bool hasDefault = false;
	bool readOnly = false;
	std::string description;
	std::vector<FgdChoice> choices; // choices and flags
};

struct FgdClass
{
	FgdClassType type = FgdClassType::Point;
	std::string name; // as written in the file
	std::string description;
	std::vector<std::string> bases;
	bool hasSize = false;
	float mins[3] = {};
	float maxs[3] = {};
	bool hasColor = false;
	int color[3] = {};
	// studio("path"), model("path") or model({"path": "..."}): the model drawn for the class
	std::string model;
	// studio() or model() without a path: the "model" key names the model
	bool modelFromKey = false;
	std::string sprite;        // sprite("path")
	bool spriteFromKey = false; // sprite() without a path
	std::string iconSprite;    // iconsprite("path"): the editor's icon only, never drawn in game
	std::vector<FgdKey> keys;
	// Every helper as written (name -> raw text between the parentheses), unknown ones included
	std::vector<std::pair<std::string, std::string>> helpers;
	std::string sourceFile;
	int sourceLine = 0;
};

// Reads an included file's text. path is as written after @include; includingFile is the file
// that contains the line, so relative includes can be tried next to it first.
using FgdIncludeLoader = std::function<bool(const std::string& path, const std::string& includingFile, std::string& outText, std::string& outResolvedName)>;

// All the classes of the FGD files loaded so far. A class defined again (a later file, or a
// file loaded twice) replaces the earlier definition, as editors do.
class FgdDatabase
{
public:
	// Parses one file's text. Errors are collected (file:line: message) and parsing resumes at
	// the next '@', so one broken entry does not lose the rest of the file. Returns the number
	// of classes read. includeLoader may be empty: @include lines are then reported as errors.
	size_t Parse(const std::string& text, const std::string& fileName, const FgdIncludeLoader& includeLoader,
		std::vector<std::string>* outErrors);

	void Clear();
	size_t ClassCount() const { return m_classes.size(); }
	bool Empty() const { return m_classes.empty(); }
	const std::vector<std::string>& Files() const { return m_files; }

	// As written in the file, nullptr when unknown. Names are case-insensitive.
	const FgdClass* Find(const std::string& name) const;

	// The class with everything it inherits merged in: the keys of its bases (recursively, in
	// base order) followed by its own, a key defined again replacing the inherited one in place,
	// and the helpers (size, color, studio ...) of the nearest class that has them. False when
	// the class is unknown. Inheritance cycles and unknown bases are skipped.
	bool Resolve(const std::string& name, FgdClass& outClass) const;

	// Visits every class in name order
	void ForEach(const std::function<void(const FgdClass&)>& visit) const;

private:
	size_t ParseText(const std::string& text, const std::string& fileName, const FgdIncludeLoader& includeLoader,
		std::vector<std::string>* outErrors, int depth, std::vector<std::string>& includeStack);
	void ResolveInto(const FgdClass& fgdClass, FgdClass& outClass, std::vector<std::string>& visiting, int depth) const;

	std::map<std::string, FgdClass> m_classes; // by lower-case name
	std::vector<std::string> m_files;
};

// The default "spawnflags" of a flags key: every bit whose default is 1, as decimal text
std::string FgdFlagsDefault(const FgdKey& key);
