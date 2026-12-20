#include "AiRelations.h"

#include <cctype>
#include <cstring>

namespace
{
	bool EqualsNoCase(const char* a, const char* b)
	{
		while (*a && *b)
		{
			if (std::tolower(static_cast<unsigned char>(*a)) != std::tolower(static_cast<unsigned char>(*b)))
				return false;
			++a;
			++b;
		}
		return *a == *b;
	}

	bool IsAny(const char* name)
	{
		return name[0] == '*' && name[1] == '\0';
	}
}

void RelationTable::Clear()
{
	count = 0;
}

bool RelationTable::Set(const char* from, const char* to, Relation relation, bool turnsHostile)
{
	if (!from || !to || !*from || !*to || std::strlen(from) >= kRelationNameLength || std::strlen(to) >= kRelationNameLength)
		return false;
	for (int i = 0; i < count; ++i)
	{
		if (EqualsNoCase(rules[i].from, from) && EqualsNoCase(rules[i].to, to))
		{
			rules[i].relation = relation;
			rules[i].turnsHostile = turnsHostile;
			return true;
		}
	}
	if (count >= kRelationMaxRules)
		return false;
	RelationRule& rule = rules[count++];
	strncpy_s(rule.from, from, _TRUNCATE);
	strncpy_s(rule.to, to, _TRUNCATE);
	rule.relation = relation;
	rule.turnsHostile = turnsHostile;
	return true;
}

const RelationRule* RelationTable::Find(const char* from, const char* to) const
{
	for (int i = 0; i < count; ++i)
	{
		if (EqualsNoCase(rules[i].from, from) && EqualsNoCase(rules[i].to, to))
			return &rules[i];
	}
	return nullptr;
}

const RelationRule* RelationTable::Lookup(const char* from, const char* to) const
{
	if (!from || !to)
		return nullptr;
	if (const RelationRule* rule = Find(from, to))
		return rule;
	if (const RelationRule* rule = Find(from, "*"))
		return rule;
	if (const RelationRule* rule = Find("*", to))
		return rule;
	return Find("*", "*");
}

Relation RelationTable::Get(const char* from, const char* to) const
{
	if (const RelationRule* rule = Lookup(from, to))
	{
		// A "*" rule must not turn a class against itself: that is never what a table means
		if (from && to && EqualsNoCase(from, to) && (IsAny(rule->from) || IsAny(rule->to)))
			return Relation::Ally;
		return rule->relation;
	}
	return from && to && EqualsNoCase(from, to) ? Relation::Ally : Relation::Neutral;
}

bool RelationTable::TurnsHostile(const char* from, const char* to) const
{
	const RelationRule* rule = Lookup(from, to);
	return rule && rule->turnsHostile;
}

bool GrudgeList::Has(unsigned id) const
{
	for (int i = 0; i < count; ++i)
	{
		if (who[i] == id)
			return true;
	}
	return false;
}

void GrudgeList::Add(unsigned id)
{
	if (id == 0 || Has(id))
		return;
	who[next] = id;
	next = (next + 1) % kCapacity;
	if (count < kCapacity)
		++count;
}

Relation Relation_Effective(const RelationTable& table, const char* myClass, const char* theirClass, const GrudgeList& grudges, unsigned theirId)
{
	if (theirId != 0 && grudges.Has(theirId))
		return Relation::Enemy;
	return table.Get(myClass, theirClass);
}

bool Relation_Attacked(const RelationTable& table, const char* myClass, const char* attackerClass, unsigned attackerId, GrudgeList& grudges)
{
	if (attackerId == 0 || !table.TurnsHostile(myClass, attackerClass) || grudges.Has(attackerId))
		return false;
	grudges.Add(attackerId);
	return true;
}

void Relations_SetDefaults(RelationTable& table)
{
	table.Clear();
	// The player's side: people are friendly and stay friendly until hit
	table.Set("player", "*", Relation::Neutral);
	table.Set("guard", "player", Relation::Ally, true);
	table.Set("scientist", "player", Relation::Ally, true);
	table.Set("guard", "scientist", Relation::Ally);
	table.Set("scientist", "guard", Relation::Ally);
	// Creatures hunt everything that is not their own kind
	table.Set("zombie", "*", Relation::Enemy);
	table.Set("zombie", "zombie", Relation::Ally);
	table.Set("zombie", "headcrab", Relation::Ally);
	table.Set("headcrab", "*", Relation::Enemy);
	table.Set("headcrab", "headcrab", Relation::Ally);
	table.Set("headcrab", "zombie", Relation::Ally);
	table.Set("guard", "zombie", Relation::Enemy);
	table.Set("guard", "headcrab", Relation::Enemy);
	table.Set("scientist", "zombie", Relation::Enemy);
	table.Set("scientist", "headcrab", Relation::Enemy);
	// A guard the map marks hostile (the "hostile" key): it fights the player, the scientists and the
	// guards that stay friendly, and has the creatures as enemies like every guard
	table.Set("guard_hostile", "guard_hostile", Relation::Ally);
	table.Set("guard_hostile", "player", Relation::Enemy);
	table.Set("guard_hostile", "scientist", Relation::Enemy);
	table.Set("guard_hostile", "guard", Relation::Enemy);
	table.Set("guard_hostile", "zombie", Relation::Enemy);
	table.Set("guard_hostile", "headcrab", Relation::Enemy);
	table.Set("guard", "guard_hostile", Relation::Enemy);
	table.Set("scientist", "guard_hostile", Relation::Enemy);
	// The test creature of the AI play test: hostile to the player on sight
	table.Set("aitest", "player", Relation::Enemy);
	table.Set("aitest", "aitest", Relation::Ally);
}

int Relations_Parse(RelationTable& table, const char* text, int* rejected)
{
	int added = 0;
	int bad = 0;
	const char* p = text ? text : "";
	while (*p)
	{
		const char* lineEnd = std::strchr(p, '\n');
		const size_t length = lineEnd ? static_cast<size_t>(lineEnd - p) : std::strlen(p);
		char line[160];
		const size_t copy = length < sizeof(line) - 1 ? length : sizeof(line) - 1;
		std::memcpy(line, p, copy);
		line[copy] = '\0';
		p += length;
		if (*p == '\n')
			++p;
		// Comments
		if (char* comment = std::strstr(line, "//"))
			*comment = '\0';
		if (char* comment = std::strchr(line, '#'))
			*comment = '\0';
		char* context = nullptr;
		char* fromName = strtok_s(line, " \t\r", &context);
		if (!fromName)
			continue;
		char* toName = strtok_s(nullptr, " \t\r", &context);
		char* relationName = strtok_s(nullptr, " \t\r", &context);
		char* flagName = strtok_s(nullptr, " \t\r", &context);
		char* extra = strtok_s(nullptr, " \t\r", &context);
		Relation relation = Relation::Neutral;
		bool ok = toName && relationName && !extra;
		if (ok)
		{
			if (EqualsNoCase(relationName, "ally"))
				relation = Relation::Ally;
			else if (EqualsNoCase(relationName, "neutral"))
				relation = Relation::Neutral;
			else if (EqualsNoCase(relationName, "enemy"))
				relation = Relation::Enemy;
			else
				ok = false;
		}
		if (ok && flagName && !EqualsNoCase(flagName, "hostile"))
			ok = false;
		if (ok && table.Set(fromName, toName, relation, flagName != nullptr))
			++added;
		else
			++bad;
	}
	if (rejected)
		*rejected = bad;
	return added;
}
