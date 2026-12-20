#include "MdlGS.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace
{
#pragma pack(push, 1)
	struct RawStudioHeader
	{
		char id[4];       // "IDST"
		int32_t version;  // 10 for GoldSrc
		char name[64];
		int32_t length;   // Size of the whole file
		float eyePosition[3];
		float min[3];
		float max[3];
		float bbMin[3];
		float bbMax[3];
		int32_t flags;
		int32_t numBones;
		int32_t boneIndex;
		int32_t numBoneControllers;
		int32_t boneControllerIndex;
		int32_t numHitboxes;
		int32_t hitboxIndex;
		int32_t numSeq;
		int32_t seqIndex;
		int32_t numSeqGroups;
		int32_t seqGroupIndex;
		int32_t numTextures;
		int32_t textureIndex;
		int32_t textureDataIndex;
		int32_t numSkinRef;
		int32_t numSkinFamilies;
		int32_t skinIndex;
		int32_t numBodyParts;
		int32_t bodyPartIndex;
		int32_t numAttachments;
		int32_t attachmentIndex;
		int32_t soundTable;
		int32_t soundIndex;
		int32_t soundGroups;
		int32_t soundGroupIndex;
		int32_t numTransitions;
		int32_t transitionIndex;
	};

	// Header of a sequence group file (<name>01.mdl ...)
	struct RawSeqGroupHeader
	{
		char id[4];       // "IDSQ"
		int32_t version;  // 10
		char name[64];
		int32_t length;
	};

	struct RawBone
	{
		char name[32];
		int32_t parent;
		int32_t flags;
		int32_t boneController[6];
		float value[6];
		float scale[6];
	};

	struct RawBoneController
	{
		int32_t bone;
		int32_t type;
		float start;
		float end;
		int32_t rest;
		int32_t index;
	};

	struct RawHitbox
	{
		int32_t bone;
		int32_t group;
		float bbMin[3];
		float bbMax[3];
	};

	struct RawSeqDesc
	{
		char label[32];
		float fps;
		int32_t flags;
		int32_t activity;
		int32_t actWeight;
		int32_t numEvents;
		int32_t eventIndex;
		int32_t numFrames;
		int32_t numPivots;
		int32_t pivotIndex;
		int32_t motionType;
		int32_t motionBone;
		float linearMovement[3];
		int32_t autoMovePosIndex;
		int32_t autoMoveAngleIndex;
		float bbMin[3];
		float bbMax[3];
		int32_t numBlends;
		int32_t animIndex;
		int32_t blendType[2];
		float blendStart[2];
		float blendEnd[2];
		int32_t blendParent;
		int32_t seqGroup;
		int32_t entryNode;
		int32_t exitNode;
		int32_t nodeFlags;
		int32_t nextSeq;
	};

	struct RawEvent
	{
		int32_t frame;
		int32_t event;
		int32_t type;
		char options[64];
	};

	struct RawSeqGroup
	{
		char label[32];
		char name[64];
		int32_t unused1; // Runtime cache pointer in the original tools
		int32_t unused2;
	};

	struct RawTexture
	{
		char name[64];
		int32_t flags;
		int32_t width;
		int32_t height;
		int32_t index; // Offset of width * height indices followed by the 768 byte palette
	};

	struct RawBodyPart
	{
		char name[64];
		int32_t numModels;
		int32_t base;
		int32_t modelIndex;
	};

	struct RawModel
	{
		char name[64];
		int32_t type;
		float boundingRadius;
		int32_t numMesh;
		int32_t meshIndex;
		int32_t numVerts;
		int32_t vertInfoIndex;
		int32_t vertIndex;
		int32_t numNorms;
		int32_t normInfoIndex;
		int32_t normIndex;
		int32_t numGroups;
		int32_t groupIndex;
	};

	struct RawMesh
	{
		int32_t numTris;
		int32_t triIndex;
		int32_t skinRef;
		int32_t numNorms;
		int32_t normIndex;
	};

	struct RawAttachment
	{
		char name[32];
		int32_t type;
		int32_t bone;
		float origin[3];
		float vectors[3][3];
	};

	// Per bone, per blend: offsets (relative to this struct) of the compressed values of each channel
	struct RawAnim
	{
		uint16_t offset[6];
	};
#pragma pack(pop)

	static_assert(sizeof(RawStudioHeader) == 244);
	static_assert(sizeof(RawSeqGroupHeader) == 76);
	static_assert(sizeof(RawBone) == 112);
	static_assert(sizeof(RawBoneController) == 24);
	static_assert(sizeof(RawHitbox) == 32);
	static_assert(sizeof(RawSeqDesc) == 176);
	static_assert(sizeof(RawEvent) == 76);
	static_assert(sizeof(RawSeqGroup) == 104);
	static_assert(sizeof(RawTexture) == 80);
	static_assert(sizeof(RawBodyPart) == 76);
	static_assert(sizeof(RawModel) == 112);
	static_assert(sizeof(RawMesh) == 20);
	static_assert(sizeof(RawAttachment) == 88);
	static_assert(sizeof(RawAnim) == 12);

	constexpr int32_t kStudioVersion = 10;
	constexpr float kPi = 3.14159265358979323846f;

	// Bounds-checked view of one file. Offsets come straight from the file, so they are
	// signed and every range is validated before reading.
	class ByteReader
	{
	public:
		ByteReader(const uint8_t* data, size_t size) : m_data(data), m_size(data ? size : 0) {}

		size_t Size() const { return m_size; }

		bool InRange(int64_t offset, int64_t count, size_t elemSize) const
		{
			if (offset < 0 || count < 0)
			{
				return false;
			}
			const uint64_t off = static_cast<uint64_t>(offset);
			if (off > m_size)
			{
				return false;
			}
			if (elemSize != 0 && static_cast<uint64_t>(count) > (m_size - off) / elemSize)
			{
				return false;
			}
			return true;
		}

		template <class T>
		bool Read(int64_t offset, T& out) const
		{
			if (!InRange(offset, 1, sizeof(T)))
			{
				return false;
			}
			std::memcpy(&out, m_data + offset, sizeof(T));
			return true;
		}

		template <class T>
		bool ReadArray(int64_t offset, int64_t count, std::vector<T>& out) const
		{
			// Empty tables often carry a zero or stale offset, so only non-empty ranges are checked.
			if (count == 0)
			{
				out.clear();
				return true;
			}
			if (!InRange(offset, count, sizeof(T)))
			{
				return false;
			}
			out.resize(static_cast<size_t>(count));
			if (count > 0)
			{
				std::memcpy(out.data(), m_data + offset, static_cast<size_t>(count) * sizeof(T));
			}
			return true;
		}

	private:
		const uint8_t* m_data;
		size_t m_size;
	};

	bool Fail(std::string* error, const char* message)
	{
		if (error)
		{
			*error = message;
		}
		return false;
	}

	template <size_t N>
	std::string FixedString(const char (&chars)[N])
	{
		size_t len = 0;
		while (len < N && chars[len] != '\0')
		{
			++len;
		}
		return std::string(chars, len);
	}

	StudioVec3 ToVec3(const float (&v)[3])
	{
		return { v[0], v[1], v[2] };
	}

	bool ReadStudioHeader(const ByteReader& reader, RawStudioHeader& header, std::string* error)
	{
		if (!reader.Read(0, header))
		{
			return Fail(error, "file too small for studio header");
		}
		if (std::memcmp(header.id, "IDST", 4) != 0)
		{
			return Fail(error, "bad studio magic (expected IDST)");
		}
		if (header.version != kStudioVersion)
		{
			return Fail(error, "unsupported studio version (expected 10)");
		}
		// A length larger than the buffer means the file was cut short.
		if (header.length < static_cast<int32_t>(sizeof(RawStudioHeader)) ||
			static_cast<uint64_t>(header.length) > reader.Size())
		{
			return Fail(error, "studio header length does not match the buffer");
		}
		return true;
	}

	// Expands one channel of RLE compressed values (mstudioanimvalue_t) into numFrames values.
	// Each run is a header {valid, total} followed by `valid` values; frames past `valid`
	// repeat the last valid value. This matches the GoldSrc decoder for well formed data,
	// and rejects the inconsistent runs it would silently misread.
	bool DecodeAnimChannel(const ByteReader& reader, int64_t offset, int32_t numFrames, std::vector<int16_t>& out)
	{
		// First pass only walks the run headers, so a corrupt frame count cannot trigger
		// a huge allocation before the data runs out.
		int64_t pos = offset;
		int64_t covered = 0;
		while (covered < numFrames)
		{
			uint8_t run[2];
			if (!reader.Read(pos, run))
			{
				return false;
			}
			const uint8_t valid = run[0];
			const uint8_t total = run[1];
			if (total != 0 && (valid == 0 || total < valid))
			{
				return false;
			}
			if (!reader.InRange(pos, 1 + valid, sizeof(int16_t)))
			{
				return false;
			}
			covered += total;
			pos += 2 * (1 + static_cast<int64_t>(valid));
		}

		out.clear();
		out.reserve(static_cast<size_t>(numFrames));
		pos = offset;
		while (static_cast<int32_t>(out.size()) < numFrames)
		{
			uint8_t run[2];
			reader.Read(pos, run);
			const uint8_t valid = run[0];
			const uint8_t total = run[1];
			for (int k = 0; k < total && static_cast<int32_t>(out.size()) < numFrames; ++k)
			{
				const int index = (k < valid) ? k + 1 : valid;
				int16_t value = 0;
				reader.Read(pos + 2 * static_cast<int64_t>(index), value);
				out.push_back(value);
			}
			pos += 2 * (1 + static_cast<int64_t>(valid));
		}
		return true;
	}

	bool ParseAnimations(
		const ByteReader& reader,
		int64_t animIndex,
		int32_t numBones,
		StudioSequenceGS& seq)
	{
		const int64_t numAnims = static_cast<int64_t>(seq.numBlends) * numBones;
		if (!reader.InRange(animIndex, numAnims, sizeof(RawAnim)))
		{
			return false;
		}
		seq.blends.assign(static_cast<size_t>(seq.numBlends), {});
		for (int32_t b = 0; b < seq.numBlends; ++b)
		{
			seq.blends[b].resize(static_cast<size_t>(numBones));
			for (int32_t i = 0; i < numBones; ++i)
			{
				const int64_t animOffset = animIndex + (static_cast<int64_t>(b) * numBones + i) * static_cast<int64_t>(sizeof(RawAnim));
				RawAnim anim;
				reader.Read(animOffset, anim);
				for (int j = 0; j < 6; ++j)
				{
					// Offset 0 means the channel keeps the bone's default value.
					if (anim.offset[j] == 0)
					{
						continue;
					}
					if (!DecodeAnimChannel(reader, animOffset + anim.offset[j], seq.numFrames, seq.blends[b][i].channels[j]))
					{
						return false;
					}
				}
			}
		}
		seq.animLoaded = true;
		return true;
	}

	bool ParseTexturesAndSkins(const ByteReader& reader, const RawStudioHeader& header, StudioModelGS& model, std::string* error)
	{
		std::vector<RawTexture> rawTextures;
		if (header.numTextures < 0 || !reader.ReadArray(header.textureIndex, header.numTextures, rawTextures))
		{
			return Fail(error, "texture table out of range");
		}
		model.textures.resize(rawTextures.size());
		for (size_t i = 0; i < rawTextures.size(); ++i)
		{
			const RawTexture& raw = rawTextures[i];
			StudioTextureGS& tex = model.textures[i];
			tex.name = FixedString(raw.name);
			tex.flags = raw.flags;
			tex.width = raw.width;
			tex.height = raw.height;
			if (raw.width <= 0 || raw.height <= 0)
			{
				return Fail(error, "texture has invalid size");
			}
			const int64_t pixelCount = static_cast<int64_t>(raw.width) * raw.height;
			if (!reader.ReadArray(raw.index, pixelCount, tex.indices))
			{
				return Fail(error, "texture pixels out of range");
			}
			std::vector<uint8_t> palette;
			if (!reader.ReadArray(static_cast<int64_t>(raw.index) + pixelCount, 256 * 3, palette))
			{
				return Fail(error, "texture palette out of range");
			}
			std::copy(palette.begin(), palette.end(), tex.palette.begin());
		}

		if (header.numSkinRef < 0 || header.numSkinFamilies < 0)
		{
			return Fail(error, "invalid skin counts");
		}
		std::vector<int16_t> skinTable;
		const int64_t skinCount = static_cast<int64_t>(header.numSkinRef) * header.numSkinFamilies;
		if (!reader.ReadArray(header.skinIndex, skinCount, skinTable))
		{
			return Fail(error, "skin table out of range");
		}
		model.numSkinRef = header.numSkinRef;
		model.skinFamilies.assign(static_cast<size_t>(header.numSkinFamilies), {});
		for (int32_t f = 0; f < header.numSkinFamilies; ++f)
		{
			auto begin = skinTable.begin() + static_cast<ptrdiff_t>(f) * header.numSkinRef;
			model.skinFamilies[f].assign(begin, begin + header.numSkinRef);
			for (int16_t texIndex : model.skinFamilies[f])
			{
				if (texIndex < 0 || texIndex >= header.numTextures)
				{
					return Fail(error, "skin references a missing texture");
				}
			}
		}
		model.texturesLoaded = true;
		return true;
	}

	bool ParseMesh(const ByteReader& reader, const RawMesh& raw, const StudioSubModelGS& subModel, StudioMeshGS& mesh, std::string* error)
	{
		mesh.numTris = raw.numTris;
		mesh.skinRef = raw.skinRef;
		mesh.numNorms = raw.numNorms;

		// Commands: a signed vertex count (positive = strip, negative = fan, 0 = end)
		// followed by that many 4-short vertices.
		int64_t pos = raw.triIndex;
		for (;;)
		{
			int16_t count = 0;
			if (!reader.Read(pos, count))
			{
				return Fail(error, "triangle commands out of range");
			}
			pos += 2;
			if (count == 0)
			{
				break;
			}
			StudioTriCommandGS command;
			command.fan = count < 0;
			const int64_t numVerts = count < 0 ? -static_cast<int64_t>(count) : count;
			if (numVerts < 3)
			{
				return Fail(error, "triangle command with fewer than 3 vertices");
			}
			if (!reader.ReadArray(pos, numVerts, command.verts))
			{
				return Fail(error, "triangle command vertices out of range");
			}
			pos += numVerts * static_cast<int64_t>(sizeof(StudioTriVertexGS));
			for (const StudioTriVertexGS& v : command.verts)
			{
				if (v.vertIndex < 0 || static_cast<size_t>(v.vertIndex) >= subModel.vertices.size() ||
					v.normIndex < 0 || static_cast<size_t>(v.normIndex) >= subModel.normals.size())
				{
					return Fail(error, "triangle command index out of range");
				}
			}
			mesh.commands.push_back(std::move(command));
		}
		return true;
	}

	bool ParseSubModel(const ByteReader& reader, const RawModel& raw, size_t numBones, StudioSubModelGS& subModel, std::string* error)
	{
		static_assert(sizeof(StudioVec3) == 12);
		static_assert(sizeof(StudioTriVertexGS) == 8);

		subModel.name = FixedString(raw.name);
		subModel.type = raw.type;
		subModel.boundingRadius = raw.boundingRadius;
		if (raw.numVerts < 0 || raw.numNorms < 0 || raw.numMesh < 0)
		{
			return Fail(error, "invalid model counts");
		}
		if (!reader.ReadArray(raw.vertIndex, raw.numVerts, subModel.vertices) ||
			!reader.ReadArray(raw.vertInfoIndex, raw.numVerts, subModel.vertexBones) ||
			!reader.ReadArray(raw.normIndex, raw.numNorms, subModel.normals) ||
			!reader.ReadArray(raw.normInfoIndex, raw.numNorms, subModel.normalBones))
		{
			return Fail(error, "model vertex data out of range");
		}
		for (uint8_t bone : subModel.vertexBones)
		{
			if (bone >= numBones)
			{
				return Fail(error, "vertex references a missing bone");
			}
		}
		for (uint8_t bone : subModel.normalBones)
		{
			if (bone >= numBones)
			{
				return Fail(error, "normal references a missing bone");
			}
		}

		std::vector<RawMesh> rawMeshes;
		if (!reader.ReadArray(raw.meshIndex, raw.numMesh, rawMeshes))
		{
			return Fail(error, "mesh table out of range");
		}
		subModel.meshes.resize(rawMeshes.size());
		for (size_t m = 0; m < rawMeshes.size(); ++m)
		{
			if (!ParseMesh(reader, rawMeshes[m], subModel, subModel.meshes[m], error))
			{
				return false;
			}
		}
		return true;
	}

	using Quaternion = std::array<float, 4>; // x y z w

	// GoldSrc AngleQuaternion: angles are roll (X), pitch (Y), yaw (Z) in radians,
	// equivalent to the rotation Rz(yaw) * Ry(pitch) * Rx(roll).
	Quaternion AngleQuaternion(const float angles[3])
	{
		const float sy = std::sin(angles[2] * 0.5f);
		const float cy = std::cos(angles[2] * 0.5f);
		const float sp = std::sin(angles[1] * 0.5f);
		const float cp = std::cos(angles[1] * 0.5f);
		const float sr = std::sin(angles[0] * 0.5f);
		const float cr = std::cos(angles[0] * 0.5f);
		return {
			sr * cp * cy - cr * sp * sy,
			cr * sp * cy + sr * cp * sy,
			cr * cp * sy - sr * sp * cy,
			cr * cp * cy + sr * sp * sy
		};
	}

	Quaternion QuaternionSlerp(const Quaternion& p, Quaternion q, float t)
	{
		// Take the shorter arc: flip q if it is closer to -p.
		float a = 0.0f;
		float b = 0.0f;
		for (int i = 0; i < 4; ++i)
		{
			a += (p[i] - q[i]) * (p[i] - q[i]);
			b += (p[i] + q[i]) * (p[i] + q[i]);
		}
		if (a > b)
		{
			for (float& c : q)
			{
				c = -c;
			}
		}

		Quaternion result;
		const float cosom = p[0] * q[0] + p[1] * q[1] + p[2] * q[2] + p[3] * q[3];
		if ((1.0f + cosom) > 0.000001f)
		{
			float sclp;
			float sclq;
			if ((1.0f - cosom) > 0.000001f)
			{
				const float omega = std::acos(std::clamp(cosom, -1.0f, 1.0f));
				const float sinom = std::sin(omega);
				sclp = std::sin((1.0f - t) * omega) / sinom;
				sclq = std::sin(t * omega) / sinom;
			}
			else
			{
				// Nearly identical: linear interpolation avoids dividing by ~0.
				sclp = 1.0f - t;
				sclq = t;
			}
			for (int i = 0; i < 4; ++i)
			{
				result[i] = sclp * p[i] + sclq * q[i];
			}
		}
		else
		{
			// Opposite quaternions: rotate through a perpendicular one, as GoldSrc does.
			result = { -q[1], q[0], -q[3], q[2] };
			const float sclp = std::sin((1.0f - t) * (0.5f * kPi));
			const float sclq = std::sin(t * (0.5f * kPi));
			for (int i = 0; i < 3; ++i)
			{
				result[i] = sclp * p[i] + sclq * result[i];
			}
		}
		return result;
	}

	StudioMatrix3x4 QuaternionMatrix(const Quaternion& q, const float pos[3])
	{
		StudioMatrix3x4 out;
		out.m[0][0] = 1.0f - 2.0f * q[1] * q[1] - 2.0f * q[2] * q[2];
		out.m[1][0] = 2.0f * q[0] * q[1] + 2.0f * q[3] * q[2];
		out.m[2][0] = 2.0f * q[0] * q[2] - 2.0f * q[3] * q[1];
		out.m[0][1] = 2.0f * q[0] * q[1] - 2.0f * q[3] * q[2];
		out.m[1][1] = 1.0f - 2.0f * q[0] * q[0] - 2.0f * q[2] * q[2];
		out.m[2][1] = 2.0f * q[1] * q[2] + 2.0f * q[3] * q[0];
		out.m[0][2] = 2.0f * q[0] * q[2] + 2.0f * q[3] * q[1];
		out.m[1][2] = 2.0f * q[1] * q[2] - 2.0f * q[3] * q[0];
		out.m[2][2] = 1.0f - 2.0f * q[0] * q[0] - 2.0f * q[1] * q[1];
		out.m[0][3] = pos[0];
		out.m[1][3] = pos[1];
		out.m[2][3] = pos[2];
		return out;
	}

	StudioMatrix3x4 ConcatTransforms(const StudioMatrix3x4& a, const StudioMatrix3x4& b)
	{
		StudioMatrix3x4 out;
		for (int r = 0; r < 3; ++r)
		{
			for (int c = 0; c < 4; ++c)
			{
				out.m[r][c] = a.m[r][0] * b.m[0][c] + a.m[r][1] * b.m[1][c] + a.m[r][2] * b.m[2][c];
			}
			out.m[r][3] += a.m[r][3];
		}
		return out;
	}
}

bool ParseStudioModelGS(
	StudioBufferGS mainFile,
	StudioBufferGS textureFile,
	std::span<const StudioBufferGS> seqGroupFiles,
	StudioModelGS& outModel,
	std::string* error)
{
	outModel = StudioModelGS{};
	const ByteReader reader(mainFile.data, mainFile.size);

	RawStudioHeader header;
	if (!ReadStudioHeader(reader, header, error))
	{
		return false;
	}
	StudioModelGS model;
	model.name = FixedString(header.name);
	model.version = header.version;
	model.eyePosition = ToVec3(header.eyePosition);
	model.min = ToVec3(header.min);
	model.max = ToVec3(header.max);
	model.bbMin = ToVec3(header.bbMin);
	model.bbMax = ToVec3(header.bbMax);
	model.flags = header.flags;

	// Bones
	std::vector<RawBone> rawBones;
	if (!reader.ReadArray(header.boneIndex, header.numBones, rawBones))
	{
		return Fail(error, "bone table out of range");
	}
	const int32_t numBones = header.numBones;
	const int32_t numControllers = header.numBoneControllers;
	model.bones.resize(rawBones.size());
	for (size_t i = 0; i < rawBones.size(); ++i)
	{
		const RawBone& raw = rawBones[i];
		StudioBoneGS& bone = model.bones[i];
		bone.name = FixedString(raw.name);
		bone.parent = raw.parent;
		bone.flags = raw.flags;
		// Parents must come first so a single forward pass can build the hierarchy.
		if (raw.parent < -1 || raw.parent >= static_cast<int32_t>(i))
		{
			return Fail(error, "bone parent out of order");
		}
		for (int j = 0; j < 6; ++j)
		{
			bone.boneController[j] = raw.boneController[j];
			bone.value[j] = raw.value[j];
			bone.scale[j] = raw.scale[j];
			if (raw.boneController[j] < -1 || raw.boneController[j] >= numControllers)
			{
				return Fail(error, "bone references a missing controller");
			}
		}
	}

	// Bone controllers
	std::vector<RawBoneController> rawControllers;
	if (!reader.ReadArray(header.boneControllerIndex, header.numBoneControllers, rawControllers))
	{
		return Fail(error, "bone controller table out of range");
	}
	for (const RawBoneController& raw : rawControllers)
	{
		if (raw.bone < 0 || raw.bone >= numBones || raw.index < 0 || raw.index > 4)
		{
			return Fail(error, "invalid bone controller");
		}
		model.boneControllers.push_back({ raw.bone, raw.type, raw.start, raw.end, raw.rest, raw.index });
	}

	// Hitboxes
	std::vector<RawHitbox> rawHitboxes;
	if (!reader.ReadArray(header.hitboxIndex, header.numHitboxes, rawHitboxes))
	{
		return Fail(error, "hitbox table out of range");
	}
	for (const RawHitbox& raw : rawHitboxes)
	{
		if (raw.bone < 0 || raw.bone >= numBones)
		{
			return Fail(error, "hitbox references a missing bone");
		}
		model.hitboxes.push_back({ raw.bone, raw.group, ToVec3(raw.bbMin), ToVec3(raw.bbMax) });
	}

	// Sequence groups
	std::vector<RawSeqGroup> rawGroups;
	if (!reader.ReadArray(header.seqGroupIndex, header.numSeqGroups, rawGroups))
	{
		return Fail(error, "sequence group table out of range");
	}
	for (const RawSeqGroup& raw : rawGroups)
	{
		model.seqGroups.push_back({ FixedString(raw.label), FixedString(raw.name) });
	}

	// Sequences
	std::vector<RawSeqDesc> rawSeqs;
	if (!reader.ReadArray(header.seqIndex, header.numSeq, rawSeqs))
	{
		return Fail(error, "sequence table out of range");
	}
	model.sequences.resize(rawSeqs.size());
	for (size_t s = 0; s < rawSeqs.size(); ++s)
	{
		const RawSeqDesc& raw = rawSeqs[s];
		StudioSequenceGS& seq = model.sequences[s];
		seq.label = FixedString(raw.label);
		seq.fps = raw.fps;
		seq.flags = raw.flags;
		seq.activity = raw.activity;
		seq.actWeight = raw.actWeight;
		seq.numFrames = raw.numFrames;
		seq.motionType = raw.motionType;
		seq.motionBone = raw.motionBone;
		seq.linearMovement = ToVec3(raw.linearMovement);
		seq.bbMin = ToVec3(raw.bbMin);
		seq.bbMax = ToVec3(raw.bbMax);
		seq.numBlends = raw.numBlends;
		seq.animIndex = raw.animIndex;
		for (int i = 0; i < 2; ++i)
		{
			seq.blendType[i] = raw.blendType[i];
			seq.blendStart[i] = raw.blendStart[i];
			seq.blendEnd[i] = raw.blendEnd[i];
		}
		seq.blendParent = raw.blendParent;
		seq.seqGroup = raw.seqGroup;
		seq.entryNode = raw.entryNode;
		seq.exitNode = raw.exitNode;
		seq.nodeFlags = raw.nodeFlags;
		seq.nextSeq = raw.nextSeq;

		if (raw.numFrames < 1 || raw.numBlends < 1)
		{
			return Fail(error, "sequence has no frames or blends");
		}
		if (numBones > 0 && (raw.motionBone < 0 || raw.motionBone >= numBones))
		{
			return Fail(error, "sequence motion bone out of range");
		}
		if (raw.seqGroup < 0 || (raw.seqGroup > 0 && raw.seqGroup >= header.numSeqGroups))
		{
			return Fail(error, "sequence group out of range");
		}

		std::vector<RawEvent> rawEvents;
		if (!reader.ReadArray(raw.eventIndex, raw.numEvents, rawEvents))
		{
			return Fail(error, "sequence events out of range");
		}
		for (const RawEvent& ev : rawEvents)
		{
			seq.events.push_back({ ev.frame, ev.event, ev.type, FixedString(ev.options) });
		}

		if (raw.seqGroup == 0)
		{
			if (!ParseAnimations(reader, raw.animIndex, numBones, seq))
			{
				return Fail(error, "sequence animation data invalid");
			}
		}
		else if (static_cast<size_t>(raw.seqGroup) < seqGroupFiles.size() &&
			seqGroupFiles[raw.seqGroup].data && seqGroupFiles[raw.seqGroup].size > 0)
		{
			// animIndex is relative to the start of the group file.
			const ByteReader groupReader(seqGroupFiles[raw.seqGroup].data, seqGroupFiles[raw.seqGroup].size);
			RawSeqGroupHeader groupHeader;
			if (!groupReader.Read(0, groupHeader) ||
				std::memcmp(groupHeader.id, "IDSQ", 4) != 0 ||
				groupHeader.version != kStudioVersion ||
				groupHeader.length < static_cast<int32_t>(sizeof(RawSeqGroupHeader)) ||
				static_cast<uint64_t>(groupHeader.length) > groupReader.Size())
			{
				return Fail(error, "invalid sequence group file");
			}
			if (!ParseAnimations(groupReader, raw.animIndex, numBones, seq))
			{
				return Fail(error, "sequence group animation data invalid");
			}
		}
	}

	// Attachments
	std::vector<RawAttachment> rawAttachments;
	if (!reader.ReadArray(header.attachmentIndex, header.numAttachments, rawAttachments))
	{
		return Fail(error, "attachment table out of range");
	}
	for (const RawAttachment& raw : rawAttachments)
	{
		if (raw.bone < 0 || raw.bone >= numBones)
		{
			return Fail(error, "attachment references a missing bone");
		}
		StudioAttachmentGS att;
		att.name = FixedString(raw.name);
		att.type = raw.type;
		att.bone = raw.bone;
		att.origin = ToVec3(raw.origin);
		for (int i = 0; i < 3; ++i)
		{
			att.vectors[i] = ToVec3(raw.vectors[i]);
		}
		model.attachments.push_back(std::move(att));
	}

	// Textures and skins: from the main file, or from <name>T.mdl when it holds none.
	if (header.numTextures > 0)
	{
		if (!ParseTexturesAndSkins(reader, header, model, error))
		{
			return false;
		}
	}
	else if (textureFile.data && textureFile.size > 0)
	{
		const ByteReader textureReader(textureFile.data, textureFile.size);
		RawStudioHeader textureHeader;
		if (!ReadStudioHeader(textureReader, textureHeader, error))
		{
			return false;
		}
		if (!ParseTexturesAndSkins(textureReader, textureHeader, model, error))
		{
			return false;
		}
	}

	// Body parts -> models -> meshes
	std::vector<RawBodyPart> rawBodyParts;
	if (!reader.ReadArray(header.bodyPartIndex, header.numBodyParts, rawBodyParts))
	{
		return Fail(error, "body part table out of range");
	}
	model.bodyParts.resize(rawBodyParts.size());
	for (size_t p = 0; p < rawBodyParts.size(); ++p)
	{
		const RawBodyPart& raw = rawBodyParts[p];
		StudioBodyPartGS& part = model.bodyParts[p];
		part.name = FixedString(raw.name);
		part.base = raw.base;
		std::vector<RawModel> rawModels;
		if (!reader.ReadArray(raw.modelIndex, raw.numModels, rawModels))
		{
			return Fail(error, "model table out of range");
		}
		part.models.resize(rawModels.size());
		for (size_t m = 0; m < rawModels.size(); ++m)
		{
			if (!ParseSubModel(reader, rawModels[m], model.bones.size(), part.models[m], error))
			{
				return false;
			}
			if (model.texturesLoaded)
			{
				for (const StudioMeshGS& mesh : part.models[m].meshes)
				{
					if (mesh.skinRef < 0 || mesh.skinRef >= model.numSkinRef)
					{
						return Fail(error, "mesh references a missing skin");
					}
				}
			}
		}
	}

	outModel = std::move(model);
	return true;
}

bool StudioSetupBonesGS(
	const StudioModelGS& model,
	int sequence,
	float frame,
	std::vector<StudioMatrix3x4>& outBones,
	int blend,
	std::span<const float> controllers)
{
	if (sequence < 0 || static_cast<size_t>(sequence) >= model.sequences.size())
	{
		return false;
	}
	const StudioSequenceGS& seq = model.sequences[sequence];
	if (!seq.animLoaded || blend < 0 || static_cast<size_t>(blend) >= seq.blends.size())
	{
		return false;
	}
	const std::vector<StudioBoneAnimGS>& anims = seq.blends[blend];
	if (anims.size() != model.bones.size() || seq.numFrames < 1)
	{
		return false;
	}

	// The negated test also catches NaN.
	if (!(frame >= 0.0f))
	{
		frame = 0.0f;
	}
	frame = std::min(frame, static_cast<float>(seq.numFrames - 1));
	const int frame0 = static_cast<int>(frame);
	const int frame1 = std::min(frame0 + 1, seq.numFrames - 1);
	const float s = frame - static_cast<float>(frame0);

	// Controller adjustments, in radians for rotations and units for translations.
	std::vector<float> adjust(model.boneControllers.size(), 0.0f);
	for (size_t j = 0; j < model.boneControllers.size(); ++j)
	{
		const StudioBoneControllerGS& controller = model.boneControllers[j];
		if (controller.index < 0 || static_cast<size_t>(controller.index) >= controllers.size())
		{
			continue;
		}
		const float t = std::clamp(controllers[controller.index], 0.0f, 1.0f);
		const float value = (1.0f - t) * controller.start + t * controller.end;
		switch (controller.type & StudioMotion_Types)
		{
		case StudioMotion_XR:
		case StudioMotion_YR:
		case StudioMotion_ZR:
			adjust[j] = value * (kPi / 180.0f);
			break;
		case StudioMotion_X:
		case StudioMotion_Y:
		case StudioMotion_Z:
			adjust[j] = value;
			break;
		default:
			break;
		}
	}
	auto controllerAdjust = [&](int32_t controllerIndex) -> float
	{
		if (controllerIndex < 0 || static_cast<size_t>(controllerIndex) >= adjust.size())
		{
			return 0.0f;
		}
		return adjust[controllerIndex];
	};

	outBones.resize(model.bones.size());
	for (size_t i = 0; i < model.bones.size(); ++i)
	{
		const StudioBoneGS& bone = model.bones[i];
		const StudioBoneAnimGS& anim = anims[i];

		float pos[3];
		for (int j = 0; j < 3; ++j)
		{
			pos[j] = bone.value[j];
			const std::vector<int16_t>& values = anim.channels[j];
			if (values.size() == static_cast<size_t>(seq.numFrames))
			{
				pos[j] += (values[frame0] * (1.0f - s) + values[frame1] * s) * bone.scale[j];
			}
			pos[j] += controllerAdjust(bone.boneController[j]);
		}

		float angle1[3];
		float angle2[3];
		for (int j = 0; j < 3; ++j)
		{
			angle1[j] = angle2[j] = bone.value[j + 3];
			const std::vector<int16_t>& values = anim.channels[j + 3];
			if (values.size() == static_cast<size_t>(seq.numFrames))
			{
				angle1[j] += values[frame0] * bone.scale[j + 3];
				angle2[j] += values[frame1] * bone.scale[j + 3];
			}
			const float adj = controllerAdjust(bone.boneController[j + 3]);
			angle1[j] += adj;
			angle2[j] += adj;
		}

		// Rotations are interpolated as quaternions so large steps stay rigid.
		Quaternion q;
		if (angle1[0] != angle2[0] || angle1[1] != angle2[1] || angle1[2] != angle2[2])
		{
			q = QuaternionSlerp(AngleQuaternion(angle1), AngleQuaternion(angle2), s);
		}
		else
		{
			q = AngleQuaternion(angle1);
		}

		// Sequences with linear movement keep the motion bone in place; the entity moves instead.
		if (static_cast<int32_t>(i) == seq.motionBone)
		{
			if (seq.motionType & StudioMotion_X)
			{
				pos[0] = 0.0f;
			}
			if (seq.motionType & StudioMotion_Y)
			{
				pos[1] = 0.0f;
			}
			if (seq.motionType & StudioMotion_Z)
			{
				pos[2] = 0.0f;
			}
		}

		const StudioMatrix3x4 local = QuaternionMatrix(q, pos);
		if (bone.parent < 0 || static_cast<size_t>(bone.parent) >= i)
		{
			outBones[i] = local;
		}
		else
		{
			outBones[i] = ConcatTransforms(outBones[bone.parent], local);
		}
	}
	return true;
}

bool StudioSkinVerticesGS(
	const StudioModelGS& model,
	const std::vector<StudioMatrix3x4>& bones,
	int bodyPart,
	int subModel,
	std::vector<StudioVec3>& outPositions)
{
	if (bodyPart < 0 || static_cast<size_t>(bodyPart) >= model.bodyParts.size())
	{
		return false;
	}
	const StudioBodyPartGS& part = model.bodyParts[bodyPart];
	if (subModel < 0 || static_cast<size_t>(subModel) >= part.models.size())
	{
		return false;
	}
	const StudioSubModelGS& sub = part.models[subModel];
	if (sub.vertexBones.size() != sub.vertices.size())
	{
		return false;
	}

	outPositions.resize(sub.vertices.size());
	for (size_t v = 0; v < sub.vertices.size(); ++v)
	{
		const uint8_t boneIndex = sub.vertexBones[v];
		if (boneIndex >= bones.size())
		{
			return false;
		}
		const StudioMatrix3x4& b = bones[boneIndex];
		const StudioVec3& in = sub.vertices[v];
		for (int r = 0; r < 3; ++r)
		{
			outPositions[v][r] = in[0] * b.m[r][0] + in[1] * b.m[r][1] + in[2] * b.m[r][2] + b.m[r][3];
		}
	}
	return true;
}

bool StudioSkinnedPositionsGS(
	const StudioModelGS& model,
	int sequence,
	float frame,
	int bodyPart,
	int subModel,
	std::vector<StudioVec3>& outPositions)
{
	std::vector<StudioMatrix3x4> bones;
	if (!StudioSetupBonesGS(model, sequence, frame, bones))
	{
		return false;
	}
	return StudioSkinVerticesGS(model, bones, bodyPart, subModel, outPositions);
}

void StudioMeshToTrianglesGS(const StudioMeshGS& mesh, std::vector<StudioTriVertexGS>& outTriangles)
{
	outTriangles.clear();
	for (const StudioTriCommandGS& command : mesh.commands)
	{
		const std::vector<StudioTriVertexGS>& v = command.verts;
		for (size_t i = 2; i < v.size(); ++i)
		{
			if (command.fan)
			{
				outTriangles.push_back(v[0]);
				outTriangles.push_back(v[i - 1]);
				outTriangles.push_back(v[i]);
			}
			else if ((i % 2) == 0)
			{
				outTriangles.push_back(v[i - 2]);
				outTriangles.push_back(v[i - 1]);
				outTriangles.push_back(v[i]);
			}
			else
			{
				// Every other strip triangle is flipped to keep the winding consistent.
				outTriangles.push_back(v[i - 1]);
				outTriangles.push_back(v[i - 2]);
				outTriangles.push_back(v[i]);
			}
		}
	}
}

void StudioEventsBetweenGS(const StudioSequenceGS& sequence, float previousFrame, float currentFrame,
	std::vector<const StudioEventGS*>& outEvents)
{
	outEvents.clear();
	if (sequence.events.empty())
		return;
	const bool wrapped = previousFrame >= 0.0f && currentFrame < previousFrame && (sequence.flags & StudioSeq_Looping) != 0;
	std::vector<std::pair<float, const StudioEventGS*>> passed;
	for (const StudioEventGS& event : sequence.events)
	{
		const float frame = static_cast<float>(event.frame);
		const bool after = frame > previousFrame;
		bool hit = false;
		if (wrapped)
			hit = after || frame <= currentFrame;
		else
			hit = after && frame <= currentFrame;
		if (hit)
		{
			// Ordering key: events after previousFrame come first, then the ones of the next lap
			passed.emplace_back(wrapped && !after ? frame + static_cast<float>(sequence.numFrames) : frame, &event);
		}
	}
	std::stable_sort(passed.begin(), passed.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
	for (const auto& [key, event] : passed)
		outEvents.push_back(event);
}
