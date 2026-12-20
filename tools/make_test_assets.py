#!/usr/bin/env python3
"""Writes synthetic GoldSrc-format test assets (one WAD3, four .spr v2 sprites, four WAV sounds).

Nothing here comes from Valve data: every pixel and palette entry is generated, so the
output can be shared freely and lets the loaders be tested without the game installed.

Usage:
    python tools/make_test_assets.py [output_folder]      (default: test_assets/)

The output folder is git-ignored. Copy the files next to Launcher.exe to try them, e.g.
    Launcher.exe +game_sprite test_indexalpha.spr +game_background 1

Files written:
    test.wad                WAD3 with "brick" (opaque) and "{fence" (index 255 = transparent)
    test_normal.spr         texFormat 0 (Normal): opaque
    test_additive.spr       texFormat 1 (Additive): colour added to the background, 4-frame group
    test_indexalpha.spr     texFormat 2 (IndexAlpha): colour = palette[255], alpha = index
    test_alphatest.spr      texFormat 3 (AlphaTest): index 255 cut out
    sound/test_tone.wav     440 Hz sine, 16-bit mono 22050 Hz, 0.5 s
    sound/test_tone8.wav    660 Hz sine, 8-bit mono 11025 Hz, 0.5 s
    sound/test_stereo.wav   330 Hz left / 550 Hz right, 16-bit stereo 44100 Hz, 0.5 s
    sound/test_loop.wav     0.25 s intro at 220 Hz, then a 0.25 s 440 Hz part that loops (cue
                            point + "mark" label), then 0.1 s of silence past the loop that
                            must never be heard; 16-bit mono 22050 Hz

All multi-byte values are little-endian, structures are tightly packed (no padding).
"""

import math
import os
import struct
import sys

SIZE = 64  # Every generated image is 64x64 so all 4 WAD mips are whole


# --------------------------------------------------------------------------------------
# WAD3 layout
#
#   header      char magic[4] = "WAD3"
#               u32  numLumps
#               u32  dirOffset            (from the start of the file)
#   lumps ...   raw lump data, anywhere after the header
#   directory   numLumps entries of 32 bytes:
#               u32  offset               (from the start of the file)
#               u32  diskSize             (bytes stored in the file)
#               u32  size                 (uncompressed size; equal, WAD3 is never compressed)
#               u8   type                 (0x43 = miptex)
#               u8   compression          (0)
#               u16  pad
#               char name[16]             (null-padded, case-insensitive)
#
# miptex lump (type 0x43), all offsets relative to the start of the lump:
#               char name[16]
#               u32  width, height        (multiples of 16)
#               u32  mipOffsets[4]        (full, 1/2, 1/4, 1/8 size; 0 = texture lives in a BSP)
#               u8   mip0[w*h], mip1[w*h/4], mip2[w*h/16], mip3[w*h/64]   (palette indices)
#               u16  paletteCount         (256)
#               u8   palette[paletteCount*3]  (RGB)
#               u8   pad[2]               (keeps the lump 4-byte aligned, as the official tools do)
#
# Names starting with '{' are transparent textures: index 255 is see-through and by
# convention its palette entry is pure blue (0, 0, 255).
# --------------------------------------------------------------------------------------

def downsample(indices, width, height):
    """Halves an index image by point sampling (top-left texel of each 2x2 block), which is how
    a '{' texture keeps hard index-255 holes in its smaller mips."""
    w2, h2 = max(1, width // 2), max(1, height // 2)
    out = bytearray(w2 * h2)
    for y in range(h2):
        for x in range(w2):
            out[y * w2 + x] = indices[(y * 2) * width + (x * 2)]
    return out, w2, h2


def miptex_lump(name, width, height, indices, palette):
    assert width % 16 == 0 and height % 16 == 0
    assert len(indices) == width * height and len(palette) == 256 * 3
    mips = [bytes(indices)]
    w, h = width, height
    for _ in range(3):
        smaller, w, h = downsample(mips[-1], w, h)
        mips.append(bytes(smaller))

    header_size = 16 + 4 * 2 + 4 * 4
    offsets = []
    cursor = header_size
    for mip in mips:
        offsets.append(cursor)
        cursor += len(mip)

    data = bytearray()
    data += name.encode('ascii').ljust(16, b'\0')[:16]
    data += struct.pack('<II', width, height)
    data += struct.pack('<4I', *offsets)
    for mip in mips:
        data += mip
    data += struct.pack('<H', 256)
    data += bytes(palette)
    data += b'\0\0'
    return bytes(data)


def write_wad3(path, textures):
    """textures: list of (name, width, height, indices, palette)."""
    lumps = [(t[0], miptex_lump(*t)) for t in textures]
    body = bytearray()
    entries = []
    offset = 12
    for name, lump in lumps:
        entries.append((offset, len(lump), name))
        body += lump
        offset += len(lump)

    directory = bytearray()
    for lump_offset, lump_size, name in entries:
        directory += struct.pack('<IIIBBH', lump_offset, lump_size, lump_size, 0x43, 0, 0)
        directory += name.encode('ascii').ljust(16, b'\0')[:16]

    with open(path, 'wb') as f:
        f.write(b'WAD3')
        f.write(struct.pack('<II', len(lumps), 12 + len(body)))
        f.write(body)
        f.write(directory)


# --------------------------------------------------------------------------------------
# TGA (Truevision), as GoldSrc stores skyboxes (gfx/env/<name><side>.tga)
#
#   header      u8   idLength, colorMapType (0), imageType (2 = true colour, 10 = run-length)
#               u16  colorMapFirst, colorMapLength; u8 colorMapEntryBits   (all 0)
#               u16  xOrigin, yOrigin, width, height
#               u8   bitsPerPixel (24 or 32)
#               u8   descriptor   (bits 0-3 alpha bits, bit 5 = rows stored top-down)
#   pixels      BGR or BGRA, bottom row first unless bit 5 is set. Run-length packets: a
#               header byte, bit 7 set = the next pixel repeated (low 7 bits + 1) times,
#               clear = (low 7 bits + 1) literal pixels. The format lets packets cross
#               rows; the ones written here do not.
# --------------------------------------------------------------------------------------

def write_tga(path, width, height, rgba, bits=24, rle=False, top_down=False):
    """rgba: width*height*4 bytes, top row first."""
    rows = range(height) if top_down else range(height - 1, -1, -1)
    pixels = []
    for y in rows:
        for x in range(width):
            r, g, b, a = rgba[(y * width + x) * 4:(y * width + x) * 4 + 4]
            pixels.append(bytes((b, g, r, a)) if bits == 32 else bytes((b, g, r)))
    data = bytearray()
    if not rle:
        for p in pixels:
            data += p
    else:
        # Packets end at each row, as most writers do, so any TGA reader can open the files
        for start in range(0, len(pixels), width):
            row = pixels[start:start + width]
            i = 0
            while i < len(row):
                run = 1
                while i + run < len(row) and run < 128 and row[i + run] == row[i]:
                    run += 1
                if run > 1:
                    data += bytes((0x80 | (run - 1),)) + row[i]
                    i += run
                    continue
                raw = 1
                while i + raw < len(row) and raw < 128 and row[i + raw] != row[i + raw - 1]:
                    raw += 1
                data += bytes((raw - 1,)) + b"".join(row[i:i + raw])
                i += raw
    descriptor = (8 if bits == 32 else 0) | (0x20 if top_down else 0)
    header = struct.pack('<BBBHHBHHHHBB', 0, 0, 10 if rle else 2, 0, 0, 0, 0, 0, width, height, bits, descriptor)
    with open(path, 'wb') as f:
        f.write(header + data)


# --------------------------------------------------------------------------------------
# SPR version 2 (GoldSrc) layout
#
#   header      char  magic[4] = "IDSP"
#               u32   version = 2
#               u32   type                (0 vp_parallel_upright, 1 facing_upright,
#                                          2 vp_parallel, 3 oriented, 4 vp_parallel_oriented)
#               u32   texFormat           (0 normal, 1 additive, 2 indexalpha, 3 alphatest)
#               f32   boundingRadius
#               u32   maxWidth, maxHeight
#               u32   numFrames           (a frame group counts as one)
#               f32   beamLength
#               u32   syncType            (0 synchronised, 1 random start)
#               u16   paletteCount        (256)
#               u8    palette[paletteCount*3]
#   then numFrames times:
#               u32   frameType           (0 = single frame, 1 = group)
#     single:   i32   origin[2]           (x = -width/2, y = height/2 centres the image)
#               u32   width, height
#               u8    pixels[width*height] (palette indices)
#     group:    u32   count
#               f32   intervals[count]    (cumulative end time of each frame, in seconds:
#                                          0.1, 0.2, 0.3 ... like Quake's sprite groups)
#               count single frames as above, each with its own origin/width/height header
#
# How texFormat is drawn in GoldSrc:
#   Normal      opaque, every index drawn as its palette colour
#   Additive    palette colour added to the screen (src * 1 + dst), alpha unused
#   IndexAlpha  every pixel has the colour of palette[255]; the index itself is the alpha
#               (0 = invisible, 255 = solid), so one palette ramp gives smooth smoke/glows
#   AlphaTest   index 255 is a hole, every other index is solid
# --------------------------------------------------------------------------------------

def spr_frame(indices, width, height):
    return struct.pack('<iiII', -(width // 2), height // 2, width, height) + bytes(indices)


def write_spr(path, tex_format, palette, frames, groups=()):
    """frames: list of single-frame index images. groups: list of (intervals, [images])."""
    count = len(frames) + len(groups)
    radius = math.sqrt(2.0) * SIZE / 2.0
    data = bytearray()
    data += b'IDSP'
    data += struct.pack('<III', 2, 2, tex_format)
    data += struct.pack('<f', radius)
    data += struct.pack('<III', SIZE, SIZE, count)
    data += struct.pack('<f', 0.0)
    data += struct.pack('<I', 0)
    data += struct.pack('<H', 256)
    data += bytes(palette)
    for image in frames:
        data += struct.pack('<I', 0)
        data += spr_frame(image, SIZE, SIZE)
    for intervals, images in groups:
        assert len(intervals) == len(images)
        data += struct.pack('<II', 1, len(images))
        data += struct.pack('<%df' % len(intervals), *intervals)
        for image in images:
            data += spr_frame(image, SIZE, SIZE)
    with open(path, 'wb') as f:
        f.write(data)


# --------------------------------------------------------------------------------------
# RIFF WAVE layout (uncompressed PCM, as GoldSrc plays it)
#
#   header      char "RIFF", u32 fileSize - 8, char "WAVE"
#   chunks      char id[4], u32 size, data[size], one pad byte if size is odd
#   "fmt "      u16 formatTag (1 = PCM), u16 channels, u32 sampleRate, u32 byteRate,
#               u16 blockAlign (channels * bytes per sample), u16 bitsPerSample (8 or 16)
#   "data"      interleaved frames; 8-bit samples are unsigned (128 = silence), 16-bit signed
#   "cue "      u32 count, then 24 bytes per cue point: u32 id, u32 position, char chunk[4]
#               ("data"), u32 chunkStart, u32 blockStart, u32 sampleOffset. GoldSrc loops a
#               sound from the first cue's sampleOffset once playback gets there.
#   "LIST"      char "adtl", then sub-chunks; an "ltxt" sub-chunk holds u32 cueId,
#               u32 sampleLength, char purpose[4] ("mark"), u16 country, language, dialect,
#               codePage. GoldSrc ends the loop at cue + sampleLength (else at the end).
# --------------------------------------------------------------------------------------

def riff_chunk(chunk_id, payload):
    data = chunk_id + struct.pack('<I', len(payload)) + payload
    return data + (b'\0' if len(payload) % 2 else b'')


def write_wav(path, sample_rate, bits, channels, frames, loop=None):
    """frames: list of per-channel sample tuples in -1..1. loop: (start, length) in frames."""
    pcm = bytearray()
    for frame in frames:
        for value in frame:
            value = max(-1.0, min(1.0, value))
            if bits == 8:
                pcm.append(int(round(128 + value * 127)))
            else:
                pcm += struct.pack('<h', int(round(value * 32767)))
    block_align = channels * bits // 8
    body = riff_chunk(b'fmt ', struct.pack('<HHIIHH', 1, channels, sample_rate,
                                           sample_rate * block_align, block_align, bits))
    body += riff_chunk(b'data', bytes(pcm))
    if loop is not None:
        start, length = loop
        body += riff_chunk(b'cue ', struct.pack('<I', 1) + struct.pack('<II4sIII', 1, start, b'data', 0, 0, start))
        label = riff_chunk(b'ltxt', struct.pack('<II4sHHHH', 1, length, b'mark', 0, 0, 0, 0))
        body += riff_chunk(b'LIST', b'adtl' + label)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, 'wb') as f:
        f.write(b'RIFF' + struct.pack('<I', 4 + len(body)) + b'WAVE' + body)


def decaying_tone(frequency, seconds, sample_rate, amplitude=0.5, noise=0.0):
    """A tone that dies away, with an optional burst of noise at the start (a shot, a thud).
    The noise is a fixed sequence so the file is the same every run."""
    count = int(round(seconds * sample_rate))
    state = 12345
    out = []
    for i in range(count):
        state = (state * 1664525 + 1013904223) & 0xFFFFFFFF
        hiss = (state / 2147483648.0 - 1.0) * noise * max(0.0, 1.0 - i / (0.25 * count))
        envelope = (1.0 - i / count) ** 2
        out.append(amplitude * (envelope * math.sin(2.0 * math.pi * frequency * i / sample_rate) + hiss))
    return out


# Short sounds for the weapons and impacts: name under sound/, frequency, seconds, noise
WEAPON_SOUNDS = [
    ('weapons/pl_gun3.wav', 180, 0.25, 0.8),
    ('weapons/clip_out.wav', 500, 0.1, 0.2),
    ('weapons/clip_in.wav', 650, 0.1, 0.2),
    ('weapons/357_cock1.wav', 900, 0.06, 0.1),
    ('weapons/cbar_swing.wav', 300, 0.2, 0.5),
    ('weapons/cbar_miss1.wav', 280, 0.2, 0.5),
    ('weapons/cbar_hit1.wav', 420, 0.15, 0.4),
    ('weapons/cbar_hitbod1.wav', 150, 0.2, 0.3),
    ('items/gunpickup2.wav', 700, 0.2, 0.0),
    ('items/9mmclip1.wav', 800, 0.15, 0.0),
    # One impact sound per surface material (the engine's SurfaceMaterial order)
    ('impact/concrete.wav', 220, 0.15, 0.6),
    ('impact/metal.wav', 1200, 0.2, 0.2),
    ('impact/dirt.wav', 120, 0.15, 0.7),
    ('impact/vent.wav', 900, 0.2, 0.3),
    ('impact/grate.wav', 1000, 0.2, 0.3),
    ('impact/tile.wav', 600, 0.15, 0.4),
    ('impact/wood.wav', 260, 0.15, 0.4),
    ('impact/computer.wav', 1500, 0.15, 0.2),
    ('impact/glass.wav', 1800, 0.2, 0.1),
    ('impact/flesh.wav', 100, 0.2, 0.3),
    ('impact/sky.wav', 50, 0.05, 0.0),
]


def write_weapon_sounds(out_dir):
    for name, frequency, seconds, noise in WEAPON_SOUNDS:
        write_wav(os.path.join(out_dir, 'sound', *name.split('/')), 22050, 16, 1,
                  [(v,) for v in decaying_tone(frequency, seconds, 22050, 0.6, noise)])


def sine(frequency, seconds, sample_rate, amplitude=0.5):
    count = int(round(seconds * sample_rate))
    return [amplitude * math.sin(2.0 * math.pi * frequency * i / sample_rate) for i in range(count)]


# --------------------------------------------------------------------------------------
# Image content
# --------------------------------------------------------------------------------------

def radial(x, y):
    """Distance from the image centre, 0 at the centre and 1 at the middle of an edge."""
    c = (SIZE - 1) / 2.0
    return math.hypot(x - c, y - c) / (SIZE / 2.0)


def ramp_palette(stops):
    """256 RGB entries interpolated linearly between (index, (r, g, b)) stops."""
    palette = bytearray(256 * 3)
    for i in range(256):
        for (i0, c0), (i1, c1) in zip(stops, stops[1:]):
            if i0 <= i <= i1:
                t = 0.0 if i1 == i0 else (i - i0) / (i1 - i0)
                for k in range(3):
                    palette[i * 3 + k] = int(round(c0[k] + (c1[k] - c0[k]) * t))
                break
    return palette


def brick_texture():
    palette = ramp_palette([(0, (40, 20, 10)), (127, (170, 80, 50)), (254, (230, 200, 170)), (255, (230, 200, 170))])
    indices = bytearray(SIZE * SIZE)
    for y in range(SIZE):
        for x in range(SIZE):
            row = y // 8
            shifted = x + (4 if row % 2 else 0)
            mortar = (y % 8 == 0) or (shifted % 16 == 0)
            indices[y * SIZE + x] = 220 if mortar else 60 + ((x * 7 + y * 13) % 40)
    return indices, palette


def fence_texture():
    # Index 255 = hole (blue by convention); the bars use a green ramp
    palette = ramp_palette([(0, (10, 40, 10)), (254, (120, 230, 120))])
    palette[255 * 3:255 * 3 + 3] = bytes((0, 0, 255))
    indices = bytearray(SIZE * SIZE)
    for y in range(SIZE):
        for x in range(SIZE):
            diagonal_a = (x + y) % 16 < 4
            diagonal_b = (x - y) % 16 < 4
            frame = x < 4 or y < 4 or x >= SIZE - 4 or y >= SIZE - 4
            indices[y * SIZE + x] = (100 + (x + y) % 120) if (diagonal_a or diagonal_b or frame) else 255
    return indices, palette


def normal_sprite():
    # Concentric red/yellow rings over a blue square: fully opaque, including index 255
    palette = ramp_palette([(0, (20, 30, 160)), (100, (220, 40, 40)), (200, (250, 230, 60)), (255, (255, 255, 255))])
    indices = bytearray(SIZE * SIZE)
    for y in range(SIZE):
        for x in range(SIZE):
            d = radial(x, y)
            if d > 0.95:
                indices[y * SIZE + x] = 0
            else:
                indices[y * SIZE + x] = 100 if int(d * 8) % 2 else 200
    indices[0] = 255  # An index-255 texel that must stay visible (white) in this format
    return indices, palette


def additive_frames():
    # Black at index 0 adds nothing; the glow ramps black -> orange -> white
    palette = ramp_palette([(0, (0, 0, 0)), (160, (255, 120, 20)), (255, (255, 255, 230))])
    frames = []
    for f in range(4):
        radius = 0.55 + 0.12 * f  # The glow grows over the 4 frames so the animation is visible
        indices = bytearray(SIZE * SIZE)
        for y in range(SIZE):
            for x in range(SIZE):
                v = max(0.0, 1.0 - radial(x, y) / radius)
                indices[y * SIZE + x] = int(round(255 * v))
        frames.append(indices)
    return frames, palette


def indexalpha_sprite():
    # Only palette[255] (cyan) should ever be seen. Every other entry is a loud red so a
    # loader that uses the palette normally shows red instead of cyan.
    palette = bytearray(256 * 3)
    for i in range(255):
        palette[i * 3:i * 3 + 3] = bytes((255, 0, 0))
    palette[255 * 3:255 * 3 + 3] = bytes((0, 220, 255))
    indices = bytearray(SIZE * SIZE)
    for y in range(SIZE):
        for x in range(SIZE):
            # Left to right alpha gradient (0 at x=0, 255 at the right edge), faded at the
            # top and bottom rows so both directions of blending show
            horizontal = x / (SIZE - 1)
            vertical = min(1.0, min(y, SIZE - 1 - y) / 8.0)
            indices[y * SIZE + x] = int(round(255 * horizontal * vertical))
    return indices, palette


def alphatest_sprite():
    # A yellow disc with a grid of round holes; index 255 (blue) marks the holes and the outside
    palette = ramp_palette([(0, (120, 60, 0)), (254, (255, 230, 40))])
    palette[255 * 3:255 * 3 + 3] = bytes((0, 0, 255))
    indices = bytearray(SIZE * SIZE)
    for y in range(SIZE):
        for x in range(SIZE):
            hole = math.hypot((x % 16) - 7.5, (y % 16) - 7.5) < 4.0
            inside = radial(x, y) < 0.95
            indices[y * SIZE + x] = 255 if (hole or not inside) else 80 + (y * 2)
    return indices, palette


def main():
    out_dir = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'test_assets')
    out_dir = os.path.abspath(out_dir)
    os.makedirs(out_dir, exist_ok=True)

    brick, brick_pal = brick_texture()
    fence, fence_pal = fence_texture()
    write_wad3(os.path.join(out_dir, 'test.wad'), [
        ('brick', SIZE, SIZE, brick, brick_pal),
        ('{fence', SIZE, SIZE, fence, fence_pal),
    ])

    image, palette = normal_sprite()
    write_spr(os.path.join(out_dir, 'test_normal.spr'), 0, palette, [image])

    frames, palette = additive_frames()
    write_spr(os.path.join(out_dir, 'test_additive.spr'), 1, palette, [],
              groups=[([0.15, 0.30, 0.45, 0.60], frames)])

    image, palette = indexalpha_sprite()
    write_spr(os.path.join(out_dir, 'test_indexalpha.spr'), 2, palette, [image])

    image, palette = alphatest_sprite()
    write_spr(os.path.join(out_dir, 'test_alphatest.spr'), 3, palette, [image])

    # Whole cycles in every part (440 Hz * 0.25 s = 110), so the tones and the loop join
    # without a click
    write_wav(os.path.join(out_dir, 'sound', 'test_tone.wav'), 22050, 16, 1,
              [(v,) for v in sine(440, 0.5, 22050)])
    write_wav(os.path.join(out_dir, 'sound', 'test_tone8.wav'), 11025, 8, 1,
              [(v,) for v in sine(660, 0.5, 11025)])
    write_wav(os.path.join(out_dir, 'sound', 'test_stereo.wav'), 44100, 16, 2,
              list(zip(sine(330, 0.5, 44100), sine(550, 0.5, 44100))))
    intro = sine(220, 0.25, 22050)
    looped = sine(440, 0.25, 22050)
    tail = [0.0] * int(0.1 * 22050)
    write_wav(os.path.join(out_dir, 'sound', 'test_loop.wav'), 22050, 16, 1,
              [(v,) for v in intro + looped + tail], loop=(len(intro), len(looped)))

    write_weapon_sounds(out_dir)

    for folder, _, files in sorted(os.walk(out_dir)):
        for name in sorted(files):
            path = os.path.join(folder, name)
            print('%-24s %7d bytes' % (os.path.relpath(path, out_dir).replace(os.sep, '/'), os.path.getsize(path)))
    return 0


if __name__ == '__main__':
    sys.exit(main())
