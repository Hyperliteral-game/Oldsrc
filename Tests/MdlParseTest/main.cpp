// Tests for the studio model parser (oldsrc/MdlGS.cpp) against the synthetic files written by
// tools/make_test_mdl.py. Usage: MdlParseTest [directory with test.mdl, split.mdl, splitT.mdl, split01.mdl]

#include "../../oldsrc/MdlGS.h"

#include <cmath>
#include <cstdio>
#include <fstream>
#include <random>
#include <string>
#include <vector>

namespace
{
	int g_failures = 0;
	int g_checks = 0;

#define CHECK(cond) \
	do { ++g_checks; if (!(cond)) { ++g_failures; std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

	constexpr double kPi = 3.14159265358979323846;
	constexpr float kTolerance = 1e-3f;

	std::vector<uint8_t> ReadFile(const std::string& path)
	{
		std::ifstream file(path, std::ios::binary);
		return std::vector<uint8_t>((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
	}

	StudioBufferGS Buffer(const std::vector<uint8_t>& bytes)
	{
		return { bytes.data(), bytes.size() };
	}

	bool Near(float a, float b, float tol = kTolerance)
	{
		return std::fabs(a - b) <= tol;
	}

	bool NearVec(const StudioVec3& a, const StudioVec3& b, float tol = kTolerance)
	{
		return Near(a[0], b[0], tol) && Near(a[1], b[1], tol) && Near(a[2], b[2], tol);
	}

	// Independent rotation math (plain matrices, no quaternions) to validate the sampler.
	struct Mat3
	{
		double m[3][3];
	};

	Mat3 Mul(const Mat3& a, const Mat3& b)
	{
		Mat3 r{};
		for (int i = 0; i < 3; ++i)
			for (int j = 0; j < 3; ++j)
				for (int k = 0; k < 3; ++k)
					r.m[i][j] += a.m[i][k] * b.m[k][j];
		return r;
	}

	Mat3 RotX(double a) { return { { { 1, 0, 0 }, { 0, std::cos(a), -std::sin(a) }, { 0, std::sin(a), std::cos(a) } } }; }
	Mat3 RotY(double a) { return { { { std::cos(a), 0, std::sin(a) }, { 0, 1, 0 }, { -std::sin(a), 0, std::cos(a) } } }; }
	Mat3 RotZ(double a) { return { { { std::cos(a), -std::sin(a), 0 }, { std::sin(a), std::cos(a), 0 }, { 0, 0, 1 } } }; }

	// GoldSrc angles are roll (X), pitch (Y), yaw (Z); applied as Rz * Ry * Rx.
	Mat3 EulerMatrix(double roll, double pitch, double yaw)
	{
		return Mul(RotZ(yaw), Mul(RotY(pitch), RotX(roll)));
	}

	StudioVec3 Apply(const Mat3& m, const StudioVec3& v, const StudioVec3& t = { 0, 0, 0 })
	{
		StudioVec3 r;
		for (int i = 0; i < 3; ++i)
		{
			r[i] = static_cast<float>(m.m[i][0] * v[0] + m.m[i][1] * v[1] + m.m[i][2] * v[2]) + t[i];
		}
		return r;
	}

	StudioVec3 Add(const StudioVec3& a, const StudioVec3& b)
	{
		return { a[0] + b[0], a[1] + b[1], a[2] + b[2] };
	}

	// Mirrors the generator's model description.
	const StudioVec3 kBoxMin[3] = { { -1, -1, -1 }, { 0, -1, -1 }, { 0, -0.5f, -0.5f } };
	const StudioVec3 kBoxMax[3] = { { 1, 1, 1 }, { 10, 1, 1 }, { 2, 0.5f, 0.5f } };
	const double kRotScale = (kPi / 2.0) / 1000.0;
	const double kHandRoll = 0.3;
	const double kHandPitch = 0.2;
	const double kHandYaw = 0.1;

	StudioVec3 BoxCorner(int box, int corner)
	{
		return {
			(corner & 1) ? kBoxMax[box][0] : kBoxMin[box][0],
			(corner & 2) ? kBoxMax[box][1] : kBoxMin[box][1],
			(corner & 4) ? kBoxMax[box][2] : kBoxMin[box][2]
		};
	}

	// Expected world position of vertex `index` given the root X offset and the arm yaw.
	StudioVec3 ExpectedVertex(int index, double rootX, double armYaw)
	{
		const int box = index / 8;
		const StudioVec3 local = BoxCorner(box, index % 8);
		const StudioVec3 root = { static_cast<float>(rootX), 0, 0 };
		if (box == 0)
		{
			return Add(local, root);
		}
		const Mat3 arm = RotZ(armYaw);
		const StudioVec3 armOrigin = Add(root, { 0, 0, 8 });
		if (box == 1)
		{
			return Apply(arm, local, armOrigin);
		}
		const StudioVec3 inArm = Apply(EulerMatrix(kHandRoll, kHandPitch, kHandYaw), local, { 10, 0, 0 });
		return Apply(arm, inArm, armOrigin);
	}

	void CheckPose(const StudioModelGS& model, int sequence, float frame, double rootX, double armYawDegrees, const char* what)
	{
		std::vector<StudioVec3> positions;
		const bool ok = StudioSkinnedPositionsGS(model, sequence, frame, 0, 0, positions);
		CHECK(ok);
		CHECK(positions.size() == 24);
		if (!ok || positions.size() != 24)
		{
			return;
		}
		int bad = 0;
		for (int i = 0; i < 24; ++i)
		{
			const StudioVec3 expected = ExpectedVertex(i, rootX, armYawDegrees * kPi / 180.0);
			if (!NearVec(positions[i], expected))
			{
				if (bad++ == 0)
				{
					std::printf("  %s: vertex %d got (%g %g %g) expected (%g %g %g)\n", what, i,
						positions[i][0], positions[i][1], positions[i][2], expected[0], expected[1], expected[2]);
				}
			}
		}
		++g_checks;
		if (bad)
		{
			++g_failures;
			std::printf("FAIL pose %s: %d vertices off\n", what, bad);
		}
	}

	void CheckModelFields(const StudioModelGS& m, bool split)
	{
		CHECK(m.name == (split ? "split.mdl" : "test.mdl"));
		CHECK(m.version == 10);
		CHECK(NearVec(m.eyePosition, { 0, 0, 32 }));
		CHECK(NearVec(m.min, { -20, -20, -20 }));
		CHECK(NearVec(m.max, { 20, 20, 20 }));
		CHECK(NearVec(m.bbMin, { -12, -12, -2 }));
		CHECK(NearVec(m.bbMax, { 12, 12, 12 }));
		CHECK(m.flags == 0);

		// Bones
		CHECK(m.bones.size() == 3);
		if (m.bones.size() == 3)
		{
			const char* names[3] = { "root", "arm", "hand" };
			const int parents[3] = { -1, 0, 1 };
			const float positions[3][3] = { { 0, 0, 0 }, { 0, 0, 8 }, { 10, 0, 0 } };
			for (int i = 0; i < 3; ++i)
			{
				const StudioBoneGS& b = m.bones[i];
				CHECK(b.name == names[i]);
				CHECK(b.parent == parents[i]);
				CHECK(b.flags == 0);
				for (int j = 0; j < 6; ++j)
				{
					CHECK(b.boneController[j] == ((i == 1 && j == 5) ? 0 : -1));
					CHECK(Near(b.scale[j], j < 3 ? 1.0f : static_cast<float>(kRotScale), 1e-7f));
				}
				for (int j = 0; j < 3; ++j)
				{
					CHECK(Near(b.value[j], positions[i][j]));
				}
			}
			CHECK(Near(m.bones[2].value[3], 0.3f) && Near(m.bones[2].value[4], 0.2f) && Near(m.bones[2].value[5], 0.1f));
			CHECK(m.bones[0].value[3] == 0.0f && m.bones[1].value[5] == 0.0f);
		}

		// Bone controller
		CHECK(m.boneControllers.size() == 1);
		if (!m.boneControllers.empty())
		{
			const StudioBoneControllerGS& c = m.boneControllers[0];
			CHECK(c.bone == 1 && c.type == StudioMotion_ZR && c.start == -45.0f && c.end == 45.0f && c.rest == 0 && c.index == 0);
		}

		// Hitboxes
		CHECK(m.hitboxes.size() == 3);
		for (size_t i = 0; i < m.hitboxes.size() && i < 3; ++i)
		{
			CHECK(m.hitboxes[i].bone == static_cast<int32_t>(i) && m.hitboxes[i].group == 0);
			CHECK(NearVec(m.hitboxes[i].bbMin, kBoxMin[i]) && NearVec(m.hitboxes[i].bbMax, kBoxMax[i]));
		}

		// Attachments
		CHECK(m.attachments.size() == 1);
		if (!m.attachments.empty())
		{
			const StudioAttachmentGS& a = m.attachments[0];
			CHECK(a.name == "tip" && a.bone == 2 && a.type == 0);
			CHECK(NearVec(a.origin, { 2, 0, 0 }));
			CHECK(NearVec(a.vectors[0], { 1, 0, 0 }) && NearVec(a.vectors[1], { 0, 1, 0 }) && NearVec(a.vectors[2], { 0, 0, 1 }));
		}

		// Sequence groups
		CHECK(m.seqGroups.size() == (split ? 2u : 1u));
		if (!m.seqGroups.empty())
		{
			CHECK(m.seqGroups[0].label == "default" && m.seqGroups[0].name.empty());
		}
		if (split && m.seqGroups.size() == 2)
		{
			CHECK(m.seqGroups[1].label == "split01" && m.seqGroups[1].name == "models/split01.mdl");
		}

		// Sequences
		CHECK(m.sequences.size() == 2);
		if (m.sequences.size() == 2)
		{
			const StudioSequenceGS& idle = m.sequences[0];
			CHECK(idle.label == "idle");
			CHECK(idle.fps == 10.0f && idle.flags == StudioSeq_Looping && idle.activity == 1 && idle.actWeight == 1);
			CHECK(idle.numFrames == 1 && idle.numBlends == 1 && idle.seqGroup == 0 && idle.events.empty());
			CHECK(idle.motionType == 0 && idle.motionBone == 0);
			CHECK(NearVec(idle.bbMin, { -8, -8, -1 }) && NearVec(idle.bbMax, { 8, 8, 18 }));
			CHECK(idle.blendEnd[0] == 1.0f && idle.blendEnd[1] == 1.0f && idle.blendStart[0] == 0.0f);
			CHECK(idle.animLoaded && idle.blends.size() == 1);
			if (idle.blends.size() == 1 && idle.blends[0].size() == 3)
			{
				bool allEmpty = true;
				for (const StudioBoneAnimGS& anim : idle.blends[0])
					for (const auto& ch : anim.channels)
						allEmpty = allEmpty && ch.empty();
				CHECK(allEmpty);
			}

			const StudioSequenceGS& spin = m.sequences[1];
			CHECK(spin.label == "spin");
			CHECK(spin.fps == 15.0f && spin.flags == 0 && spin.activity == 2 && spin.numFrames == 8);
			CHECK(spin.seqGroup == (split ? 1 : 0));
			CHECK(NearVec(spin.linearMovement, { 7, 0, 0 }));
			CHECK(spin.events.size() == 1);
			if (spin.events.size() == 1)
			{
				CHECK(spin.events[0].frame == 2 && spin.events[0].event == 1004 && spin.events[0].type == 0);
				CHECK(spin.events[0].options == "common/null.wav");
			}
			CHECK(spin.animLoaded && spin.blends.size() == 1);
			if (spin.blends.size() == 1 && spin.blends[0].size() == 3)
			{
				const auto& bones = spin.blends[0];
				CHECK((bones[0].channels[0] == std::vector<int16_t>{ 0, 1, 2, 3, 4, 5, 6, 7 }));
				CHECK((bones[1].channels[5] == std::vector<int16_t>{ 0, 0, 0, 500, 1000, 1000, 1000, 1000 }));
				int animated = 0;
				for (const StudioBoneAnimGS& anim : bones)
					for (const auto& ch : anim.channels)
						animated += ch.empty() ? 0 : 1;
				CHECK(animated == 2);
			}
		}

		// Textures and skins
		CHECK(m.texturesLoaded);
		CHECK(m.textures.size() == 1);
		if (m.textures.size() == 1)
		{
			const StudioTextureGS& t = m.textures[0];
			CHECK(t.name == "skin.bmp");
			CHECK(t.flags == (StudioTex_Chrome | StudioTex_Masked));
			CHECK(t.width == 8 && t.height == 8 && t.indices.size() == 64);
			bool pixelsOk = t.indices.size() == 64;
			for (size_t i = 0; pixelsOk && i < 64; ++i)
				pixelsOk = t.indices[i] == i;
			CHECK(pixelsOk);
			bool paletteOk = true;
			for (int i = 0; i < 255; ++i)
				paletteOk = paletteOk && t.palette[i * 3] == i && t.palette[i * 3 + 1] == 255 - i && t.palette[i * 3 + 2] == i / 2;
			CHECK(paletteOk);
			CHECK(t.palette[765] == 0 && t.palette[766] == 0 && t.palette[767] == 255);
		}
		CHECK(m.numSkinRef == 1);
		CHECK((m.skinFamilies == std::vector<std::vector<int16_t>>{ { 0 }, { 0 } }));

		// Body parts, models, meshes
		CHECK(m.bodyParts.size() == 1);
		if (m.bodyParts.size() != 1)
		{
			return;
		}
		CHECK(m.bodyParts[0].name == "body" && m.bodyParts[0].base == 1);
		CHECK(m.bodyParts[0].models.size() == 1);
		if (m.bodyParts[0].models.size() != 1)
		{
			return;
		}
		const StudioSubModelGS& sub = m.bodyParts[0].models[0];
		CHECK(sub.name == "boxes" && sub.type == 0 && sub.boundingRadius == 20.0f);
		CHECK(sub.vertices.size() == 24 && sub.vertexBones.size() == 24);
		CHECK(sub.normals.size() == 18 && sub.normalBones.size() == 18);
		for (size_t i = 0; i < sub.vertices.size() && i < 24; ++i)
		{
			CHECK(sub.vertexBones[i] == i / 8);
			CHECK(NearVec(sub.vertices[i], BoxCorner(static_cast<int>(i / 8), static_cast<int>(i % 8))));
		}
		for (size_t i = 0; i < sub.normalBones.size() && i < 18; ++i)
		{
			CHECK(sub.normalBones[i] == i / 6);
			const float len = std::sqrt(sub.normals[i][0] * sub.normals[i][0] + sub.normals[i][1] * sub.normals[i][1] + sub.normals[i][2] * sub.normals[i][2]);
			CHECK(Near(len, 1.0f));
		}
		CHECK(sub.meshes.size() == 1);
		if (sub.meshes.size() != 1)
		{
			return;
		}
		const StudioMeshGS& mesh = sub.meshes[0];
		CHECK(mesh.numTris == 36 && mesh.skinRef == 0 && mesh.numNorms == 18);
		CHECK(mesh.commands.size() == 18);
		int strips = 0;
		int fans = 0;
		for (size_t c = 0; c < mesh.commands.size(); ++c)
		{
			const StudioTriCommandGS& cmd = mesh.commands[c];
			CHECK(cmd.verts.size() == 4);
			CHECK(cmd.fan == ((c % 2) == 1));
			(cmd.fan ? fans : strips)++;
			for (const StudioTriVertexGS& v : cmd.verts)
			{
				// Each command covers one face of one box with that face's normal.
				CHECK(v.vertIndex / 8 == static_cast<int>(c / 6));
				CHECK(v.normIndex == static_cast<int>(c));
				CHECK((v.s == 0 || v.s == 7) && (v.t == 0 || v.t == 7));
			}
		}
		CHECK(strips == 9 && fans == 9);
		if (!mesh.commands.empty())
		{
			const StudioTriCommandGS& strip = mesh.commands[0];
			CHECK(strip.verts[0].vertIndex == 0 && strip.verts[1].vertIndex == 4 && strip.verts[2].vertIndex == 2 && strip.verts[3].vertIndex == 6);
			CHECK(strip.verts[0].s == 0 && strip.verts[0].t == 0 && strip.verts[3].s == 7 && strip.verts[3].t == 7);
		}

		std::vector<StudioTriVertexGS> tris;
		StudioMeshToTrianglesGS(mesh, tris);
		CHECK(tris.size() == 36 * 3);
		bool trianglesOk = tris.size() == 108;
		for (size_t t = 0; trianglesOk && t < tris.size(); t += 3)
		{
			// No degenerate triangles, and all three corners lie on the same face (same normal).
			trianglesOk = tris[t].vertIndex != tris[t + 1].vertIndex && tris[t].vertIndex != tris[t + 2].vertIndex &&
				tris[t + 1].vertIndex != tris[t + 2].vertIndex &&
				tris[t].normIndex == tris[t + 1].normIndex && tris[t].normIndex == tris[t + 2].normIndex;
		}
		CHECK(trianglesOk);
	}

	void CheckAnimation(const StudioModelGS& m)
	{
		// Idle: bind pose.
		CheckPose(m, 0, 0.0f, 0.0, 0.0, "idle frame 0");
		CheckPose(m, 0, 5.0f, 0.0, 0.0, "idle frame clamped");
		// Spin: root X follows the frame, arm yaw 0 / 45 / 90 degrees.
		CheckPose(m, 1, 0.0f, 0.0, 0.0, "spin frame 0");
		CheckPose(m, 1, 1.5f, 1.5, 0.0, "spin frame 1.5 (repeated run value)");
		CheckPose(m, 1, 3.0f, 3.0, 45.0, "spin frame 3");
		CheckPose(m, 1, 3.5f, 3.5, 67.5, "spin frame 3.5 (slerp)");
		CheckPose(m, 1, 4.0f, 4.0, 90.0, "spin frame 4 (90 degrees)");
		CheckPose(m, 1, 6.25f, 6.25, 90.0, "spin frame 6.25");
		CheckPose(m, 1, 7.0f, 7.0, 90.0, "spin last frame");
		CheckPose(m, 1, 100.0f, 7.0, 90.0, "spin frame clamped");
		CheckPose(m, 1, -3.0f, 0.0, 0.0, "spin negative frame");
		CheckPose(m, 1, std::nanf(""), 0.0, 0.0, "spin NaN frame");

		// Exact 90 degree check on the arm tip and the hand, written out by hand:
		// arm corner (10, 1, 1) at frame 4 -> root (4,0,0) + (0,0,8) + Rz90 (10,1,1) = (3, 10, 9).
		std::vector<StudioVec3> positions;
		if (StudioSkinnedPositionsGS(m, 1, 4.0f, 0, 0, positions) && positions.size() == 24)
		{
			CHECK(NearVec(positions[8 + 7], { 3, 10, 9 }));
			// Hand origin corner (0, -0.5, -0.5) rotated by the hand's own Euler angles, then by the arm.
			const StudioVec3 handLocal = Apply(EulerMatrix(kHandRoll, kHandPitch, kHandYaw), { 0, -0.5f, -0.5f }, { 10, 0, 0 });
			const StudioVec3 expected = { 4.0f - handLocal[1], handLocal[0], 8.0f + handLocal[2] };
			CHECK(NearVec(positions[16], expected));
		}

		// Bone controller 0 drives the arm yaw from -45 (0.0) to +45 (1.0) degrees.
		std::vector<StudioMatrix3x4> bones;
		const float full[1] = { 1.0f };
		CHECK(StudioSetupBonesGS(m, 0, 0.0f, bones, 0, full));
		std::vector<StudioVec3> skinned;
		CHECK(StudioSkinVerticesGS(m, bones, 0, 0, skinned));
		if (skinned.size() == 24)
		{
			CHECK(NearVec(skinned[8 + 7], ExpectedVertex(8 + 7, 0.0, 45.0 * kPi / 180.0)));
		}
		const float zero[1] = { 0.0f };
		CHECK(StudioSetupBonesGS(m, 1, 4.0f, bones, 0, zero));
		CHECK(StudioSkinVerticesGS(m, bones, 0, 0, skinned));
		if (skinned.size() == 24)
		{
			CHECK(NearVec(skinned[16 + 5], ExpectedVertex(16 + 5, 4.0, 45.0 * kPi / 180.0)));
		}

		// Invalid requests fail cleanly.
		CHECK(!StudioSetupBonesGS(m, 2, 0.0f, bones));
		CHECK(!StudioSetupBonesGS(m, -1, 0.0f, bones));
		CHECK(!StudioSetupBonesGS(m, 0, 0.0f, bones, 1));
		CHECK(!StudioSkinVerticesGS(m, bones, 1, 0, skinned));
		CHECK(!StudioSkinVerticesGS(m, bones, 0, 1, skinned));
	}

	// Parses the buffer and, when it is accepted, runs every query on the result so a
	// model that passes validation can never crash the sampler.
	bool ParseAndExercise(const std::vector<uint8_t>& main, const std::vector<uint8_t>& tex, const std::vector<uint8_t>& group)
	{
		const StudioBufferGS groups[2] = { {}, Buffer(group) };
		StudioModelGS model;
		std::string error;
		if (!ParseStudioModelGS(Buffer(main), Buffer(tex), groups, model, &error))
		{
			return false;
		}
		std::vector<StudioMatrix3x4> bones;
		std::vector<StudioVec3> positions;
		std::vector<StudioTriVertexGS> tris;
		const float controllers[5] = { 0.25f, 0.5f, 0.75f, 1.0f, 0.5f };
		for (size_t s = 0; s < model.sequences.size(); ++s)
		{
			const StudioSequenceGS& seq = model.sequences[s];
			for (int b = 0; b < static_cast<int>(seq.blends.size()) + 1; ++b)
			{
				const float frames[3] = { 0.0f, 0.5f, static_cast<float>(seq.numFrames) - 1.0f };
				for (float f : frames)
				{
					if (!StudioSetupBonesGS(model, static_cast<int>(s), f, bones, b, controllers))
					{
						continue;
					}
					for (size_t p = 0; p < model.bodyParts.size(); ++p)
						for (size_t sm = 0; sm < model.bodyParts[p].models.size(); ++sm)
							StudioSkinVerticesGS(model, bones, static_cast<int>(p), static_cast<int>(sm), positions);
				}
			}
		}
		for (const StudioBodyPartGS& part : model.bodyParts)
			for (const StudioSubModelGS& sub : part.models)
				for (const StudioMeshGS& mesh : sub.meshes)
					StudioMeshToTrianglesGS(mesh, tris);
		return true;
	}

	void TruncationTest(const char* label, const std::vector<uint8_t>& main, const std::vector<uint8_t>& tex,
		const std::vector<uint8_t>& group, int which)
	{
		const std::vector<uint8_t>& target = which == 0 ? main : (which == 1 ? tex : group);
		int accepted = 0;
		// An empty optional file counts as "not supplied", which is valid, so start at 1 byte for those.
		for (size_t len = which == 0 ? 0 : 1; len < target.size(); ++len)
		{
			std::vector<uint8_t> cut(target.begin(), target.begin() + len);
			const bool ok = which == 0 ? ParseAndExercise(cut, tex, group)
				: which == 1 ? ParseAndExercise(main, cut, group)
				: ParseAndExercise(main, tex, cut);
			accepted += ok ? 1 : 0;
		}
		// Every shorter buffer is missing data its header promises, so all must be rejected.
		++g_checks;
		if (accepted != 0)
		{
			++g_failures;
			std::printf("FAIL truncation %s: %d truncated lengths were accepted\n", label, accepted);
		}
		std::printf("truncation %s: %zu lengths rejected\n", label, target.size());
	}

	void FlipTest(const char* label, const std::vector<uint8_t>& main, const std::vector<uint8_t>& tex,
		const std::vector<uint8_t>& group, int which, uint32_t seed, int iterations)
	{
		std::mt19937 rng(seed);
		int accepted = 0;
		for (int it = 0; it < iterations; ++it)
		{
			std::vector<uint8_t> m = main;
			std::vector<uint8_t> t = tex;
			std::vector<uint8_t> g = group;
			std::vector<uint8_t>& target = which == 0 ? m : (which == 1 ? t : g);
			if (target.empty())
			{
				continue;
			}
			const int flips = 1 + static_cast<int>(rng() % 8);
			for (int f = 0; f < flips; ++f)
			{
				// Half of the flips hit the first 256 bytes, where the headers and counts live.
				const size_t range = (rng() & 1) ? std::min<size_t>(256, target.size()) : target.size();
				const size_t pos = rng() % range;
				target[pos] ^= static_cast<uint8_t>(1 + rng() % 255);
			}
			accepted += ParseAndExercise(m, t, g) ? 1 : 0;
		}
		std::printf("byte flips %s: %d iterations, %d still parsed, no crash\n", label, iterations, accepted);
	}
}

int main(int argc, char** argv)
{
	const std::string dir = argc > 1 ? argv[1] : "tools/out";
	const std::vector<uint8_t> testMdl = ReadFile(dir + "/test.mdl");
	const std::vector<uint8_t> splitMdl = ReadFile(dir + "/split.mdl");
	const std::vector<uint8_t> splitT = ReadFile(dir + "/splitT.mdl");
	const std::vector<uint8_t> split01 = ReadFile(dir + "/split01.mdl");
	if (testMdl.empty() || splitMdl.empty() || splitT.empty() || split01.empty())
	{
		std::printf("missing input files in %s (run tools/make_test_mdl.py first)\n", dir.c_str());
		return 2;
	}

	// Single file model
	{
		StudioModelGS model;
		std::string error;
		const bool ok = ParseStudioModelGS(Buffer(testMdl), {}, {}, model, &error);
		CHECK(ok);
		if (!ok)
		{
			std::printf("test.mdl: %s\n", error.c_str());
		}
		CheckModelFields(model, false);
		CheckAnimation(model);
	}

	// Split model: textures in splitT.mdl, "spin" in split01.mdl
	{
		const StudioBufferGS groups[2] = { {}, Buffer(split01) };
		StudioModelGS model;
		std::string error;
		const bool ok = ParseStudioModelGS(Buffer(splitMdl), Buffer(splitT), groups, model, &error);
		CHECK(ok);
		if (!ok)
		{
			std::printf("split.mdl: %s\n", error.c_str());
		}
		CheckModelFields(model, true);
		CheckAnimation(model);

		// Without the extra files the model still loads, minus the parts they hold.
		StudioModelGS partial;
		CHECK(ParseStudioModelGS(Buffer(splitMdl), {}, {}, partial, &error));
		CHECK(!partial.texturesLoaded && partial.textures.empty() && partial.skinFamilies.empty());
		CHECK(partial.sequences.size() == 2 && partial.sequences[0].animLoaded && !partial.sequences[1].animLoaded);
		std::vector<StudioVec3> positions;
		CHECK(StudioSkinnedPositionsGS(partial, 0, 0.0f, 0, 0, positions));
		CHECK(!StudioSkinnedPositionsGS(partial, 1, 0.0f, 0, 0, positions));

		// A group file with the wrong magic is rejected.
		std::vector<uint8_t> badGroup = split01;
		badGroup[0] = 'X';
		const StudioBufferGS badGroups[2] = { {}, Buffer(badGroup) };
		CHECK(!ParseStudioModelGS(Buffer(splitMdl), Buffer(splitT), badGroups, partial, &error));
	}

	// Bad headers
	{
		StudioModelGS model;
		std::string error;
		CHECK(!ParseStudioModelGS({}, {}, {}, model, &error));
		std::vector<uint8_t> bad = testMdl;
		bad[0] = 'X';
		CHECK(!ParseStudioModelGS(Buffer(bad), {}, {}, model, &error));
		bad = testMdl;
		bad[4] = 6; // version 6 (Quake-era) is not supported
		CHECK(!ParseStudioModelGS(Buffer(bad), {}, {}, model, &error));
		CHECK(model.bones.empty() && model.sequences.empty());
	}

	// Truncation at every length, for every file
	TruncationTest("test.mdl", testMdl, {}, {}, 0);
	TruncationTest("split.mdl", splitMdl, splitT, split01, 0);
	TruncationTest("splitT.mdl", splitMdl, splitT, split01, 1);
	TruncationTest("split01.mdl", splitMdl, splitT, split01, 2);

	// Seeded random byte flips
	FlipTest("test.mdl", testMdl, {}, {}, 0, 1234u, 4000);
	FlipTest("split.mdl", splitMdl, splitT, split01, 0, 5678u, 2000);
	FlipTest("splitT.mdl", splitMdl, splitT, split01, 1, 9012u, 1000);
	FlipTest("split01.mdl", splitMdl, splitT, split01, 2, 3456u, 1000);

	std::printf("%d checks, %d failures\n", g_checks, g_failures);
	return g_failures == 0 ? 0 : 1;
}
