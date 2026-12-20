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


def seqdesc(label, fps, flags, activity, numevents, eventindex, numframes, linear, animindex, seqgroup, weight=1):
    return struct.pack(
        "<32sf4i i i2i ii3f ii 3f3f ii 2i2f2f i i 3i i",
        fixed(label, 32), fps, flags, activity, weight, numevents, eventindex,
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


def show_submodel_geometry(part, sub, pieces=None, textures=None, smooth_skin=2):
    """Vertices, normals (with bones) and per skin reference triangle commands of one submodel.
    Faces are wound clockwise seen from outside, like studiomdl output. pieces and textures
    default to the rendering test model's; boxes of skin reference smooth_skin get one normal
    per corner (its chrome cube)."""
    pieces = SHOW_PIECES if pieces is None else pieces
    textures = show_textures() if textures is None else textures
    verts, vert_bones, norms, norm_bones = [], [], [], []
    commands = {}
    for p, s, bone, lo, hi, skin in pieces:
        if (p, s) != (part, sub):
            continue
        tex_w, tex_h = textures[skin][2:4]
        vbase = len(verts)
        for i in range(8):
            verts.append((hi[0] if i & 1 else lo[0], hi[1] if i & 2 else lo[1], hi[2] if i & 4 else lo[2]))
            vert_bones.append(bone)
        cmds = commands.setdefault(skin, bytearray())
        # The chrome cube gets one normal per corner, pointing away from its centre, so its
        # environment mapping changes across each face instead of being one texel per face
        smooth = skin == smooth_skin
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


# Monster and weapon models for the class defaults (models/scientist.mdl, models/w_crowbar.mdl):
# the test map places a monster_scientist and a weapon_crowbar without a "model" key, so the
# engine has to find these by the names Half-Life's game code uses. Everything in them is made up.

ACTOR_ROT_SCALE = 0.001  # radians per raw animation unit
ACT_IDLE = 1
ACT_WALK = 3

# A standing figure 72 units tall on its origin, facing +X
ACTOR_BONES = [
    # name, parent, controllers, value (pos xyz, rot xyz), scale
    ("root", -1, [-1] * 6, [0, 0, 0, 0, 0, 0], [1, 1, 1] + [ACTOR_ROT_SCALE] * 3),
    ("torso", 0, [-1] * 6, [0, 0, 36, 0, 0, 0], [1, 1, 1] + [ACTOR_ROT_SCALE] * 3),
    ("head", 1, [-1] * 6, [0, 0, 26, 0, 0, 0], [1, 1, 1] + [ACTOR_ROT_SCALE] * 3),
    ("arm_left", 1, [-1] * 6, [0, 12, 24, 0, 0, 0], [1, 1, 1] + [ACTOR_ROT_SCALE] * 3),
    ("arm_right", 1, [-1] * 6, [0, -12, 24, 0, 0, 0], [1, 1, 1] + [ACTOR_ROT_SCALE] * 3),
]
# Skin references: 0 coat, 1 face, 2 trousers, 3 hair
ACTOR_PIECES = [
    # body part, submodel, bone, mins, maxs, skin reference
    (0, 0, 0, (-3, 2, 0), (3, 8, 36), 2),          # left leg
    (0, 0, 0, (-3, -8, 0), (3, -2, 36), 2),        # right leg
    (0, 0, 1, (-5, -10, 0), (5, 10, 26), 0),       # torso
    (0, 0, 3, (-2, -1, -24), (2, 3, 2), 0),        # left arm, hanging from the shoulder
    (0, 0, 4, (-2, -3, -24), (2, 1, 2), 0),        # right arm
    # Four heads (body 0..3), as many as the scientist has
    (1, 0, 2, (-4, -4, 0), (4, 4, 10), 1),         # round
    (1, 1, 2, (-4, -4, 0), (4, 4, 14), 1),         # tall
    (1, 2, 2, (-6, -5, 0), (6, 5, 9), 1),          # wide
    (1, 2, 2, (-6, -6, 8), (6, 6, 11), 3),         # with a hat
    (1, 3, 2, (-4, -4, 0), (4, 4, 10), 1),         # with hair
    (1, 3, 2, (-5, -5, 7), (5, 5, 12), 3),
]
ACTOR_BODY_PARTS = [("body", ["body"]), ("heads", ["round", "tall", "hat", "hair"])]


def solid_texture(name, w, h, color, stripe):
    """A flat colour with a darker stripe every 8 texels, so the shading and the texture both show."""
    palette = bytearray(256 * 3)
    palette[0:3] = bytes(color)
    palette[3:6] = bytes(stripe)
    pixels = bytes(1 if (y % 8) < 2 else 0 for y in range(h) for x in range(w))
    return (name, 0, w, h, pixels, bytes(palette))


ACTOR_TEXTURES = [
    solid_texture("coat.bmp", 16, 16, (235, 235, 225), (170, 170, 160)),
    solid_texture("face.bmp", 16, 16, (225, 180, 140), (200, 150, 110)),
    solid_texture("trousers.bmp", 16, 16, (70, 80, 110), (50, 55, 80)),
    solid_texture("hair.bmp", 16, 16, (90, 60, 30), (60, 40, 20)),
]


def wave(frames, amplitude, cycles=1.0):
    return [int(round(amplitude * math.sin(2 * math.pi * cycles * k / (frames - 1)) / ACTOR_ROT_SCALE)) for k in range(frames)]


def ramp(frames, peak):
    """0 up to peak in the middle and back to 0, in raw units."""
    half = (frames - 1) / 2.0
    return [int(round(peak * (1 - abs(k - half) / half) / ACTOR_ROT_SCALE)) for k in range(frames)]


# Channels are 3 XR, 4 YR, 5 ZR. Looping sequences end on a copy of their first frame.
ACTOR_SEQUENCES = [
    # label, fps, looping, activity, weight, frames, {bone: {channel: raw values}}
    # 0: arms swing and the head turns, over and over
    ("idle1", 6.0, True, ACT_IDLE, 1, 13, {2: {5: wave(13, 0.5)}, 3: {4: wave(13, 0.35)}, 4: {4: wave(13, -0.35)}}),
    # 1: the torso turns to look aside and back once, then the monster picks another idle
    ("idle2", 8.0, False, ACT_IDLE, 1, 13, {1: {5: ramp(13, 0.7)}}),
    # 2: walking in place, never picked as an idle
    ("walk", 10.0, True, ACT_WALK, 1, 9, {3: {4: wave(9, 0.6)}, 4: {4: wave(9, -0.6)}}),
    # 3: raises the right arm and waves for two seconds (what the test map's scripted_sequence plays)
    ("wave", 6.0, False, 0, 0, 13, {4: {3: [int(round(v)) for v in
                                           [min(k, 3) / 3.0 * -2600 + (300 * math.sin(k * 1.6) if 3 <= k <= 10 else 0)
                                            for k in range(13)]]}}),
]

# Half-Life's world model for the crowbar is a bar lying on the floor
CROWBAR_BONES = [("bar", -1, [-1] * 6, [0, 0, 0, 0, 0, 0], [1, 1, 1] + [ACTOR_ROT_SCALE] * 3)]
CROWBAR_PIECES = [
    (0, 0, 0, (-14, -1.5, 0), (12, 1.5, 3), 0),
    (0, 0, 0, (12, -1.5, 0), (15, 1.5, 7), 0),  # the hook
]
CROWBAR_TEXTURES = [solid_texture("crowbar.bmp", 16, 16, (200, 30, 30), (120, 20, 20))]
CROWBAR_SEQUENCES = [("idle", 10.0, True, 0, 0, 1, {})]


def build_single_file_model(name, bones, pieces, body_parts, textures, sequences, bbox, groups=None, attachments=None):
    """A model with everything in one file: textures, one skin family, every sequence in group 0.
    groups: the hit group of each piece's hit box (default 0). attachments: (name, bone, origin)
    per attachment. A sequence may carry an 8th element, its events: (frame, event, type, options)."""
    blob = Blob(b"\0" * 244)
    counts = {}
    num_bones = len(bones)
    bone_off = blob.add(b"".join(
        struct.pack("<32sii6i6f6f", fixed(n, 32), parent, 0, *ctl, *val, *scale)
        for n, parent, ctl, val, scale in bones))
    counts.update(numbones=num_bones, boneindex=bone_off)
    groups = groups or [0] * len(pieces)
    hb_off = blob.add(b"".join(struct.pack("<ii3f3f", bone, group, *lo, *hi)
                               for (_, _, bone, lo, hi, _), group in zip(pieces, groups)))
    counts.update(numhitboxes=len(pieces), hitboxindex=hb_off)
    grp_off = blob.add(struct.pack("<32s64sii", fixed("default", 32), fixed("", 64), 0, 0))
    counts.update(numseqgroups=1, seqgroupindex=grp_off)

    descs = b""
    for sequence in sequences:
        label, fps, looping, activity, weight, frames, channels = sequence[:7]
        events = sequence[7] if len(sequence) > 7 else []
        anim = blob.add(anim_block({bone: {ch: [(values, len(values))] for ch, values in chans.items()}
                                    for bone, chans in channels.items()}, num_bones))
        event_off = blob.add(b"".join(struct.pack("<iii64s", frame, event, kind, fixed(options, 64))
                                      for frame, event, kind, options in events)) if events else 0
        descs += seqdesc(label, fps, 1 if looping else 0, activity, len(events), event_off, frames, (0, 0, 0), anim, 0, weight)
    seq_off = blob.add(descs)
    counts.update(numseq=len(sequences), seqindex=seq_off)
    if attachments:
        attach_off = blob.add(b"".join(struct.pack("<32sii3f9f", fixed(attach_name, 32), 0, attach_bone, *origin, *([0.0] * 9))
                                       for attach_name, attach_bone, origin in attachments))
        counts.update(numattachments=len(attachments), attachmentindex=attach_off)

    part_models = []
    for part, (part_name, sub_names) in enumerate(body_parts):
        model_structs = b""
        for sub, sub_name in enumerate(sub_names):
            verts, vert_bones, norms, norm_bones, commands = show_submodel_geometry(part, sub, pieces, textures, None)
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
    bp = b""
    base = 1
    for (part_name, sub_names), model_off in zip(body_parts, part_models):
        bp += struct.pack("<64siii", fixed(part_name, 64), len(sub_names), base, model_off)
        base *= len(sub_names)
    bp_off = blob.add(bp)
    counts.update(numbodyparts=len(body_parts), bodypartindex=bp_off)

    tex_off = blob.add(b"\0" * (80 * len(textures)))
    skin_off = blob.add(struct.pack("<%dh" % len(textures), *range(len(textures))))
    headers = b""
    for tex_name, flags, w, h, pixels, palette in textures:
        data_off = blob.add(pixels + palette)
        headers += struct.pack("<64s4i", fixed(tex_name, 64), flags, w, h, data_off)
    blob.data[tex_off:tex_off + len(headers)] = headers
    counts.update(numtextures=len(textures), textureindex=tex_off, texturedataindex=tex_off + len(headers),
                  numskinref=len(textures), numskinfamilies=1, skinindex=skin_off)

    blob.align()
    header = bytearray(studio_header(name, len(blob.data), counts))
    lo, hi = bbox
    struct.pack_into("<15f", header, 76, 0, 0, hi[2] - 8, *lo, *hi, *lo, *hi)
    blob.data[0:244] = header
    return bytes(blob.data)


# Combat test models. Hit group numbers are the engine's HitGroup values.
GROUP_HEAD, GROUP_CHEST, GROUP_STOMACH, GROUP_LEFT_ARM, GROUP_RIGHT_ARM, GROUP_LEFT_LEG, GROUP_RIGHT_LEG = range(1, 8)
EVENT_MUZZLE_FLASH = 5001
EVENT_SOUND = 5004

# A figure of boxes, one hit box and one colour per hit group, standing on the origin and 72 tall.
# Its second sequence tips it over onto its back, so a trace after death meets the fallen pose.
TARGET_BONES = [("body", -1, [-1] * 6, [0, 0, 0, 0, 0, 0], [1, 1, 1] + [ACTOR_ROT_SCALE] * 3)]
TARGET_PIECES = [
    (0, 0, 0, (-5, -5, 60), (5, 5, 72), 0),     # head
    (0, 0, 0, (-7, -10, 42), (7, 10, 60), 1),   # chest
    (0, 0, 0, (-6, -8, 30), (6, 8, 42), 2),     # stomach
    (0, 0, 0, (-4, 10, 36), (4, 16, 60), 3),    # left arm
    (0, 0, 0, (-4, -16, 36), (4, -10, 60), 4),  # right arm
    (0, 0, 0, (-5, 1, 0), (5, 9, 30), 5),       # left leg
    (0, 0, 0, (-5, -9, 0), (5, -1, 30), 6),     # right leg
]
TARGET_TEXTURES = [
    solid_texture("head.bmp", 16, 16, (235, 200, 160), (200, 160, 120)),
    solid_texture("chest.bmp", 16, 16, (200, 60, 60), (150, 40, 40)),
    solid_texture("stomach.bmp", 16, 16, (60, 160, 70), (40, 120, 50)),
    solid_texture("leftarm.bmp", 16, 16, (60, 90, 200), (40, 60, 150)),
    solid_texture("rightarm.bmp", 16, 16, (220, 200, 60), (170, 150, 40)),
    solid_texture("leftleg.bmp", 16, 16, (180, 80, 200), (130, 50, 150)),
    solid_texture("rightleg.bmp", 16, 16, (60, 190, 190), (40, 140, 140)),
]
TARGET_GROUPS = [GROUP_HEAD, GROUP_CHEST, GROUP_STOMACH, GROUP_LEFT_ARM, GROUP_RIGHT_ARM, GROUP_LEFT_LEG, GROUP_RIGHT_LEG]
# Tips over backwards: pitch the body 90 degrees about Y (channel 4) in 12 frames
TARGET_SEQUENCES = [
    ("idle", 10.0, True, 0, 0, 1, {}),
    ("death", 12.0, False, 0, 0, 12, {0: {4: [int(round(k / 11.0 * (math.pi / 2) / ACTOR_ROT_SCALE)) for k in range(12)]}}),
]

# A creature for the AI play test: the target's boxes and hit groups in zombie colours, with the
# animations the AI picks by name: two idles, a walk, a run, an attack, a flinch and two deaths
# (a plain one onto its back and a head shot onto its side).
NPC_TEXTURES = [
    solid_texture("head.bmp", 16, 16, (120, 150, 110), (90, 120, 80)),
    solid_texture("chest.bmp", 16, 16, (90, 120, 100), (65, 90, 70)),
    solid_texture("stomach.bmp", 16, 16, (80, 100, 90), (55, 75, 65)),
    solid_texture("leftarm.bmp", 16, 16, (115, 145, 105), (85, 115, 75)),
    solid_texture("rightarm.bmp", 16, 16, (115, 145, 105), (85, 115, 75)),
    solid_texture("leftleg.bmp", 16, 16, (60, 70, 100), (40, 50, 75)),
    solid_texture("rightleg.bmp", 16, 16, (60, 70, 100), (40, 50, 75)),
]
NPC_SEQUENCES = [
    # label, fps, looping, activity, weight, frames, {bone: {channel: raw values}}; channel 2 is the height
    # of the body in world units, 3 to 5 turn it about X, Y and Z
    ("idle", 8.0, True, 0, 1, 13, {0: {5: wave(13, 0.12)}}),
    ("walk", 10.0, True, 0, 1, 9, {0: {2: [int(round(1.5 * math.sin(2 * math.pi * 2 * k / 8))) for k in range(9)], 3: wave(9, 0.1), 4: [150] * 9}}),
    ("run", 14.0, True, 0, 1, 9, {0: {2: [int(round(2.5 * math.sin(2 * math.pi * 2 * k / 8))) for k in range(9)], 3: wave(9, 0.18), 4: [320] * 9}}),
    ("attack", 14.0, False, 0, 1, 8, {0: {4: [0, 150, 380, 520, 380, 200, 80, 0]}}),
    ("flinch", 12.0, False, 0, 1, 6, {0: {4: [0, -180, -300, -220, -90, 0]}}),
    ("die_simple", 12.0, False, 0, 1, 12, {0: {4: [int(round(-k / 11.0 * (math.pi / 2) / ACTOR_ROT_SCALE)) for k in range(12)]}}),
    ("die_headshot", 12.0, False, 0, 1, 12, {0: {3: [int(round(k / 11.0 * (math.pi / 2) / ACTOR_ROT_SCALE)) for k in range(12)]}}),
]

# First person models: the gun (or bar) points along +X from the player's hand. They sit at
# the lower right of the view, and every sequence is short so the tests run quickly.
def view_model_sequences(attack_events, reload_events):
    def lerp_run(frames, start, end):
        return [int(round(start + (end - start) * k / (frames - 1))) for k in range(frames)]
    # Channel 2 is the Z position, channel 0 X, channel 4 pitch-ish rotation
    return [
        ("idle", 10.0, True, 0, 0, 1, {}),
        ("draw", 16.0, False, 0, 0, 8, {0: {2: lerp_run(8, -14, 0)}}),
        ("holster", 16.0, False, 0, 0, 6, {0: {2: lerp_run(6, 0, -14)}}),
        ("attack", 20.0, False, 0, 0, 6, {0: {0: [0, -3, -4, -2, -1, 0], 4: [0, -250, -300, -150, -50, 0]}}, attack_events),
        ("attack2", 24.0, False, 0, 0, 5, {0: {0: [0, -3, -3, -1, 0], 4: [0, -200, -250, -100, 0]}}, attack_events),
        ("reload", 8.0, False, 0, 0, 12, {0: {2: [0, -2, -5, -8, -8, -8, -8, -8, -6, -3, -1, 0]}}, reload_events),
    ]


CROWBAR_VIEW_BONES = [("bar", -1, [-1] * 6, [0, 0, 0, 0, 0, 0], [1, 1, 1] + [ACTOR_ROT_SCALE] * 3)]
CROWBAR_VIEW_PIECES = [
    (0, 0, 0, (0, -0.8, -0.8), (20, 0.8, 0.8), 0),
    (0, 0, 0, (20, -0.8, -0.8), (23, 0.8, 3), 0),  # the hook
]
PISTOL_VIEW_BONES = [("gun", -1, [-1] * 6, [0, 0, 0, 0, 0, 0], [1, 1, 1] + [ACTOR_ROT_SCALE] * 3)]
PISTOL_VIEW_PIECES = [
    (0, 0, 0, (0, -0.9, -0.2), (11, 0.9, 1.8), 0),   # slide
    (0, 0, 0, (0, -0.9, -4.5), (4, 0.9, -0.2), 1),   # grip
    (0, 0, 0, (11, -0.35, 0.2), (13, 0.35, 1.0), 0),  # barrel
]
PISTOL_VIEW_TEXTURES = [
    solid_texture("slide.bmp", 16, 16, (60, 60, 70), (35, 35, 45)),
    solid_texture("grip.bmp", 16, 16, (110, 80, 50), (80, 55, 30)),
]
WORLD_PISTOL_PIECES = [
    (0, 0, 0, (-6, -1, 2), (6, 1, 5), 0),
    (0, 0, 0, (-6, -1, 0), (-2, 1, 2), 1),
]
WORLD_CLIP_PIECES = [(0, 0, 0, (-3, -2, 0), (3, 2, 8), 0)]
WORLD_CLIP_TEXTURES = [solid_texture("clip.bmp", 16, 16, (200, 170, 50), (150, 120, 30))]
# The health kit (item_healthkit): a white box with a red lid, so it reads as a kit from a distance
WORLD_MEDKIT_PIECES = [
    (0, 0, 0, (-7, -4, 0), (7, 4, 5), 0),
    (0, 0, 0, (-7, -4, 5), (7, 4, 7), 1),
]
WORLD_MEDKIT_TEXTURES = [
    solid_texture("kit.bmp", 16, 16, (230, 230, 230), (190, 190, 190)),
    solid_texture("lid.bmp", 16, 16, (200, 40, 40), (150, 25, 25)),
]


def build_combat_models():
    """{file name: bytes}: the hit group target, the two view models and the pistol's world models."""
    pistol_attack = [(0, EVENT_MUZZLE_FLASH, 0, "0"), (0, EVENT_SOUND, 0, "weapons/pl_gun3.wav")]
    pistol_reload = [(4, EVENT_SOUND, 0, "weapons/clip_out.wav"), (8, EVENT_SOUND, 0, "weapons/clip_in.wav")]
    crowbar_attack = [(1, EVENT_SOUND, 0, "weapons/cbar_swing.wav")]
    return {
        "oldsrc_target.mdl": build_single_file_model("oldsrc_target.mdl", TARGET_BONES, TARGET_PIECES, [("body", ["body"])],
                                                     TARGET_TEXTURES, TARGET_SEQUENCES, ((-16, -16, 0), (16, 16, 72)),
                                                     groups=TARGET_GROUPS),
        "oldsrc_npc.mdl": build_single_file_model("oldsrc_npc.mdl", TARGET_BONES, TARGET_PIECES, [("body", ["body"])],
                                                  NPC_TEXTURES, NPC_SEQUENCES, ((-16, -16, 0), (16, 16, 72)),
                                                  groups=TARGET_GROUPS),
        "v_crowbar.mdl": build_single_file_model("v_crowbar.mdl", CROWBAR_VIEW_BONES, CROWBAR_VIEW_PIECES, [("body", ["bar"])],
                                                 CROWBAR_TEXTURES, view_model_sequences(crowbar_attack, []),
                                                 ((0, -2, -2), (24, 2, 4))),
        "v_9mmhandgun.mdl": build_single_file_model("v_9mmhandgun.mdl", PISTOL_VIEW_BONES, PISTOL_VIEW_PIECES, [("body", ["gun"])],
                                                    PISTOL_VIEW_TEXTURES, view_model_sequences(pistol_attack, pistol_reload),
                                                    ((0, -2, -5), (14, 2, 3)), attachments=[("muzzle", 0, (13.0, 0.0, 0.6))]),
        "w_9mmhandgun.mdl": build_single_file_model("w_9mmhandgun.mdl", PISTOL_VIEW_BONES, WORLD_PISTOL_PIECES, [("body", ["gun"])],
                                                    PISTOL_VIEW_TEXTURES, [("idle", 10.0, True, 0, 0, 1, {})], ((-6, -1, 0), (6, 1, 5))),
        "w_9mmclip.mdl": build_single_file_model("w_9mmclip.mdl", PISTOL_VIEW_BONES, WORLD_CLIP_PIECES, [("body", ["clip"])],
                                                 WORLD_CLIP_TEXTURES, [("idle", 10.0, True, 0, 0, 1, {})], ((-3, -2, 0), (3, 2, 8))),
        "w_medkit.mdl": build_single_file_model("w_medkit.mdl", PISTOL_VIEW_BONES, WORLD_MEDKIT_PIECES, [("body", ["kit"])],
                                                WORLD_MEDKIT_TEXTURES, [("idle", 10.0, True, 0, 0, 1, {})], ((-7, -4, 0), (7, 4, 7))),
    }


def build_class_default_models():
    """{file name: bytes} for the models the test map's monster_scientist and weapon_crowbar get
    from the class defaults."""
    return {
        "scientist.mdl": build_single_file_model("scientist.mdl", ACTOR_BONES, ACTOR_PIECES, ACTOR_BODY_PARTS,
                                                 ACTOR_TEXTURES, ACTOR_SEQUENCES, ((-16, -16, 0), (16, 16, 72))),
        "w_crowbar.mdl": build_single_file_model("w_crowbar.mdl", CROWBAR_BONES, CROWBAR_PIECES, [("body", ["crowbar"])],
                                                 CROWBAR_TEXTURES, CROWBAR_SEQUENCES, ((-16, -4, 0), (16, 4, 8))),
    }


# The people and creatures of the monster play test (models/barney.mdl, zombie.mdl, headcrab.mdl). They
# use the combat target's boxes and hit groups (the AI shoots at hit boxes), in their own colours, and
# the animations the AI picks by name. Everything in them is made up.
def tip_over(frames, axis, sign):
    return [int(round(sign * k / (frames - 1) * (math.pi / 2) / ACTOR_ROT_SCALE)) for k in range(frames)]


def bob(frames, height, cycles, turn_channel, turn):
    return {0: {2: [int(round(height * math.sin(2 * math.pi * cycles * k / (frames - 1)))) for k in range(frames)],
                turn_channel: [turn] * frames}}


GUARD_TEXTURES = [
    solid_texture("head.bmp", 16, 16, (225, 185, 150), (195, 150, 115)),
    solid_texture("chest.bmp", 16, 16, (40, 70, 150), (25, 50, 115)),
    solid_texture("stomach.bmp", 16, 16, (40, 70, 150), (25, 50, 115)),
    solid_texture("leftarm.bmp", 16, 16, (50, 80, 160), (30, 55, 120)),
    solid_texture("rightarm.bmp", 16, 16, (50, 80, 160), (30, 55, 120)),
    solid_texture("leftleg.bmp", 16, 16, (30, 40, 80), (20, 28, 60)),
    solid_texture("rightleg.bmp", 16, 16, (30, 40, 80), (20, 28, 60)),
    solid_texture("pistol.bmp", 16, 16, (50, 50, 55), (30, 30, 35)),
]
# Body parts: the figure, and "weapon" with the pistol away (a holster on the hip) or in the right hand
GUARD_PIECES = list(TARGET_PIECES) + [
    (1, 0, 0, (-3, 9, 28), (3, 13, 38), 7),      # the holster
    (1, 1, 0, (4, -15, 50), (20, -11, 56), 7),   # the pistol, held out in front
]
GUARD_GROUPS = TARGET_GROUPS + [0, 0]
GUARD_BODY_PARTS = [("body", ["body"]), ("weapon", ["holstered", "drawn"])]
GUARD_SEQUENCES = [
    ("idle", 8.0, True, 0, 1, 13, {0: {5: wave(13, 0.05)}}),
    ("walk", 10.0, True, 0, 1, 9, bob(9, 1.5, 2, 4, 150)),
    ("run", 14.0, True, 0, 1, 9, bob(9, 2.5, 2, 4, 320)),
    ("shoot_gun", 20.0, False, 0, 1, 6, {0: {4: [0, -250, -300, -150, -50, 0]}}),
    ("reload", 8.0, False, 0, 1, 12, {0: {4: [0, 100, 200, 300, 300, 300, 300, 300, 250, 150, 50, 0]}}),
    ("flinch", 12.0, False, 0, 1, 6, {0: {4: [0, -180, -300, -220, -90, 0]}}),
    ("die_simple", 12.0, False, 0, 1, 12, {0: {4: tip_over(12, 4, -1)}}),
    ("die_headshot", 12.0, False, 0, 1, 12, {0: {3: tip_over(12, 3, 1)}}),
    # An action for scripted sequences: a hop on the spot, so a script that plays it is easy to see
    ("hop", 10.0, False, 0, 1, 10, bob(10, 8, 1, 4, 0)),
]

ZOMBIE_TEXTURES = NPC_TEXTURES
ZOMBIE_SEQUENCES = [
    ("idle", 8.0, True, 0, 1, 13, {0: {5: wave(13, 0.12)}}),
    ("walk", 8.0, True, 0, 1, 9, bob(9, 1.0, 2, 4, 120)),
    ("run", 10.0, True, 0, 1, 9, bob(9, 1.5, 2, 4, 200)),
    ("attack_left", 14.0, False, 0, 1, 10, {0: {4: [0, 100, 250, 400, 450, 300, 150, 80, 30, 0], 5: [0, 100, 250, 350, 400, 300, 150, 80, 30, 0]}}),
    ("attack_right", 14.0, False, 0, 1, 10, {0: {4: [0, 100, 250, 400, 450, 300, 150, 80, 30, 0], 5: [0, -100, -250, -350, -400, -300, -150, -80, -30, 0]}}),
    ("flinch", 12.0, False, 0, 1, 6, {0: {4: [0, -180, -300, -220, -90, 0]}}),
    ("die_simple", 12.0, False, 0, 1, 12, {0: {4: tip_over(12, 4, -1)}}),
    ("die_headshot", 12.0, False, 0, 1, 12, {0: {3: tip_over(12, 3, 1)}}),
]

# A headcrab: a low body and four legs, 24 units tall (the class's box is 24 x 24 x 24)
CRAB_BONES = TARGET_BONES
CRAB_PIECES = [
    (0, 0, 0, (-8, -8, 6), (8, 8, 20), 0),      # body
    (0, 0, 0, (-10, -10, 0), (-5, -5, 8), 1),   # legs
    (0, 0, 0, (5, -10, 0), (10, -5, 8), 1),
    (0, 0, 0, (-10, 5, 0), (-5, 10, 8), 1),
    (0, 0, 0, (5, 5, 0), (10, 10, 8), 1),
]
CRAB_GROUPS = [GROUP_CHEST] * len(CRAB_PIECES)
CRAB_TEXTURES = [
    solid_texture("shell.bmp", 16, 16, (215, 165, 120), (180, 125, 85)),
    solid_texture("legs.bmp", 16, 16, (185, 140, 100), (150, 105, 70)),
]
CRAB_SEQUENCES = [
    ("idle", 8.0, True, 0, 1, 9, {0: {2: [int(round(0.8 * math.sin(2 * math.pi * k / 8))) for k in range(9)]}}),
    ("walk", 10.0, True, 0, 1, 9, bob(9, 1.0, 2, 4, 0)),
    ("run", 16.0, True, 0, 1, 9, bob(9, 1.5, 3, 4, 0)),
    ("jump_attack", 14.0, False, 0, 1, 14, {0: {2: [0, 2, 4, 3, 2, 1, 0, 0, 0, 0, 0, 0, 0, 0], 4: [0, 120, 200, 200, 120, 60, 0, 0, 0, 0, 0, 0, 0, 0]}}),
    ("die_simple", 12.0, False, 0, 1, 8, {0: {3: [int(round(k / 7.0 * math.pi / ACTOR_ROT_SCALE)) for k in range(8)]}}),
]


def build_creature_models():
    """{file name: bytes} for the guard, the zombie and the headcrab of the monster play test."""
    return {
        "barney.mdl": build_single_file_model("barney.mdl", TARGET_BONES, GUARD_PIECES, GUARD_BODY_PARTS, GUARD_TEXTURES,
                                              GUARD_SEQUENCES, ((-16, -16, 0), (16, 16, 72)), groups=GUARD_GROUPS),
        "zombie.mdl": build_single_file_model("zombie.mdl", TARGET_BONES, TARGET_PIECES, [("body", ["body"])], ZOMBIE_TEXTURES,
                                              ZOMBIE_SEQUENCES, ((-16, -16, 0), (16, 16, 72)), groups=TARGET_GROUPS),
        "headcrab.mdl": build_single_file_model("headcrab.mdl", CRAB_BONES, CRAB_PIECES, [("body", ["body"])], CRAB_TEXTURES,
                                                CRAB_SEQUENCES, ((-12, -12, 0), (12, 12, 24)), groups=CRAB_GROUPS),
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


def write_class_default_models(out_dir):
    """Writes models/scientist.mdl and models/w_crowbar.mdl, and the creatures, into <out_dir>/models."""
    write_files(os.path.join(out_dir, "models"), build_class_default_models())
    write_files(os.path.join(out_dir, "models"), build_creature_models())


def write_combat_models(out_dir):
    """Writes the combat test models (target, view models, pistol world models) into <out_dir>/models."""
    write_files(os.path.join(out_dir, "models"), build_combat_models())


def main():
    out_dir = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(os.path.abspath(__file__)), "out")

    files = {}
    files["test.mdl"], _ = build_main("test.mdl", False, False)
    files["split.mdl"], files["split01.mdl"] = build_main("split.mdl", True, True)
    files["splitT.mdl"] = build_texture_file("splitT.mdl")
    write_files(out_dir, files)
    write_show_model(out_dir)
    write_class_default_models(out_dir)
    write_combat_models(out_dir)


if __name__ == "__main__":
    main()
