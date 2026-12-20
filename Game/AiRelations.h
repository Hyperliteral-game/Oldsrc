#pragma once

// Who likes whom. Every monster belongs to a relation class (a short name such as "player",
// "guard", "zombie"), and a table says how one class treats another. It is directional on
// purpose: a guard can be an ally of the player while the player's side is not asked at all.
//
// A rule can also say "turns hostile": a party that attacks a monster of the first class becomes
// an enemy of that monster (only that monster, see AiBrain's grudges) even though the table calls
// it an ally or neutral. That is what lets a scientist forgive nothing after being shot while
// leaving the rest of the class alone.

enum class Relation
{
	Ally,
	Neutral,
	Enemy,
};

constexpr int kRelationNameLength = 24;
constexpr int kRelationMaxRules = 96;

struct RelationRule
{
	char from[kRelationNameLength] = {};
	char to[kRelationNameLength] = {}; // "*" matches any class
	Relation relation = Relation::Neutral;
	bool turnsHostile = false;
};

class RelationTable
{
public:
	void Clear();
	// Adds a rule or replaces the one with the same pair (names are case insensitive). "*" may be
	// used for either side. False when the table is full or a name is empty or too long.
	bool Set(const char* from, const char* to, Relation relation, bool turnsHostile = false);
	// How class "from" sees class "to". The most specific rule wins: the exact pair, then
	// (from, "*"), then ("*", to), then ("*", "*"); with none, Neutral. A class is its own ally
	// unless a rule says otherwise.
	Relation Get(const char* from, const char* to) const;
	bool TurnsHostile(const char* from, const char* to) const;
	int RuleCount() const { return count; }
	const RelationRule& RuleAt(int index) const { return rules[index]; }

private:
	const RelationRule* Find(const char* from, const char* to) const;
	const RelationRule* Lookup(const char* from, const char* to) const;
	RelationRule rules[kRelationMaxRules];
	int count = 0;
};

// Who one monster holds a grudge against: the entities that attacked it under a "turns hostile"
// rule. Small and fixed; when full, the oldest grudge is forgotten.
struct GrudgeList
{
	static constexpr int kCapacity = 8;
	unsigned who[kCapacity] = {};
	int count = 0;
	int next = 0;
	bool Has(unsigned id) const;
	void Add(unsigned id);
	void Clear() { count = 0; next = 0; }
};

// How a monster of class myClass sees the entity theirId of class theirClass: Enemy when that
// entity has a grudge entry, else what the table says.
Relation Relation_Effective(const RelationTable& table, const char* myClass, const char* theirClass, const GrudgeList& grudges, unsigned theirId);
// myClass was attacked by theirId of theirClass: if the table says that party turns hostile when it
// attacks, the grudge is recorded. Returns whether a grudge was added.
bool Relation_Attacked(const RelationTable& table, const char* myClass, const char* attackerClass, unsigned attackerId, GrudgeList& grudges);

// The table the game starts with, until a config file replaces it
void Relations_SetDefaults(RelationTable& table);
// Parses "from to relation [hostile]" lines (a config file's contents); '#' and '//' start a comment.
// Returns the number of rules added; bad lines are skipped and counted in *rejected when given.
int Relations_Parse(RelationTable& table, const char* text, int* rejected);
