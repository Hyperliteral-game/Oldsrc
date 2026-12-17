#include "BspGS.h"

#include <cmath>
#include <cstring>
#include <limits>

namespace
{
	constexpr size_t BSP_HEADER_SIZE = 4 + BSP_NUM_LUMPS * 8;
	constexpr size_t PLANE_SIZE = 20;
	constexpr size_t VERTEX_SIZE = 12;
	constexpr size_t NODE_SIZE = 24;
	constexpr size_t TEXINFO_SIZE = 40;
	constexpr size_t FACE_SIZE = 20;
	constexpr size_t CLIPNODE_SIZE = 8;
	constexpr size_t LEAF_SIZE = 28;
	constexpr size_t MARKSURFACE_SIZE = 2;
	constexpr size_t EDGE_SIZE = 4;
	constexpr size_t SURFEDGE_SIZE = 4;
	constexpr size_t MODEL_SIZE = 64;
	constexpr size_t MIPTEX_HEADER_SIZE = 40;
	// Larger textures do not exist in GoldSrc content; the cap keeps size math far from overflow.
	constexpr uint32_t MAX_TEXTURE_DIMENSION = 4096;

	// Little-endian reads through memcpy: the buffer has no alignment guarantee.
	template <typename T>
	T ReadValue(const uint8_t* p)
	{
		T value;
		std::memcpy(&value, p, sizeof(T));
		return value;
	}

	BspVec3 ReadVec3(const uint8_t* p)
	{
		return { ReadValue<float>(p), ReadValue<float>(p + 4), ReadValue<float>(p + 8) };
	}

	struct LumpView
	{
		const uint8_t* data = nullptr;
		size_t size = 0;
	};

	bool Fail(std::string* outError, const std::string& message)
	{
		if (outError)
		{
			*outError = message;
		}
		return false;
	}

	// Splits a lump into fixed-size records; a lump that is not a whole number of records is corrupt.
	template <typename T, typename ReadFn>
	bool ReadRecords(const LumpView& lump, size_t recordSize, const char* name, std::vector<T>& out, ReadFn readFn, std::string* outError)
	{
		if (lump.size % recordSize != 0)
		{
			return Fail(outError, std::string(name) + " lump size is not a multiple of the record size");
		}
		const size_t count = lump.size / recordSize;
		out.resize(count);
		for (size_t i = 0; i < count; ++i)
		{
			out[i] = readFn(lump.data + i * recordSize);
		}
		return true;
	}

	bool ParseTextures(const LumpView& lump, BspFile& bsp, std::string* outError)
	{
		// Some compilers write an empty lump for maps without textures.
		if (lump.size == 0)
		{
			return true;
		}
		if (lump.size < 4)
		{
			return Fail(outError, "textures lump too small for its count");
		}
		const int32_t count = ReadValue<int32_t>(lump.data);
		if (count < 0 || static_cast<uint64_t>(count) * 4 + 4 > lump.size)
		{
			return Fail(outError, "textures lump count out of range");
		}

		bsp.textures.resize(static_cast<size_t>(count));
		bsp.textureOffsets.resize(static_cast<size_t>(count));
		for (int32_t i = 0; i < count; ++i)
		{
			const int32_t offset = ReadValue<int32_t>(lump.data + 4 + static_cast<size_t>(i) * 4);
			bsp.textureOffsets[i] = offset;
			// -1 marks a texture the compiler could not find; the engine substitutes a default.
			if (offset == -1)
			{
				continue;
			}
			if (offset < 0 || static_cast<uint64_t>(offset) + MIPTEX_HEADER_SIZE > lump.size)
			{
				return Fail(outError, "miptex offset out of range");
			}

			const uint8_t* mipTex = lump.data + offset;
			const size_t available = lump.size - static_cast<size_t>(offset);
			BspMipTexture& texture = bsp.textures[i];

			size_t nameLength = 0;
			while (nameLength < 16 && mipTex[nameLength] != '\0')
			{
				++nameLength;
			}
			texture.name.assign(reinterpret_cast<const char*>(mipTex), nameLength);
			texture.width = ReadValue<uint32_t>(mipTex + 16);
			texture.height = ReadValue<uint32_t>(mipTex + 20);
			// The renderer and lightmap code assume multiples of 16 (the engine rejects anything else).
			if (texture.width == 0 || texture.height == 0 ||
				texture.width > MAX_TEXTURE_DIMENSION || texture.height > MAX_TEXTURE_DIMENSION ||
				(texture.width % 16) != 0 || (texture.height % 16) != 0)
			{
				return Fail(outError, "miptex has invalid dimensions");
			}

			uint32_t mipOffsets[BSP_MIP_LEVELS];
			int zeroOffsets = 0;
			for (int m = 0; m < BSP_MIP_LEVELS; ++m)
			{
				mipOffsets[m] = ReadValue<uint32_t>(mipTex + 24 + m * 4);
				zeroOffsets += (mipOffsets[m] == 0) ? 1 : 0;
			}
			// All-zero offsets mean the pixels are in a WAD named by the worldspawn "wad" key.
			if (zeroOffsets == BSP_MIP_LEVELS)
			{
				continue;
			}
			if (zeroOffsets != 0)
			{
				return Fail(outError, "miptex mixes embedded and external mip levels");
			}

			size_t paletteStart = 0;
			for (int m = 0; m < BSP_MIP_LEVELS; ++m)
			{
				const size_t mipSize = static_cast<size_t>(texture.width >> m) * (texture.height >> m);
				if (mipOffsets[m] < MIPTEX_HEADER_SIZE || static_cast<uint64_t>(mipOffsets[m]) + mipSize > available)
				{
					return Fail(outError, "miptex mip level out of range");
				}
				texture.mips[m].assign(mipTex + mipOffsets[m], mipTex + mipOffsets[m] + mipSize);
				paletteStart = mipOffsets[m] + mipSize;
			}

			// The palette follows the last mip: a 16-bit colour count, then RGB triplets.
			if (static_cast<uint64_t>(paletteStart) + 2 > available)
			{
				return Fail(outError, "miptex palette count out of range");
			}
			const uint16_t paletteCount = ReadValue<uint16_t>(mipTex + paletteStart);
			if (paletteCount == 0 || paletteCount > 256 ||
				static_cast<uint64_t>(paletteStart) + 2 + static_cast<uint64_t>(paletteCount) * 3 > available)
			{
				return Fail(outError, "miptex palette out of range");
			}
			const uint8_t* palette = mipTex + paletteStart + 2;
			texture.palette.assign(palette, palette + static_cast<size_t>(paletteCount) * 3);
			texture.embedded = true;
		}
		return true;
	}

	double PlaneDistance(const BspPlane& plane, const BspVec3& point)
	{
		// Axial planes skip the dot product, matching how the engine classifies points.
		switch (plane.type)
		{
		case 0: return static_cast<double>(point.x) - plane.dist;
		case 1: return static_cast<double>(point.y) - plane.dist;
		case 2: return static_cast<double>(point.z) - plane.dist;
		default:
			return static_cast<double>(plane.normal.x) * point.x +
				static_cast<double>(plane.normal.y) * point.y +
				static_cast<double>(plane.normal.z) * point.z - plane.dist;
		}
	}

	bool IsSpace(char c)
	{
		return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v';
	}

	// Entity text tokenizer following the engine's parser: quoted strings, bare words,
	// braces as single-character tokens and // line comments.
	struct EntityTokenizer
	{
		const std::string& text;
		size_t pos = 0;

		enum class Result { Token, End, Error };

		Result Next(std::string& token, bool& quoted)
		{
			token.clear();
			quoted = false;
			for (;;)
			{
				while (pos < text.size() && IsSpace(text[pos]))
				{
					++pos;
				}
				if (pos + 1 < text.size() && text[pos] == '/' && text[pos + 1] == '/')
				{
					while (pos < text.size() && text[pos] != '\n')
					{
						++pos;
					}
					continue;
				}
				break;
			}
			if (pos >= text.size())
			{
				return Result::End;
			}

			const char c = text[pos];
			if (c == '"')
			{
				const size_t close = text.find('"', pos + 1);
				if (close == std::string::npos)
				{
					return Result::Error;
				}
				token.assign(text, pos + 1, close - pos - 1);
				pos = close + 1;
				quoted = true;
				return Result::Token;
			}
			if (c == '{' || c == '}')
			{
				token.assign(1, c);
				++pos;
				return Result::Token;
			}
			while (pos < text.size() && !IsSpace(text[pos]) && text[pos] != '"' && text[pos] != '{' && text[pos] != '}')
			{
				++pos;
				token.push_back(text[pos - 1]);
			}
			return Result::Token;
		}
	};
}

const std::string* BspEntity::Find(const std::string& key) const
{
	for (const auto& keyValue : keyValues)
	{
		if (keyValue.first == key)
		{
			return &keyValue.second;
		}
	}
	return nullptr;
}

bool ParseBspEntities(const std::string& text, std::vector<BspEntity>& outEntities, std::string* outError)
{
	outEntities.clear();
	EntityTokenizer tokenizer{ text };
	std::string token;
	bool quoted = false;

	for (;;)
	{
		EntityTokenizer::Result result = tokenizer.Next(token, quoted);
		if (result == EntityTokenizer::Result::End)
		{
			return true;
		}
		if (result == EntityTokenizer::Result::Error)
		{
			return Fail(outError, "unterminated quote in entity text");
		}
		if (quoted || token != "{")
		{
			return Fail(outError, "expected '{' at entity start");
		}

		BspEntity entity;
		for (;;)
		{
			result = tokenizer.Next(token, quoted);
			if (result != EntityTokenizer::Result::Token)
			{
				return Fail(outError, "entity text ended inside an entity");
			}
			if (!quoted && token == "}")
			{
				break;
			}
			if (!quoted && token == "{")
			{
				return Fail(outError, "unexpected '{' inside an entity");
			}
			std::string key = token;

			result = tokenizer.Next(token, quoted);
			if (result != EntityTokenizer::Result::Token)
			{
				return Fail(outError, "entity text ended before a value");
			}
			if (!quoted && (token == "}" || token == "{"))
			{
				return Fail(outError, "entity key without a value");
			}
			entity.keyValues.emplace_back(std::move(key), token);
		}
		outEntities.push_back(std::move(entity));
	}
}

std::optional<BspFile> ParseBsp(const uint8_t* data, size_t size, std::string* outError)
{
	if (!data || size < BSP_HEADER_SIZE)
	{
		Fail(outError, "file too small for a BSP header");
		return std::nullopt;
	}
	const int32_t version = ReadValue<int32_t>(data);
	if (version != BSP_VERSION)
	{
		Fail(outError, "unsupported BSP version " + std::to_string(version));
		return std::nullopt;
	}

	LumpView lumps[BSP_NUM_LUMPS];
	for (int i = 0; i < BSP_NUM_LUMPS; ++i)
	{
		const int32_t offset = ReadValue<int32_t>(data + 4 + i * 8);
		const int32_t length = ReadValue<int32_t>(data + 8 + i * 8);
		if (offset < 0 || length < 0 || static_cast<uint64_t>(offset) + static_cast<uint64_t>(length) > size)
		{
			Fail(outError, "lump " + std::to_string(i) + " out of file bounds");
			return std::nullopt;
		}
		lumps[i] = { data + offset, static_cast<size_t>(length) };
	}

	BspFile bsp;

	// The entity lump is NUL-terminated text; anything after the terminator is padding.
	{
		const LumpView& lump = lumps[BSP_LUMP_ENTITIES];
		const char* text = reinterpret_cast<const char*>(lump.data);
		size_t length = 0;
		while (length < lump.size && text[length] != '\0')
		{
			++length;
		}
		bsp.entityText.assign(text, length);
		if (!ParseBspEntities(bsp.entityText, bsp.entities, outError))
		{
			return std::nullopt;
		}
	}

	const bool ok =
		ReadRecords(lumps[BSP_LUMP_PLANES], PLANE_SIZE, "planes", bsp.planes, [](const uint8_t* p)
			{
				BspPlane plane;
				plane.normal = ReadVec3(p);
				plane.dist = ReadValue<float>(p + 12);
				plane.type = ReadValue<int32_t>(p + 16);
				return plane;
			}, outError) &&
		ParseTextures(lumps[BSP_LUMP_TEXTURES], bsp, outError) &&
		ReadRecords(lumps[BSP_LUMP_VERTICES], VERTEX_SIZE, "vertices", bsp.vertices, ReadVec3, outError) &&
		ReadRecords(lumps[BSP_LUMP_NODES], NODE_SIZE, "nodes", bsp.nodes, [](const uint8_t* p)
			{
				BspNode node;
				node.planeNum = ReadValue<int32_t>(p);
				for (int i = 0; i < 2; ++i) node.children[i] = ReadValue<int16_t>(p + 4 + i * 2);
				for (int i = 0; i < 3; ++i) node.mins[i] = ReadValue<int16_t>(p + 8 + i * 2);
				for (int i = 0; i < 3; ++i) node.maxs[i] = ReadValue<int16_t>(p + 14 + i * 2);
				node.firstFace = ReadValue<uint16_t>(p + 20);
				node.numFaces = ReadValue<uint16_t>(p + 22);
				return node;
			}, outError) &&
		ReadRecords(lumps[BSP_LUMP_TEXINFO], TEXINFO_SIZE, "texinfo", bsp.texInfos, [](const uint8_t* p)
			{
				BspTexInfo texInfo;
				for (int i = 0; i < 8; ++i) texInfo.vecs[i / 4][i % 4] = ReadValue<float>(p + i * 4);
				texInfo.mipTex = ReadValue<int32_t>(p + 32);
				texInfo.flags = ReadValue<int32_t>(p + 36);
				return texInfo;
			}, outError) &&
		ReadRecords(lumps[BSP_LUMP_FACES], FACE_SIZE, "faces", bsp.faces, [](const uint8_t* p)
			{
				BspFace face;
				face.planeNum = ReadValue<uint16_t>(p);
				face.side = ReadValue<int16_t>(p + 2);
				face.firstEdge = ReadValue<int32_t>(p + 4);
				face.numEdges = ReadValue<int16_t>(p + 8);
				face.texInfo = ReadValue<int16_t>(p + 10);
				std::memcpy(face.styles, p + 12, BSP_MAX_LIGHTSTYLES);
				face.lightOffset = ReadValue<int32_t>(p + 16);
				return face;
			}, outError) &&
		ReadRecords(lumps[BSP_LUMP_CLIPNODES], CLIPNODE_SIZE, "clipnodes", bsp.clipNodes, [](const uint8_t* p)
			{
				BspClipNode clipNode;
				clipNode.planeNum = ReadValue<int32_t>(p);
				clipNode.children[0] = ReadValue<int16_t>(p + 4);
				clipNode.children[1] = ReadValue<int16_t>(p + 6);
				return clipNode;
			}, outError) &&
		ReadRecords(lumps[BSP_LUMP_LEAFS], LEAF_SIZE, "leafs", bsp.leafs, [](const uint8_t* p)
			{
				BspLeaf leaf;
				leaf.contents = ReadValue<int32_t>(p);
				leaf.visOffset = ReadValue<int32_t>(p + 4);
				for (int i = 0; i < 3; ++i) leaf.mins[i] = ReadValue<int16_t>(p + 8 + i * 2);
				for (int i = 0; i < 3; ++i) leaf.maxs[i] = ReadValue<int16_t>(p + 14 + i * 2);
				leaf.firstMarkSurface = ReadValue<uint16_t>(p + 20);
				leaf.numMarkSurfaces = ReadValue<uint16_t>(p + 22);
				std::memcpy(leaf.ambientLevel, p + 24, 4);
				return leaf;
			}, outError) &&
		ReadRecords(lumps[BSP_LUMP_MARKSURFACES], MARKSURFACE_SIZE, "marksurfaces", bsp.markSurfaces, ReadValue<uint16_t>, outError) &&
		ReadRecords(lumps[BSP_LUMP_EDGES], EDGE_SIZE, "edges", bsp.edges, [](const uint8_t* p)
			{
				BspEdge edge;
				edge.v[0] = ReadValue<uint16_t>(p);
				edge.v[1] = ReadValue<uint16_t>(p + 2);
				return edge;
			}, outError) &&
		ReadRecords(lumps[BSP_LUMP_SURFEDGES], SURFEDGE_SIZE, "surfedges", bsp.surfEdges, ReadValue<int32_t>, outError) &&
		ReadRecords(lumps[BSP_LUMP_MODELS], MODEL_SIZE, "models", bsp.models, [](const uint8_t* p)
			{
				BspModel model;
				model.mins = ReadVec3(p);
				model.maxs = ReadVec3(p + 12);
				model.origin = ReadVec3(p + 24);
				for (int i = 0; i < BSP_MAX_HULLS; ++i) model.headNode[i] = ReadValue<int32_t>(p + 36 + i * 4);
				model.visLeafs = ReadValue<int32_t>(p + 52);
				model.firstFace = ReadValue<int32_t>(p + 56);
				model.numFaces = ReadValue<int32_t>(p + 60);
				return model;
			}, outError);
	if (!ok)
	{
		return std::nullopt;
	}

	bsp.visibility.assign(lumps[BSP_LUMP_VISIBILITY].data, lumps[BSP_LUMP_VISIBILITY].data + lumps[BSP_LUMP_VISIBILITY].size);
	bsp.lighting.assign(lumps[BSP_LUMP_LIGHTING].data, lumps[BSP_LUMP_LIGHTING].data + lumps[BSP_LUMP_LIGHTING].size);

	// Every map has the world as model 0; the helpers rely on it.
	if (bsp.models.empty())
	{
		Fail(outError, "BSP has no models");
		return std::nullopt;
	}
	return bsp;
}

bool GetBspFaceVertices(const BspFile& bsp, size_t faceIndex, std::vector<BspVec3>& outVertices)
{
	outVertices.clear();
	if (faceIndex >= bsp.faces.size())
	{
		return false;
	}
	const BspFace& face = bsp.faces[faceIndex];
	if (face.firstEdge < 0 || face.numEdges < 0 ||
		static_cast<uint64_t>(face.firstEdge) + static_cast<uint64_t>(face.numEdges) > bsp.surfEdges.size())
	{
		return false;
	}

	outVertices.reserve(static_cast<size_t>(face.numEdges));
	for (int32_t i = 0; i < face.numEdges; ++i)
	{
		// A negative surfedge walks the edge backwards, so its second vertex starts it.
		const int64_t surfEdge = bsp.surfEdges[static_cast<size_t>(face.firstEdge) + i];
		const uint64_t edgeIndex = static_cast<uint64_t>(surfEdge < 0 ? -surfEdge : surfEdge);
		if (edgeIndex >= bsp.edges.size())
		{
			outVertices.clear();
			return false;
		}
		const uint16_t vertexIndex = bsp.edges[edgeIndex].v[surfEdge < 0 ? 1 : 0];
		if (vertexIndex >= bsp.vertices.size())
		{
			outVertices.clear();
			return false;
		}
		outVertices.push_back(bsp.vertices[vertexIndex]);
	}
	return true;
}

bool GetBspFaceLightmapInfo(const BspFile& bsp, size_t faceIndex, BspFaceLightmapInfo& outInfo)
{
	outInfo = {};
	std::vector<BspVec3> vertices;
	if (!GetBspFaceVertices(bsp, faceIndex, vertices) || vertices.empty())
	{
		return false;
	}
	const BspFace& face = bsp.faces[faceIndex];
	if (face.texInfo < 0 || static_cast<size_t>(face.texInfo) >= bsp.texInfos.size())
	{
		return false;
	}
	const BspTexInfo& texInfo = bsp.texInfos[face.texInfo];

	double mins[2] = { std::numeric_limits<double>::max(), std::numeric_limits<double>::max() };
	double maxs[2] = { -std::numeric_limits<double>::max(), -std::numeric_limits<double>::max() };
	for (const BspVec3& v : vertices)
	{
		for (int axis = 0; axis < 2; ++axis)
		{
			// Double precision avoids off-by-one luxel counts on large coordinates, where float
			// rounding can push a value that sits exactly on a 16-unit boundary to the wrong side.
			const double value =
				static_cast<double>(v.x) * texInfo.vecs[axis][0] +
				static_cast<double>(v.y) * texInfo.vecs[axis][1] +
				static_cast<double>(v.z) * texInfo.vecs[axis][2] +
				texInfo.vecs[axis][3];
			if (value < mins[axis]) mins[axis] = value;
			if (value > maxs[axis]) maxs[axis] = value;
		}
	}

	for (int axis = 0; axis < 2; ++axis)
	{
		const double blockMin = std::floor(mins[axis] / 16.0);
		const double blockMax = std::ceil(maxs[axis] / 16.0);
		if (!std::isfinite(blockMin) || !std::isfinite(blockMax) || blockMin < -1048576.0 || blockMax > 1048576.0)
		{
			return false;
		}
		outInfo.textureMins[axis] = static_cast<int32_t>(blockMin) * 16;
		outInfo.extents[axis] = static_cast<int32_t>(blockMax - blockMin) * 16;
	}
	outInfo.width = outInfo.extents[0] / 16 + 1;
	outInfo.height = outInfo.extents[1] / 16 + 1;

	if (face.lightOffset < 0)
	{
		return true;
	}

	// Styles are packed from the front: the first 255 ends the list.
	const uint64_t styleSize = static_cast<uint64_t>(outInfo.width) * static_cast<uint64_t>(outInfo.height) * 3;
	for (int style = 0; style < BSP_MAX_LIGHTSTYLES && face.styles[style] != 255; ++style)
	{
		const uint64_t offset = static_cast<uint64_t>(face.lightOffset) + style * styleSize;
		if (offset + styleSize > bsp.lighting.size())
		{
			return false;
		}
		outInfo.styleOffsets[style] = static_cast<int32_t>(offset);
		outInfo.numStyles = style + 1;
	}
	return true;
}

bool DecompressBspPVS(const BspFile& bsp, size_t leafIndex, std::vector<uint8_t>& outRow)
{
	outRow.clear();
	if (bsp.models.empty() || leafIndex >= bsp.leafs.size() || bsp.models[0].visLeafs < 0 ||
		static_cast<size_t>(bsp.models[0].visLeafs) >= bsp.leafs.size() + 1)
	{
		return false;
	}
	const size_t visLeafs = static_cast<size_t>(bsp.models[0].visLeafs);
	const size_t rowSize = (visLeafs + 7) >> 3;

	// Leaf 0 (the shared solid leaf) and leaves without data see everything, as in the engine.
	const int32_t visOffset = bsp.leafs[leafIndex].visOffset;
	if (leafIndex == 0 || visOffset < 0 || bsp.visibility.empty())
	{
		outRow.assign(rowSize, 0xff);
		if (visLeafs & 7)
		{
			outRow.back() = static_cast<uint8_t>((1u << (visLeafs & 7)) - 1);
		}
		return true;
	}
	if (static_cast<size_t>(visOffset) >= bsp.visibility.size())
	{
		return false;
	}

	// Run-length coding of zero bytes only: a 0 byte is followed by the number of zero bytes.
	outRow.reserve(rowSize);
	size_t in = static_cast<size_t>(visOffset);
	while (outRow.size() < rowSize)
	{
		if (in >= bsp.visibility.size())
		{
			outRow.clear();
			return false;
		}
		const uint8_t value = bsp.visibility[in++];
		if (value != 0)
		{
			outRow.push_back(value);
			continue;
		}
		if (in >= bsp.visibility.size())
		{
			outRow.clear();
			return false;
		}
		const size_t run = bsp.visibility[in++];
		// Compilers may write a run that ends past the row; the engine clips it.
		const size_t clipped = (run < rowSize - outRow.size()) ? run : rowSize - outRow.size();
		// A zero-length run adds nothing, but the input still advances, so the loop terminates.
		outRow.insert(outRow.end(), clipped, 0);
	}
	return true;
}

std::optional<int32_t> FindBspLeaf(const BspFile& bsp, const BspVec3& point, size_t modelIndex)
{
	if (modelIndex >= bsp.models.size())
	{
		return std::nullopt;
	}
	int32_t nodeIndex = bsp.models[modelIndex].headNode[0];
	// Bounded walk: a corrupt tree with a cycle must not hang the caller.
	for (size_t steps = 0; steps <= bsp.nodes.size(); ++steps)
	{
		if (nodeIndex < 0)
		{
			const int32_t leafIndex = -(nodeIndex + 1);
			if (static_cast<size_t>(leafIndex) >= bsp.leafs.size())
			{
				return std::nullopt;
			}
			return leafIndex;
		}
		if (static_cast<size_t>(nodeIndex) >= bsp.nodes.size())
		{
			return std::nullopt;
		}
		const BspNode& node = bsp.nodes[nodeIndex];
		if (node.planeNum < 0 || static_cast<size_t>(node.planeNum) >= bsp.planes.size())
		{
			return std::nullopt;
		}
		nodeIndex = PlaneDistance(bsp.planes[node.planeNum], point) >= 0.0 ? node.children[0] : node.children[1];
	}
	return std::nullopt;
}

std::optional<int32_t> GetBspHullPointContents(const BspFile& bsp, int hull, const BspVec3& point, size_t modelIndex)
{
	if (hull < 0 || hull >= BSP_MAX_HULLS || modelIndex >= bsp.models.size())
	{
		return std::nullopt;
	}
	if (hull == 0)
	{
		const std::optional<int32_t> leaf = FindBspLeaf(bsp, point, modelIndex);
		if (!leaf)
		{
			return std::nullopt;
		}
		return bsp.leafs[*leaf].contents;
	}

	int32_t nodeIndex = bsp.models[modelIndex].headNode[hull];
	for (size_t steps = 0; steps <= bsp.clipNodes.size(); ++steps)
	{
		if (nodeIndex < 0)
		{
			return nodeIndex;
		}
		if (static_cast<size_t>(nodeIndex) >= bsp.clipNodes.size())
		{
			return std::nullopt;
		}
		const BspClipNode& clipNode = bsp.clipNodes[nodeIndex];
		if (clipNode.planeNum < 0 || static_cast<size_t>(clipNode.planeNum) >= bsp.planes.size())
		{
			return std::nullopt;
		}
		nodeIndex = PlaneDistance(bsp.planes[clipNode.planeNum], point) < 0.0 ? clipNode.children[1] : clipNode.children[0];
	}
	return std::nullopt;
}
