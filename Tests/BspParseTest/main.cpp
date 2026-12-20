// Checks the BSP parser against the synthetic map from tools/make_test_bsp.py, then hammers it
// with truncated and corrupted copies. The expected values come from the generator's manifest,
// so the parser's own math is not used to check itself.
//
// Usage: BspParseTest <test_box.bsp> <test_box.manifest.txt>

#include "BspGS.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <random>
#include <sstream>
#include <string>
#include <vector>

namespace
{
	int g_Failures = 0;
	int g_Checks = 0;

	void Check(bool condition, const std::string& what)
	{
		++g_Checks;
		if (!condition)
		{
			++g_Failures;
			if (g_Failures <= 50)
			{
				std::printf("FAIL: %s\n", what.c_str());
			}
		}
	}

	bool ReadFile(const char* path, std::vector<uint8_t>& out)
	{
		std::ifstream file(path, std::ios::binary);
		if (!file)
		{
			return false;
		}
		out.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
		return true;
	}

	std::vector<std::vector<std::string>> ReadManifest(const char* path)
	{
		std::vector<std::vector<std::string>> lines;
		std::ifstream file(path);
		std::string line;
		while (std::getline(file, line))
		{
			std::istringstream stream(line);
			std::vector<std::string> words;
			std::string word;
			while (stream >> word)
			{
				words.push_back(word);
			}
			if (!words.empty())
			{
				lines.push_back(std::move(words));
			}
		}
		return lines;
	}

	int ToInt(const std::string& s) { return std::stoi(s); }
	float ToFloat(const std::string& s) { return std::stof(s); }

	BspVec3 Sub(const BspVec3& a, const BspVec3& b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
	BspVec3 Cross(const BspVec3& a, const BspVec3& b)
	{
		return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x };
	}
	float Dot(const BspVec3& a, const BspVec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

	size_t CountWhere(const std::vector<std::vector<std::string>>& manifest, const char* key)
	{
		size_t count = 0;
		for (const auto& words : manifest)
		{
			count += words[0] == key ? 1 : 0;
		}
		return count;
	}

	void CheckCounts(const BspFile& bsp, const std::vector<std::string>& words)
	{
		const std::map<std::string, size_t> actual = {
			{ "planes", bsp.planes.size() }, { "textures", bsp.textures.size() }, { "vertices", bsp.vertices.size() },
			{ "visibility", bsp.visibility.size() }, { "nodes", bsp.nodes.size() }, { "texinfo", bsp.texInfos.size() },
			{ "faces", bsp.faces.size() }, { "lighting", bsp.lighting.size() }, { "clipnodes", bsp.clipNodes.size() },
			{ "leafs", bsp.leafs.size() }, { "marksurfaces", bsp.markSurfaces.size() }, { "edges", bsp.edges.size() },
			{ "surfedges", bsp.surfEdges.size() }, { "models", bsp.models.size() }, { "entities", bsp.entities.size() },
		};
		const auto it = actual.find(words[1]);
		Check(it != actual.end() && it->second == static_cast<size_t>(ToInt(words[2])), "count " + words[1]);
	}

	void CheckTexture(const BspFile& bsp, const std::vector<std::string>& words)
	{
		const size_t index = static_cast<size_t>(ToInt(words[1]));
		const std::string label = "texture " + words[1];
		if (index >= bsp.textures.size())
		{
			Check(false, label + " exists");
			return;
		}
		const BspMipTexture& texture = bsp.textures[index];
		if (words[5] == "missing")
		{
			Check(bsp.textureOffsets[index] == -1 && !texture.embedded && texture.name.empty(), label + " missing slot");
			return;
		}
		Check(texture.name == words[2], label + " name");
		Check(texture.width == static_cast<uint32_t>(ToInt(words[3])) && texture.height == static_cast<uint32_t>(ToInt(words[4])), label + " size");
		const bool embedded = words[5] == "embedded";
		Check(texture.embedded == embedded, label + " embedded flag");
		if (!embedded)
		{
			for (const auto& mip : texture.mips)
			{
				Check(mip.empty(), label + " external has no pixels");
			}
			Check(texture.palette.empty(), label + " external has no palette");
			return;
		}
		for (int level = 0; level < BSP_MIP_LEVELS; ++level)
		{
			const auto& mip = texture.mips[level];
			Check(mip.size() == static_cast<size_t>(texture.width >> level) * (texture.height >> level), label + " mip size");
			uint64_t sum = 0;
			for (uint8_t b : mip) sum += b;
			Check(sum == static_cast<uint64_t>(std::stoll(words[6 + level])), label + " mip checksum " + std::to_string(level));
		}
		uint64_t paletteSum = 0;
		for (uint8_t b : texture.palette) paletteSum += b;
		Check(texture.palette.size() == 768 && paletteSum == static_cast<uint64_t>(std::stoll(words[10])), label + " palette");
	}

	void CheckFace(const BspFile& bsp, const std::vector<std::string>& words)
	{
		// face <index> <numEdges> <texMinS> <texMinT> <extentS> <extentT> <width> <height> <numStyles> <offsets...|->
		const size_t index = static_cast<size_t>(ToInt(words[1]));
		const std::string label = "face " + words[1];
		BspFaceLightmapInfo info;
		if (!GetBspFaceLightmapInfo(bsp, index, info))
		{
			Check(false, label + " lightmap info");
			return;
		}
		Check(bsp.faces[index].numEdges == ToInt(words[2]), label + " edge count");
		Check(info.textureMins[0] == ToInt(words[3]) && info.textureMins[1] == ToInt(words[4]), label + " texture mins");
		Check(info.extents[0] == ToInt(words[5]) && info.extents[1] == ToInt(words[6]), label + " extents");
		Check(info.width == ToInt(words[7]) && info.height == ToInt(words[8]), label + " lightmap size");
		const int numStyles = ToInt(words[9]);
		Check(info.numStyles == numStyles, label + " style count");
		for (int style = 0; style < BSP_MAX_LIGHTSTYLES; ++style)
		{
			const int expected = style < numStyles ? ToInt(words[10 + style]) : -1;
			Check(info.styleOffsets[style] == expected, label + " style offset " + std::to_string(style));
		}
		if (numStyles == 0)
		{
			Check(bsp.faces[index].lightOffset == -1, label + " unlit face has no light offset");
			return;
		}

		// The generator writes a red/green gradient across the face and a blue level per style.
		for (int style = 0; style < numStyles; ++style)
		{
			const size_t first = static_cast<size_t>(info.styleOffsets[style]);
			const size_t last = first + (static_cast<size_t>(info.width) * info.height - 1) * 3;
			const uint8_t blue = static_cast<uint8_t>(64 + 96 * style);
			Check(bsp.lighting[first] == 0 && bsp.lighting[first + 1] == 0 && bsp.lighting[first + 2] == blue, label + " first luxel");
			Check(bsp.lighting[last] == 255 && bsp.lighting[last + 1] == 255 && bsp.lighting[last + 2] == blue, label + " last luxel");
		}
	}

	void CheckFaceVertices(const BspFile& bsp, const std::vector<std::string>& words)
	{
		const size_t index = static_cast<size_t>(ToInt(words[1]));
		const std::string label = "face " + words[1] + " vertices";
		std::vector<BspVec3> vertices;
		if (!GetBspFaceVertices(bsp, index, vertices) || vertices.size() * 3 != words.size() - 2)
		{
			Check(false, label + " resolve");
			return;
		}
		bool same = true;
		for (size_t i = 0; i < vertices.size(); ++i)
		{
			same = same && vertices[i].x == ToFloat(words[2 + i * 3]) && vertices[i].y == ToFloat(words[3 + i * 3]) && vertices[i].z == ToFloat(words[4 + i * 3]);
		}
		Check(same, label + " positions and order");

		// Every vertex lies on the face plane, and the winding agrees with the plane and side.
		const BspFace& face = bsp.faces[index];
		const BspPlane& plane = bsp.planes[face.planeNum];
		bool onPlane = true;
		for (const BspVec3& v : vertices)
		{
			onPlane = onPlane && std::fabs(Dot(v, plane.normal) - plane.dist) < 0.01f;
		}
		Check(onPlane, label + " on plane");
		const BspVec3 windingNormal = Cross(Sub(vertices[0], vertices[1]), Sub(vertices[2], vertices[1]));
		const float facing = Dot(windingNormal, plane.normal) * (face.side ? -1.0f : 1.0f);
		Check(facing > 0.0f, label + " winding matches side");
	}

	void CheckPvs(const BspFile& bsp, const std::vector<std::string>& words)
	{
		const size_t leaf = static_cast<size_t>(ToInt(words[1]));
		std::vector<uint8_t> row;
		const bool ok = DecompressBspPVS(bsp, leaf, row);
		std::string hex;
		for (uint8_t b : row)
		{
			char buffer[3];
			std::snprintf(buffer, sizeof(buffer), "%02x", b);
			hex += buffer;
		}
		Check(ok && hex == words[2], "pvs leaf " + words[1] + " got " + hex);
	}

	void CheckLeafAt(const BspFile& bsp, const std::vector<std::string>& words)
	{
		const BspVec3 point = { ToFloat(words[2]), ToFloat(words[3]), ToFloat(words[4]) };
		const std::optional<int32_t> leaf = FindBspLeaf(bsp, point, static_cast<size_t>(ToInt(words[1])));
		Check(leaf && *leaf == ToInt(words[5]), "leaf at model " + words[1] + " (" + words[2] + " " + words[3] + " " + words[4] + ")");
	}

	void CheckContents(const BspFile& bsp, const std::vector<std::string>& words)
	{
		const BspVec3 point = { ToFloat(words[3]), ToFloat(words[4]), ToFloat(words[5]) };
		const std::optional<int32_t> contents = GetBspHullPointContents(bsp, ToInt(words[1]), point, static_cast<size_t>(ToInt(words[2])));
		Check(contents && *contents == ToInt(words[6]),
			"contents hull " + words[1] + " model " + words[2] + " (" + words[3] + " " + words[4] + " " + words[5] + ")");
	}

	void CheckEntities(const BspFile& bsp)
	{
		// The ten below, the class default ones (crowbar, scripted_sequence and its trigger), then
		// the entity system's trigger, multi_manager, relay, two sprites, FGD monster and
		// game_spinner. A map written with --second-map has an info_landmark and a
		// trigger_changelevel after them. Last come the combat test entities: a target, the
		// pistol and a clip of ammo.
		const bool linked = bsp.entities.size() == 25;
		if (bsp.entities.size() != 23 && !linked)
		{
			Check(false, "entity count");
			return;
		}
		const BspEntity& world = bsp.entities[0];
		auto equals = [](const BspEntity& entity, const char* key, const char* value)
			{
				const std::string* found = entity.Find(key);
				return found && *found == value;
			};
		Check(equals(world, "classname", "worldspawn"), "worldspawn classname");
		Check(equals(world, "wad", "\\oldsrc\\test\\oldsrc_test.wad"), "worldspawn wad");
		Check(equals(world, "skyname", "oldsrc_testsky"), "worldspawn skyname");
		Check(equals(world, "message", "Box room {test}"), "braces inside quotes");
		Check(world.Find("missing") == nullptr, "missing key");
		Check(equals(bsp.entities[1], "classname", "info_player_start") && equals(bsp.entities[1], "origin", "-320 0 37"), "player start");
		Check(equals(bsp.entities[2], "classname", "light") && equals(bsp.entities[2], "_light", "255 240 200 300"), "light");
		Check(equals(bsp.entities[3], "classname", "func_door") && equals(bsp.entities[3], "model", "*1") &&
			equals(bsp.entities[3], "angle", "90"), "func_door");
		Check(equals(bsp.entities[4], "classname", "func_wall_toggle") && equals(bsp.entities[4], "model", "*2"), "fence func_wall_toggle");
		Check(equals(bsp.entities[5], "style", "32") && equals(bsp.entities[6], "spawnflags", "1"), "styled lights");
		Check(equals(bsp.entities[7], "classname", "cycler") && equals(bsp.entities[7], "model", "models/oldsrc_test.mdl") &&
			equals(bsp.entities[7], "sequence", "1"), "cycler");
		Check(equals(bsp.entities[8], "skin", "1") && equals(bsp.entities[8], "body", "1") && equals(bsp.entities[8], "framerate", "0.5"),
			"second cycler");
		Check(equals(bsp.entities[9], "classname", "monster_scientist") && bsp.entities[9].Find("model") == nullptr &&
			equals(bsp.entities[9], "body", "-1"), "monster without a model");
		Check(equals(bsp.entities[10], "classname", "weapon_crowbar") && bsp.entities[10].Find("model") == nullptr, "weapon without a model");
		Check(equals(bsp.entities[11], "classname", "scripted_sequence") && equals(bsp.entities[11], "m_iszEntity", "sci") &&
			equals(bsp.entities[11], "m_iszPlay", "wave"), "scripted_sequence");
		Check(equals(bsp.entities[12], "classname", "trigger_once") && equals(bsp.entities[12], "target", "sci_script"),
			"trigger_once of the scripted_sequence");
		Check(equals(bsp.entities[13], "classname", "trigger_once") && equals(bsp.entities[13], "target", "mm"), "trigger_once");
		Check(equals(bsp.entities[18], "classname", "monster_oldsrc_test") && bsp.entities[18].Find("model") == nullptr,
			"FGD monster without a model");
		Check(equals(bsp.entities[19], "classname", "game_spinner"), "game_spinner");
		const size_t combat = linked ? 22 : 20;
		Check(equals(bsp.entities[combat], "classname", "game_target") && equals(bsp.entities[combat], "angles", "0 180 0"), "combat target");
		Check(equals(bsp.entities[combat + 1], "classname", "weapon_9mmhandgun") && equals(bsp.entities[combat + 2], "classname", "ammo_9mmclip"),
			"combat pickups");
		if (linked)
		{
			Check(equals(bsp.entities[20], "classname", "info_landmark") && equals(bsp.entities[20], "targetname", "box_link"), "info_landmark");
			Check(equals(bsp.entities[21], "classname", "trigger_changelevel") && equals(bsp.entities[21], "landmark", "box_link") &&
				bsp.entities[21].Find("map") != nullptr, "trigger_changelevel");
		}

		// Tokenizer edge cases that the map does not contain.
		std::vector<BspEntity> entities;
		Check(ParseBspEntities("", entities) && entities.empty(), "empty entity text");
		Check(ParseBspEntities("// comment\n{ classname worldspawn \"a\" \"\" }", entities) && entities.size() == 1 &&
			entities[0].keyValues.size() == 2 && entities[0].keyValues[1].second.empty(), "bare words, comment, empty value");
		Check(ParseBspEntities("{\"a\" \"1\" \"a\" \"2\"}{}", entities) && entities.size() == 2 &&
			entities[0].keyValues.size() == 2 && *entities[0].Find("a") == "1", "duplicate keys keep order");
		Check(!ParseBspEntities("{ \"a\" \"unterminated }", entities), "unterminated quote rejected");
		Check(!ParseBspEntities("{ \"a\" \"1\"", entities), "missing closing brace rejected");
		Check(!ParseBspEntities("{ \"a\" }", entities), "key without value rejected");
		Check(!ParseBspEntities("\"a\" \"1\"", entities), "key outside entity rejected");
		Check(!ParseBspEntities("{ { } }", entities), "nested brace rejected");
	}

	void CheckStructure(const BspFile& bsp)
	{
		// Cross references the generator promises, checked from the parsed data.
		bool ok = true;
		for (const BspNode& node : bsp.nodes)
		{
			ok = ok && static_cast<size_t>(node.planeNum) < bsp.planes.size() &&
				static_cast<size_t>(node.firstFace) + node.numFaces <= bsp.faces.size();
		}
		Check(ok, "node references");
		ok = true;
		for (const BspLeaf& leaf : bsp.leafs)
		{
			ok = ok && static_cast<size_t>(leaf.firstMarkSurface) + leaf.numMarkSurfaces <= bsp.markSurfaces.size();
		}
		Check(ok, "leaf marksurface ranges");
		ok = true;
		for (uint16_t mark : bsp.markSurfaces)
		{
			ok = ok && mark < bsp.models[0].numFaces;
		}
		Check(ok, "marksurfaces reference world faces");
		ok = true;
		for (const BspTexInfo& texInfo : bsp.texInfos)
		{
			if (texInfo.mipTex < 0 || static_cast<size_t>(texInfo.mipTex) >= bsp.textures.size())
			{
				ok = false;
				continue;
			}
			const BspMipTexture& texture = bsp.textures[texInfo.mipTex];
			ok = ok && ((texture.name == "sky") == ((texInfo.flags & 1) != 0));
		}
		Check(ok, "texinfo textures and sky flag");
		Check(bsp.leafs[0].contents == BSP_CONTENTS_SOLID, "leaf 0 solid");
		Check(bsp.models[0].visLeafs == 40 && bsp.models[0].firstFace == 0, "world model");
		Check(bsp.models[0].mins.x == -640.0f && bsp.models[0].maxs.z == 128.0f, "world bounds");
		Check(bsp.models[1].firstFace == bsp.models[0].numFaces && bsp.models[1].numFaces == 6, "func_wall model faces");
		Check(bsp.edges[0].v[0] == 0 && bsp.edges[0].v[1] == 0, "reserved edge 0");

		// Leaf 0 sees everything; rows outside the leaf range are rejected.
		std::vector<uint8_t> row;
		Check(DecompressBspPVS(bsp, 0, row) && row.size() == 5 && row[0] == 0xff && row[4] == 0xff, "leaf 0 sees all");
		Check(!DecompressBspPVS(bsp, bsp.leafs.size(), row), "pvs leaf out of range");
		BspFaceLightmapInfo info;
		Check(!GetBspFaceLightmapInfo(bsp, bsp.faces.size(), info), "face out of range");
		Check(!GetBspHullPointContents(bsp, 4, {}, 0) && !FindBspLeaf(bsp, {}, bsp.models.size()), "hull and model out of range");
	}

	// Runs every helper over the whole file; used on corrupted inputs, where only invariants hold.
	void Exercise(const BspFile& bsp)
	{
		std::vector<BspVec3> vertices;
		for (size_t i = 0; i < bsp.faces.size(); ++i)
		{
			GetBspFaceVertices(bsp, i, vertices);
			BspFaceLightmapInfo info;
			if (GetBspFaceLightmapInfo(bsp, i, info))
			{
				for (int style = 0; style < info.numStyles; ++style)
				{
					const uint64_t end = static_cast<uint64_t>(info.styleOffsets[style]) + static_cast<uint64_t>(info.width) * info.height * 3;
					Check(info.styleOffsets[style] >= 0 && end <= bsp.lighting.size(), "fuzz: style offset inside lighting");
				}
			}
		}
		std::vector<uint8_t> row;
		for (size_t i = 0; i < bsp.leafs.size(); ++i)
		{
			if (DecompressBspPVS(bsp, i, row))
			{
				Check(row.size() == (static_cast<size_t>(bsp.models[0].visLeafs) + 7) / 8, "fuzz: pvs row size");
			}
		}
		const BspVec3 points[] = { { 0, 0, 64 }, { 130, 0, 50 }, { -1000, 5, 5 }, { 639, 127, 1 } };
		for (size_t model = 0; model < bsp.models.size(); ++model)
		{
			for (const BspVec3& point : points)
			{
				const std::optional<int32_t> leaf = FindBspLeaf(bsp, point, model);
				Check(!leaf || static_cast<size_t>(*leaf) < bsp.leafs.size(), "fuzz: leaf in range");
				for (int hull = 0; hull < BSP_MAX_HULLS; ++hull)
				{
					GetBspHullPointContents(bsp, hull, point, model);
				}
			}
		}
	}

	void Truncations(const std::vector<uint8_t>& file)
	{
		// The models lump runs to the end of the file, so every shorter buffer must be rejected.
		int accepted = 0;
		for (size_t length = 0; length < file.size(); ++length)
		{
			std::vector<uint8_t> copy(file.begin(), file.begin() + length);
			if (std::optional<BspFile> bsp = ParseBsp(copy.data(), copy.size()))
			{
				++accepted;
				Exercise(*bsp);
			}
		}
		Check(accepted == 0, "truncated files rejected (" + std::to_string(accepted) + " accepted)");

		// Shrink each lump's length in the header to every shorter value.
		int lumpParses = 0;
		for (int lump = 0; lump < BSP_NUM_LUMPS; ++lump)
		{
			int32_t original;
			std::memcpy(&original, file.data() + 8 + lump * 8, 4);
			std::vector<uint8_t> copy = file;
			for (int32_t length = 0; length < original; ++length)
			{
				std::memcpy(copy.data() + 8 + lump * 8, &length, 4);
				if (std::optional<BspFile> bsp = ParseBsp(copy.data(), copy.size()))
				{
					++lumpParses;
					Exercise(*bsp);
				}
			}
		}
		std::printf("truncation: %zu file lengths, lump shrinks parsed %d times without crashing\n", file.size(), lumpParses);
	}

	void ByteFlips(const std::vector<uint8_t>& file, int iterations)
	{
		std::mt19937 random(20261216u);
		std::uniform_int_distribution<size_t> anyByte(0, file.size() - 1);
		std::uniform_int_distribution<size_t> headerByte(0, 4 + BSP_NUM_LUMPS * 8 - 1);
		std::uniform_int_distribution<int> flipCount(1, 8);
		std::uniform_int_distribution<int> byteValue(0, 255);
		int parsed = 0;
		for (int i = 0; i < iterations; ++i)
		{
			std::vector<uint8_t> copy = file;
			const int flips = flipCount(random);
			for (int f = 0; f < flips; ++f)
			{
				// A quarter of the flips hit the header, where they move whole lumps around.
				const size_t at = (random() % 4 == 0) ? headerByte(random) : anyByte(random);
				copy[at] = (random() % 2) ? static_cast<uint8_t>(copy[at] ^ (1u << (random() % 8))) : static_cast<uint8_t>(byteValue(random));
			}
			if (std::optional<BspFile> bsp = ParseBsp(copy.data(), copy.size()))
			{
				++parsed;
				Exercise(*bsp);
			}
		}
		std::printf("byte flips: %d corrupted copies, %d still parsed, no crash\n", iterations, parsed);
	}
}

int main(int argc, char** argv)
{
	if (argc < 3)
	{
		std::printf("usage: BspParseTest <test_box.bsp> <test_box.manifest.txt>\n");
		return 2;
	}
	std::vector<uint8_t> file;
	if (!ReadFile(argv[1], file))
	{
		std::printf("cannot read %s\n", argv[1]);
		return 2;
	}
	const auto manifest = ReadManifest(argv[2]);
	if (manifest.empty())
	{
		std::printf("cannot read %s\n", argv[2]);
		return 2;
	}

	std::string error;
	const std::optional<BspFile> bsp = ParseBsp(file.data(), file.size(), &error);
	if (!bsp)
	{
		std::printf("FAIL: parse: %s\n", error.c_str());
		return 1;
	}

	for (const auto& words : manifest)
	{
		if (words[0] == "count") CheckCounts(*bsp, words);
		else if (words[0] == "texture") CheckTexture(*bsp, words);
		else if (words[0] == "face") CheckFace(*bsp, words);
		else if (words[0] == "facevertices") CheckFaceVertices(*bsp, words);
		else if (words[0] == "pvs") CheckPvs(*bsp, words);
		else if (words[0] == "leafat") CheckLeafAt(*bsp, words);
		else if (words[0] == "contents") CheckContents(*bsp, words);
		else Check(false, "unknown manifest line " + words[0]);
	}
	Check(CountWhere(manifest, "face") == bsp->faces.size(), "manifest covers every face");
	Check(CountWhere(manifest, "pvs") == static_cast<size_t>(bsp->models[0].visLeafs), "manifest covers every visible leaf");
	CheckEntities(*bsp);
	CheckStructure(*bsp);
	Exercise(*bsp);

	// Version and header sanity.
	{
		std::vector<uint8_t> copy = file;
		copy[0] = 29;
		Check(!ParseBsp(copy.data(), copy.size(), &error), "wrong version rejected");
		Check(!ParseBsp(nullptr, 0, &error), "null buffer rejected");
	}

	const int checksBeforeFuzz = g_Checks;
	Truncations(file);
	ByteFlips(file, argc > 3 ? std::atoi(argv[3]) : 5000);

	std::printf("%d checks on the map (%d with fuzz invariants), %d failures\n", checksBeforeFuzz, g_Checks, g_Failures);
	std::printf(g_Failures == 0 ? "PASS\n" : "FAIL\n");
	return g_Failures == 0 ? 0 : 1;
}
