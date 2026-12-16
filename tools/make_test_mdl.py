#!/usr/bin/env python3
"""Writes small synthetic GoldSrc studio models (MDL version 10) for parser tests.

Output (default directory: tools/out, git-ignored):
  test.mdl      everything in one file: 3 bones, 3 boxes, 1 texture, 2 sequences
  split.mdl     same model with textures in splitT.mdl and the "spin" sequence in split01.mdl
  splitT.mdl    external textures and skins
  split01.mdl   sequence group 1 ("IDSQ")

Model layout (GoldSrc units, Z up):
  bone 0 "root"  parent -1, origin (0, 0, 0)
  bone 1 "arm"   parent 0,  offset (0, 0, 8), yaw driven by bone controller 0 (-45..45 deg)
  bone 2 "hand"  parent 1,  offset (10, 0, 0), static rotation (0.3, 0.2, 0.1) rad
Sequences:
  0 "idle"  1 frame, no animated channels
  1 "spin"  8 frames; root X = frame; arm yaw raw values 0,0,0,500,1000,1000,1000,1000
            scaled by (pi/2)/1000, so frame 3 = 45 deg and frame 4+ = 90 deg.
            Both channels are RLE compressed (the yaw uses two runs with repeats).

The files above are fixtures for the parser test (tiny boxes, wound counter-clockwise seen
from outside). For looking at the renderer there is a separate model, written to
<output>/models/ (copy that folder to valve/models/):
  oldsrc_test.mdl     bones, meshes, two body parts and two sequences, no textures
  oldsrc_testT.mdl    its five textures and two skin families
  oldsrc_test01.mdl   sequence group 1 with the "rotate" sequence
  - a plinth and a mast (bone "mast" turns a full circle in "rotate": 12 frames of 30
    degrees at 3 frames per second, looping, so one turn takes 4 seconds)
  - a panel with a masked grid texture (index 255 is cut out) on bone "panel"
  - a chrome cube and an additive glow plate on bone "tip"
  - skin family 1 swaps the grey base texture for a red one
  - body part "post": submodel 0 is empty, submodel 1 is a post on the plinth (body 1)
Its triangles are wound clockwise seen from outside, like the models studiomdl writes.

Only the Python standard library is used.
"""

import math
import os
import struct
import sys

ROT_SCALE = (math.pi / 2.0) / 1000.0

STUDIO_ZR = 0x0020
TEX_CHROME = 0x0002
TEX_MASKED = 0x0040
TEX_ADDITIVE = 0x0020

BONES = [
    # name, parent, controllers, value (pos xyz, rot xyz), scale
    ("root", -1, [-1] * 6, [0, 0, 0, 0, 0, 0], [1, 1, 1, ROT_SCALE, ROT_SCALE, ROT_SCALE]),
    ("arm", 0, [-1, -1, -1, -1, -1, 0], [0, 0, 8, 0, 0, 0], [1, 1, 1, ROT_SCALE, ROT_SCALE, ROT_SCALE]),
    ("hand", 1, [-1] * 6, [10, 0, 0, 0.3, 0.2, 0.1], [1, 1, 1, ROT_SCALE, ROT_SCALE, ROT_SCALE]),
]

# Box per bone, in that bone's local space: (min, max)
BOXES = [
    ((-1, -1, -1), (1, 1, 1)),
    ((0, -1, -1), (10, 1, 1)),
    ((0, -0.5, -0.5), (2, 0.5, 0.5)),
]

# Quad corners (cyclic order) and outward normal per box face; corner index bits: 1 = max X, 2 = max Y, 4 = max Z
FACES = [
    ((0, 4, 6, 2), (-1, 0, 0)),
    ((1, 3, 7, 5), (1, 0, 0)),
    ((0, 1, 5, 4), (0, -1, 0)),
    ((2, 6, 7, 3), (0, 1, 0)),
    ((0, 2, 3, 1), (0, 0, -1)),
    ((4, 5, 7, 6), (0, 0, 1)),
]

TEX_W = 8
TEX_H = 8

# Animation channels per sequence: {bone: {channel: [(valid values, total), ...]}}
SPIN_FRAMES = 8
SPIN_CHANNELS = {
    0: {0: [([0, 1, 2, 3, 4, 5, 6, 7], 8)]},
    1: {5: [([0], 3), ([500, 1000], 5)]},
}


class Blob:
    def __init__(self, base=b""):
        self.data = bytearray(base)

    def align(self, n=4):
        while len(self.data) % n:
            self.data.append(0)

    def add(self, payload):
        self.align()
        offset = len(self.data)
        self.data += payload
        return offset


def fixed(text, size):
    raw = text.encode("ascii")
    assert len(raw) < size
    return raw + b"\0" * (size - len(raw))


def pack_header(fields):
    fmt = "<4si64si15fi26i"
    return struct.pack(fmt, *fields)


def studio_header(magic_name, length, counts):
    c = dict(
        flags=0, numbones=0, boneindex=0, numbonecontrollers=0, bonecontrollerindex=0,
        numhitboxes=0, hitboxindex=0, numseq=0, seqindex=0, numseqgroups=0, seqgroupindex=0,
        numtextures=0, textureindex=0, texturedataindex=0, numskinref=0, numskinfamilies=0,
        skinindex=0, numbodyparts=0, bodypartindex=0, numattachments=0, attachmentindex=0,
    )
    c.update(counts)
    vecs = [0, 0, 32,  # eye position
            -20, -20, -20, 20, 20, 20,  # min / max
            -12, -12, -2, 12, 12, 12]  # bbmin / bbmax
    ints = [c["numbones"], c["boneindex"], c["numbonecontrollers"], c["bonecontrollerindex"],
            c["numhitboxes"], c["hitboxindex"], c["numseq"], c["seqindex"],
            c["numseqgroups"], c["seqgroupindex"], c["numtextures"], c["textureindex"],
            c["texturedataindex"], c["numskinref"], c["numskinfamilies"], c["skinindex"],
            c["numbodyparts"], c["bodypartindex"], c["numattachments"], c["attachmentindex"],
            0, 0, 0, 0, 0, 0]  # sounds and transitions are unused by GoldSrc
    return pack_header([b"IDST", 10, fixed(magic_name, 64), length] + vecs + [c["flags"]] + ints)


def anim_block(channels, num=len(BONES)):
    """mstudioanim_t per bone followed by RLE values; offsets are relative to each anim struct."""
    values = bytearray()
    offsets = [[0] * 6 for _ in range(num)]
    for bone, chans in sorted(channels.items()):
        for ch, runs in sorted(chans.items()):
            pos = num * 12 + len(values)
            offsets[bone][ch] = pos - bone * 12
            for vals, total in runs:
                values += struct.pack("<BB", len(vals), total)
                values += struct.pack("<%dh" % len(vals), *vals)
    out = bytearray()
    for bone in range(num):
        out += struct.pack("<6H", *offsets[bone])
    return bytes(out + values)


def seqdesc(label, fps, flags, activity, numevents, eventindex, numframes, linear, animindex, seqgroup):
    return struct.pack(
        "<32sf4i i i2i ii3f ii 3f3f ii 2i2f2f i i 3i i",
        fixed(label, 32), fps, flags, activity, 1, numevents, eventindex,
        numframes, 0, 0,
        0, 0, *linear,
        0, 0,
        -8, -8, -1, 8, 8, 18,
        1, animindex,
        0, 0, 0.0, 0.0, 1.0, 1.0, 0,
        seqgroup,
        0, 0, 0, 0)


def texture_bytes():
    pixels = bytes((x + y * TEX_W) % 256 for y in range(TEX_H) for x in range(TEX_W))
    palette = bytearray()
    for i in range(256):
        palette += bytes((i, 255 - i, i // 2))
    palette[255 * 3:256 * 3] = bytes((0, 0, 255))  # Masked textures treat index 255 as transparent
    return pixels, bytes(palette)


def add_textures(blob, counts):
    pixels, palette = texture_bytes()
    tex_header_off = blob.add(b"\0" * 80)
    skin_off = blob.add(struct.pack("<2h", 0, 0))  # 2 families x 1 skinref, both texture 0
    data_off = blob.add(pixels + palette)
    blob.data[tex_header_off:tex_header_off + 80] = struct.pack(
        "<64s4i", fixed("skin.bmp", 64), TEX_CHROME | TEX_MASKED, TEX_W, TEX_H, data_off)
    counts.update(numtextures=1, textureindex=tex_header_off, texturedataindex=data_off,
                  numskinref=1, numskinfamilies=2, skinindex=skin_off)


def geometry():
    verts, vert_bones, norms, norm_bones = [], [], [], []
    cmds = bytearray()
    for b, (lo, hi) in enumerate(BOXES):
        vbase = len(verts)
        for i in range(8):
            verts.append((hi[0] if i & 1 else lo[0], hi[1] if i & 2 else lo[1], hi[2] if i & 4 else lo[2]))
            vert_bones.append(b)
        for f, (corners, normal) in enumerate(FACES):
            nindex = len(norms)
            norms.append(normal)
            norm_bones.append(b)
            st = [(0, 0), (TEX_W - 1, 0), (TEX_W - 1, TEX_H - 1), (0, TEX_H - 1)]
            if f % 2 == 0:
                order = [0, 1, 3, 2]  # strip zigzag over the quad
                cmds += struct.pack("<h", 4)
            else:
                order = [0, 1, 2, 3]  # fan around corner 0
                cmds += struct.pack("<h", -4)
            for k in order:
                cmds += struct.pack("<4h", vbase + corners[k], nindex, *st[k])
    cmds += struct.pack("<h", 0)
    return verts, vert_bones, norms, norm_bones, bytes(cmds)


def build_main(name, external_textures, spin_group):
    blob = Blob(b"\0" * 244)
    counts = {}

    bone_off = blob.add(b"".join(
        struct.pack("<32sii6i6f6f", fixed(n, 32), parent, 0, *ctl, *val, *scale)
        for n, parent, ctl, val, scale in BONES))
    counts.update(numbones=len(BONES), boneindex=bone_off)

    ctl_off = blob.add(struct.pack("<iiffii", 1, STUDIO_ZR, -45.0, 45.0, 0, 0))
    counts.update(numbonecontrollers=1, bonecontrollerindex=ctl_off)

    hb_off = blob.add(b"".join(struct.pack("<ii3f3f", b, 0, *lo, *hi) for b, (lo, hi) in enumerate(BOXES)))
    counts.update(numhitboxes=len(BOXES), hitboxindex=hb_off)

    groups = [struct.pack("<32s64sii", fixed("default", 32), fixed("", 64), 0, 0)]
    if spin_group:
        groups.append(struct.pack("<32s64sii", fixed("split01", 32), fixed("models/split01.mdl", 64), 0, 0))
    grp_off = blob.add(b"".join(groups))
    counts.update(numseqgroups=len(groups), seqgroupindex=grp_off)

    event_off = blob.add(struct.pack("<iii64s", 2, 1004, 0, fixed("common/null.wav", 64)))

    idle_anim = blob.add(anim_block({}))
    spin_block = anim_block(SPIN_CHANNELS)
    group_file = None
    if spin_group:
        group = Blob(struct.pack("<4si64si", b"IDSQ", 10, fixed("split01.mdl", 64), 0))
        spin_anim = group.add(spin_block)
        group.data[72:76] = struct.pack("<i", len(group.data))
        group_file = bytes(group.data)
    else:
        spin_anim = blob.add(spin_block)

    seq_off = blob.add(
        seqdesc("idle", 10.0, 1, 1, 0, 0, 1, (0, 0, 0), idle_anim, 0) +
        seqdesc("spin", 15.0, 0, 2, 1, event_off, SPIN_FRAMES, (7, 0, 0), spin_anim, 1 if spin_group else 0))
    counts.update(numseq=2, seqindex=seq_off)

    att_off = blob.add(struct.pack("<32sii3f9f", fixed("tip", 32), 0, 2, 2, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1))
    counts.update(numattachments=1, attachmentindex=att_off)

    verts, vert_bones, norms, norm_bones, cmds = geometry()
    vinfo_off = blob.add(bytes(vert_bones))
    v_off = blob.add(b"".join(struct.pack("<3f", *v) for v in verts))
    ninfo_off = blob.add(bytes(norm_bones))
    n_off = blob.add(b"".join(struct.pack("<3f", *n) for n in norms))
    tri_off = blob.add(cmds)
    mesh_off = blob.add(struct.pack("<5i", 12 * len(BOXES), tri_off, 0, len(norms), 0))
    model_off = blob.add(struct.pack(
        "<64sifiiiiiiiiii", fixed("boxes", 64), 0, 20.0, 1, mesh_off,
        len(verts), vinfo_off, v_off, len(norms), ninfo_off, n_off, 0, 0))
    bp_off = blob.add(struct.pack("<64siii", fixed("body", 64), 1, 1, model_off))
    counts.update(numbodyparts=1, bodypartindex=bp_off)

    if not external_textures:
        add_textures(blob, counts)

    blob.align()
    blob.data[0:244] = studio_header(name, len(blob.data), counts)
    return bytes(blob.data), group_file


def build_texture_file(name):
    blob = Blob(b"\0" * 244)
    counts = {}
    add_textures(blob, counts)
    blob.align()
    blob.data[0:244] = studio_header(name, len(blob.data), counts)
    return bytes(blob.data)


# Rendering test model (models/oldsrc_test.mdl)

SHOW_STEP = math.pi / 6.0  # 30 degrees per frame of "rotate"
SHOW_ROT_SCALE = SHOW_STEP / 1000.0
SHOW_ROTATE_FRAMES = 13  # 0..12; looping sequences wrap at the last frame, which repeats the first
SHOW_BONES = [
    # name, parent, controllers, value (pos xyz, rot xyz), scale
    ("base", -1, [-1] * 6, [0, 0, 0, 0, 0, 0], [1, 1, 1, SHOW_ROT_SCALE, SHOW_ROT_SCALE, SHOW_ROT_SCALE]),
    ("mast", 0, [-1] * 6, [0, 0, 24, 0, 0, 0], [1, 1, 1, SHOW_ROT_SCALE, SHOW_ROT_SCALE, SHOW_ROT_SCALE]),
    ("panel", 1, [-1] * 6, [4, 0, 22, 0, 0, 0], [1, 1, 1, SHOW_ROT_SCALE, SHOW_ROT_SCALE, SHOW_ROT_SCALE]),
    ("tip", 1, [-1] * 6, [0, 0, 40, 0, 0, 0], [1, 1, 1, SHOW_ROT_SCALE, SHOW_ROT_SCALE, SHOW_ROT_SCALE]),
]
# Skin references: 0 base, 1 grid (masked), 2 chrome, 3 glow (additive)
SHOW_PIECES = [
    # body part, submodel, bone, mins, maxs, skin reference
    (0, 0, 0, (-12, -12, 0), (12, 12, 6), 0),      # plinth
    (0, 0, 0, (-3, -3, 6), (3, 3, 24), 0),         # column
    (0, 0, 1, (-2, -2, 0), (2, 2, 34), 0),         # mast
    (0, 0, 2, (0, -0.5, -14), (36, 0.5, 14), 1),   # grid panel
    (0, 0, 3, (-6, -6, -6), (6, 6, 6), 2),         # chrome cube
    (0, 0, 3, (-9, -9, 7), (9, 9, 8), 3),          # glow plate
    (1, 1, 0, (7, 7, 6), (11, 11, 30), 0),         # post, only with body 1
]
SHOW_BODY_PARTS = [("body", ["main"]), ("post", ["none", "post"])]


def show_textures():
    """(name, flags, width, height, pixels, palette) for the five textures."""
    def base(dark, light, band):
        palette = bytearray(256 * 3)
        palette[0:9] = bytes(dark + light + band)
        pixels = bytes(2 if 14 <= y <= 17 else ((x // 8 + y // 8) & 1) for y in range(32) for x in range(32))
        return pixels, bytes(palette)

    base_pixels, base_palette = base((60, 70, 90), (150, 160, 180), (220, 180, 40))
    alt_pixels, alt_palette = base((120, 30, 30), (200, 90, 80), (240, 240, 240))

    # Green frame and bars; every other texel is index 255, which a masked texture cuts out.
    # Its palette entry is pure blue, so a renderer that ignores the mask shows blue holes.
    grid_palette = bytearray(256 * 3)
    grid_palette[0:3] = bytes((40, 200, 80))
    grid_palette[255 * 3:256 * 3] = bytes((0, 0, 255))
    grid_pixels = bytes(0 if (x % 8 < 2 or y % 8 < 2 or x >= 30 or y >= 30) else 255 for y in range(32) for x in range(32))

    # Rings around the centre, so the environment mapping slides visibly over the cube
    chrome_palette = bytearray()
    for i in range(256):
        chrome_palette += bytes((i, i, min(255, i + 40)))
    chrome_pixels = bytearray()
    for y in range(64):
        for x in range(64):
            r = math.hypot(x - 31.5, y - 31.5)
            chrome_pixels.append(int(127.5 + 127 * math.cos(r * 0.45)))

    # Orange glow, black at the rim so the additive blend fades it out
    glow_palette = bytearray()
    for i in range(256):
        glow_palette += bytes((i, int(i * 0.6), int(i * 0.2)))
    glow_pixels = bytes(max(0, 255 - int(math.hypot(x - 7.5, y - 7.5) * 30)) for y in range(16) for x in range(16))

    return [
        ("base.bmp", 0, 32, 32, base_pixels, base_palette),
        ("grid.bmp", TEX_MASKED, 32, 32, grid_pixels, bytes(grid_palette)),
        ("chrome.bmp", TEX_CHROME, 64, 64, bytes(chrome_pixels), bytes(chrome_palette)),
        ("glow.bmp", TEX_ADDITIVE, 16, 16, glow_pixels, bytes(glow_palette)),
        ("base_red.bmp", 0, 32, 32, alt_pixels, alt_palette),
    ]


def show_submodel_geometry(part, sub):
    """Vertices, normals (with bones) and per skin reference triangle commands of one submodel.
    Faces are wound clockwise seen from outside, like studiomdl output."""
    verts, vert_bones, norms, norm_bones = [], [], [], []
    commands = {}
    for p, s, bone, lo, hi, skin in SHOW_PIECES:
        if (p, s) != (part, sub):
            continue
        tex_w, tex_h = show_textures()[skin][2:4]
        vbase = len(verts)
        for i in range(8):
            verts.append((hi[0] if i & 1 else lo[0], hi[1] if i & 2 else lo[1], hi[2] if i & 4 else lo[2]))
            vert_bones.append(bone)
        cmds = commands.setdefault(skin, bytearray())
        # The chrome cube gets one normal per corner, pointing away from its centre, so its
        # environment mapping changes across each face instead of being one texel per face
        smooth = skin == 2
        if smooth:
            nbase = len(norms)
            for i in range(8):
                norms.append(tuple((1 if i & (1 << k) else -1) / math.sqrt(3) for k in range(3)))
                norm_bones.append(bone)
        for f, (corners, normal) in enumerate(FACES):
            if not smooth:
                nindex = len(norms)
                norms.append(normal)
                norm_bones.append(bone)
            cw = list(reversed(corners))
            a, b, c = (verts[vbase + k] for k in cw[:3])
            n = (
                (b[1] - a[1]) * (c[2] - a[2]) - (b[2] - a[2]) * (c[1] - a[1]),
                (b[2] - a[2]) * (c[0] - a[0]) - (b[0] - a[0]) * (c[2] - a[2]),
                (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]),
            )
            # Counter-clockwise order would give the outward normal; clockwise gives the inward one
            assert sum(n[k] * normal[k] for k in range(3)) < 0
            st = [(0, 0), (tex_w, 0), (tex_w, tex_h), (0, tex_h)]
            if f % 2 == 0:
                order = [0, 1, 3, 2]
                cmds += struct.pack("<h", 4)
            else:
                order = [0, 1, 2, 3]
                cmds += struct.pack("<h", -4)
            for k in order:
                cmds += struct.pack("<4h", vbase + cw[k], nbase + cw[k] if smooth else nindex, *st[k])
    return verts, vert_bones, norms, norm_bones, commands


def show_header(name, length, counts):
    header = bytearray(studio_header(name, length, counts))
    # eye position, min, max, bbmin, bbmax: the model stands on its origin and is 72 units tall
    struct.pack_into("<15f", header, 76, 0, 0, 64, -48, -48, 0, 48, 48, 80, -48, -48, 0, 48, 48, 80)
    return bytes(header)


def build_show_model():
    """Returns {file name: bytes} for oldsrc_test.mdl, oldsrc_testT.mdl and oldsrc_test01.mdl."""
    blob = Blob(b"\0" * 244)
    counts = {}
    num_bones = len(SHOW_BONES)

    bone_off = blob.add(b"".join(
        struct.pack("<32sii6i6f6f", fixed(n, 32), parent, 0, *ctl, *val, *scale)
        for n, parent, ctl, val, scale in SHOW_BONES))
    counts.update(numbones=num_bones, boneindex=bone_off)

    hb_off = blob.add(b"".join(struct.pack("<ii3f3f", bone, 0, *lo, *hi) for _, _, bone, lo, hi, _ in SHOW_PIECES))
    counts.update(numhitboxes=len(SHOW_PIECES), hitboxindex=hb_off)

    groups = [struct.pack("<32s64sii", fixed("default", 32), fixed("", 64), 0, 0),
              struct.pack("<32s64sii", fixed("oldsrc_test01", 32), fixed("models/oldsrc_test01.mdl", 64), 0, 0)]
    grp_off = blob.add(b"".join(groups))
    counts.update(numseqgroups=len(groups), seqgroupindex=grp_off)

    idle_anim = blob.add(anim_block({}, num_bones))
    group = Blob(struct.pack("<4si64si", b"IDSQ", 10, fixed("oldsrc_test01.mdl", 64), 0))
    rotate_anim = group.add(anim_block(
        {1: {5: [([k * 1000 for k in range(SHOW_ROTATE_FRAMES)], SHOW_ROTATE_FRAMES)]}}, num_bones))
    group.data[72:76] = struct.pack("<i", len(group.data))

    seq_off = blob.add(
        seqdesc("idle", 10.0, 1, 1, 0, 0, 1, (0, 0, 0), idle_anim, 0) +
        seqdesc("rotate", 3.0, 1, 2, 0, 0, SHOW_ROTATE_FRAMES, (0, 0, 0), rotate_anim, 1))
    counts.update(numseq=2, seqindex=seq_off)

    part_models = []
    for part, (part_name, sub_names) in enumerate(SHOW_BODY_PARTS):
        model_structs = b""
        for sub, sub_name in enumerate(sub_names):
            verts, vert_bones, norms, norm_bones, commands = show_submodel_geometry(part, sub)
            vinfo_off = blob.add(bytes(vert_bones))
            v_off = blob.add(b"".join(struct.pack("<3f", *v) for v in verts))
            ninfo_off = blob.add(bytes(norm_bones))
            n_off = blob.add(b"".join(struct.pack("<3f", *n) for n in norms))
            meshes = b""
            for skin, cmds in sorted(commands.items()):
                tri_off = blob.add(bytes(cmds + struct.pack("<h", 0)))
                num_faces = len(cmds) // (2 + 4 * 8)
                meshes += struct.pack("<5i", num_faces * 2, tri_off, skin, len(norms), 0)
            mesh_off = blob.add(meshes) if meshes else 0
            model_structs += struct.pack(
                "<64sifiiiiiiiiii", fixed(sub_name, 64), 0, 48.0, len(commands), mesh_off,
                len(verts), vinfo_off, v_off, len(norms), ninfo_off, n_off, 0, 0)
        part_models.append(blob.add(model_structs))
    # GoldSrc picks submodel (body / base) % count per body part, so base is the product of the
    # submodel counts of the parts before it
    bp = b""
    base = 1
    for (part_name, sub_names), model_off in zip(SHOW_BODY_PARTS, part_models):
        bp += struct.pack("<64siii", fixed(part_name, 64), len(sub_names), base, model_off)
        base *= len(sub_names)
    bp_off = blob.add(bp)
    counts.update(numbodyparts=len(SHOW_BODY_PARTS), bodypartindex=bp_off)

    blob.align()
    blob.data[0:244] = show_header("oldsrc_test.mdl", len(blob.data), counts)

    # Texture file: headers, skin table, then pixels and palette of every texture
    tblob = Blob(b"\0" * 244)
    textures = show_textures()
    tex_off = tblob.add(b"\0" * (80 * len(textures)))
    skin_off = tblob.add(struct.pack("<8h", 0, 1, 2, 3, 4, 1, 2, 3))
    headers = b""
    for name, flags, w, h, pixels, palette in textures:
        data_off = tblob.add(pixels + palette)
        headers += struct.pack("<64s4i", fixed(name, 64), flags, w, h, data_off)
    tblob.data[tex_off:tex_off + len(headers)] = headers
    tblob.align()
    tcounts = dict(numtextures=len(textures), textureindex=tex_off, texturedataindex=tex_off + len(headers),
                   numskinref=4, numskinfamilies=2, skinindex=skin_off)
    tblob.data[0:244] = show_header("oldsrc_testT.mdl", len(tblob.data), tcounts)

    return {
        "oldsrc_test.mdl": bytes(blob.data),
        "oldsrc_testT.mdl": bytes(tblob.data),
        "oldsrc_test01.mdl": bytes(group.data),
    }


def write_files(out_dir, files):
    os.makedirs(out_dir, exist_ok=True)
    for file_name, data in files.items():
        with open(os.path.join(out_dir, file_name), "wb") as f:
            f.write(data)
        print("wrote %s (%d bytes)" % (os.path.join(out_dir, file_name), len(data)))


def write_show_model(out_dir):
    """Writes the rendering test model into <out_dir>/models."""
    write_files(os.path.join(out_dir, "models"), build_show_model())


def main():
    out_dir = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(os.path.abspath(__file__)), "out")

    files = {}
    files["test.mdl"], _ = build_main("test.mdl", False, False)
    files["split.mdl"], files["split01.mdl"] = build_main("split.mdl", True, True)
    files["splitT.mdl"] = build_texture_file("splitT.mdl")
    write_files(out_dir, files)
    write_show_model(out_dir)


if __name__ == "__main__":
    main()
