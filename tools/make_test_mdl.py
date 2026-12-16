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


def anim_block(channels):
    """mstudioanim_t per bone followed by RLE values; offsets are relative to each anim struct."""
    num = len(BONES)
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


def main():
    out_dir = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(os.path.abspath(__file__)), "out")
    os.makedirs(out_dir, exist_ok=True)

    files = {}
    files["test.mdl"], _ = build_main("test.mdl", False, False)
    files["split.mdl"], files["split01.mdl"] = build_main("split.mdl", True, True)
    files["splitT.mdl"] = build_texture_file("splitT.mdl")

    for file_name, data in files.items():
        with open(os.path.join(out_dir, file_name), "wb") as f:
            f.write(data)
        print("wrote %s (%d bytes)" % (os.path.join(out_dir, file_name), len(data)))


if __name__ == "__main__":
    main()
