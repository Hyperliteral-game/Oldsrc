#!/usr/bin/env python3
"""Write a small synthetic GoldSrc BSP v30 map for parser tests.

The map is a closed box room split into slab leaves along X, plus a func_wall
brush model. It uses only the standard library and contains no game assets:
every texture, lightmap and visibility row is generated here.

Besides the .bsp, a plain-text manifest with the values the parser must
reproduce (counts, face lightmap layouts, decompressed PVS rows, point
queries) is written next to it, so the C++ test does not trust its own math.
It also writes the cyclers' model files, and the models the class defaults give the
monster_scientist and the weapon_crowbar, into models/ (copy them to valve/models/)
and oldsrc_test.wad, the WAD named in the map's worldspawn, with the
textures the map does not embed (-0tile, -1tile and {fence), so the engine can
draw it, plus a see-through '{grate' texture for testing alpha-tested brushes,
and the six sides of the map's sky as gfx/env/oldsrc_testsky<side>.tga.

What the map shows, for checking the renderer:
  - +0lava, +1lava, +2lava: an animated texture (red, yellow, magenta frames with
    the frame number drawn on them) on the end walls; +alava (green) is its
    alternate frame set, shown by brush entities with a non-zero "frame".
  - -0tile, -1tile: random tiling variants (light and dark) on the floor.
  - a func_wall with the alpha-tested {fence texture across the room.
  - a sky ceiling; each sky side has its own colour and its name (RT, BK, LF,
    FT, UP, DN) written on it, with a white bar along the top edge of the image,
    so the orientation of every side can be read from a screenshot.
  - light entities with styles: style 32 flickers ("pattern") on the end walls,
    style 33 starts switched off (spawnflags 1) on the north wall.
  - two cyclers with the studio model models/oldsrc_test.mdl (see make_test_mdl.py)
    between the player start and the fence, playing its looping "rotate" sequence: the
    left one with skin 0 and body 0, the right one with skin 1 (red), body 1 (an extra
    post) and framerate 0.5. Between them, a monster_scientist "sci" without a "model" key, put
    40 units above the floor with "body" -1: the engine's class defaults give it
    models/scientist.mdl (see make_test_mdl.py), it drops to the floor, gets one of the four
    heads and loops its idles. A weapon_crowbar without a "model" key lies in front of the
    player start (put 24 units up, it drops too). Walking back from the player start into the
    trigger_once behind it fires the scripted_sequence "sci_script", which makes the scientist
    play "wave" once.
  - entities for the entity system (see TRIGGER_ENTITIES): the first wall is a func_door,
    the fence a func_wall_toggle, and a trigger_once fires a multi_manager that hides the
    fence, shows an env_sprite and opens the door. Behind the fence: a monster_oldsrc_test
    whose model comes from oldsrc_test.fgd (copied next to the map), a game_spinner and an
    animated additive env_sprite.
  - a movement course in the west end of the room (x -640 to -384, behind the player
    start), see COURSE below: stairs of 16-unit steps up to a landing, a ledge to jump
    onto, a low beam to crouch under, a ramp the player can walk up and a steeper one
    (normal below 0.7) that it slides down.
  - with --second-map, a level change: see LANDMARK_NAME below.

Clip hulls: the course is solid in all four hulls. Hull 0 (the render tree) splits the
slab leaves it lies in with the brushes' own planes. Hulls 1 to 3 are built like a map
compiler does it: every brush is grown by the hull's box (each plane is pushed out by the
box's extent along its normal, and the box-aligned bevel planes of the grown brush are
added so its corners are not too sharp), and a point is solid when it is inside any grown
brush. See expand_brush and clip_union.

Usage: python make_test_bsp.py [output_dir] [--wall-rendermode N] [--wall-renderamt N]
                               [--wall-texture NAME] [--wall-frame N] [--wall-class NAME]
                               [--wall-angles "P Y R"] [--name NAME] [--second-map NAME2]
    output_dir          default: tools/out
    --wall-rendermode   func_wall "rendermode" (0 normal, 2 texture, 4 solid, 5 additive), default 0
    --wall-renderamt    func_wall "renderamt" (0..255), only written with --wall-rendermode
    --wall-texture      texture of the func_wall instead of brick, looked up in the WAD
                        (for example {grate, or +0lava to see its animation)
    --wall-frame        func_wall "frame"; non-zero shows the alternate (+a..+j) frames
    --wall-class        classname of the first wall instead of func_door (only a func_door gets the
                        door's keys), for example func_wall, or func_breakable, which keeps its pitch
                        and roll where func_wall clears them
    --wall-angles       "angles" of the first wall: "pitch yaw roll". The wall has no origin brush,
                        so it turns about the map origin, like any brush entity without one
    --name              file name of the map and manifest without extension, default test_box
    --second-map        also write a second map NAME2 (for example test_box2) and link the two with
                        info_landmark + trigger_changelevel pairs, so the player can walk from one
                        to the other and back (see LANDMARK_NAME)
"""

import argparse
import math
import os
import shutil
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import make_test_mdl  # noqa: E402  (the cyclers' model)

# Lump order of the version 30 header.
LUMP_ENTITIES, LUMP_PLANES, LUMP_TEXTURES, LUMP_VERTICES, LUMP_VISIBILITY, \
    LUMP_NODES, LUMP_TEXINFO, LUMP_FACES, LUMP_LIGHTING, LUMP_CLIPNODES, \
    LUMP_LEAFS, LUMP_MARKSURFACES, LUMP_EDGES, LUMP_SURFEDGES, LUMP_MODELS = range(15)

CONTENTS_EMPTY = -1
CONTENTS_SOLID = -2

TEX_SPECIAL = 1

# Room interior. Slab width 32 over 1280 units gives 40 leaves, so PVS rows
# are 5 bytes long and contain zero runs worth compressing.
ROOM_MIN = (-640, -128, 0)
ROOM_MAX = (640, 128, 128)
SLAB_WIDTH = 32
NUM_SLABS = (ROOM_MAX[0] - ROOM_MIN[0]) // SLAB_WIDTH
# Synthetic visibility: a slab sees the slabs within this distance. Not what a
# vis compiler would compute for an open room, but a valid row the engine can
# use, and it produces both literal bytes and zero runs.
VIS_RANGE = 3

# func_wall brush (model 1), in world coordinates.
WALL_MIN = (100, -32, 0)
WALL_MAX = (164, 32, 96)
# Second func_wall (model 2): a thin fence across most of the room, with holes to see through.
FENCE_MIN = (-160, -96, 0)
FENCE_MAX = (-156, 96, 112)

SKY_NAME = "oldsrc_testsky"

# The first wall is a func_door by default (--wall-class): named "door", it slides 54 units
# towards +Y (angle 90: its 64 unit width less 2 and the lip of 8) and stays open.
DOOR_KEYS = '"targetname" "door"\n"angle" "90"\n"speed" "64"\n"lip" "8"\n"wait" "-1"\n'

# Entities for testing the entity system. Walking into the trigger_once (x -208..-176, the whole
# width of the room just in front of the fence, which a walking player cannot get past) fires
# the multi_manager "mm", which at once hides the fence (a func_wall_toggle) and shows the
# "glow" env_sprite, and half a second later opens the door.
# "ent_fire relay" does the same through a trigger_relay. Behind the fence stand a
# monster_oldsrc_test without a "model" key, whose model comes from tools/oldsrc_test.fgd, a
# game_spinner (a class of the demo game.dll) that turns its model, and an always animating
# env_sprite with the 4-frame additive test sprite.
TRIGGER_ENTITIES = (
    '{\n"classname" "trigger_once"\n"origin" "-192 0 64"\n"mins" "-16 -128 -64"\n"maxs" "16 128 64"\n"target" "mm"\n}\n'
    '{\n"classname" "multi_manager"\n"targetname" "mm"\n"origin" "0 0 16"\n"fence" "0"\n"glow" "0"\n"door" "0.5"\n}\n'
    '{\n"classname" "trigger_relay"\n"targetname" "relay"\n"target" "mm"\n"origin" "0 0 24"\n}\n'
    '{\n"classname" "env_sprite"\n"targetname" "glow"\n"model" "test_indexalpha.spr"\n"origin" "40 0 64"\n'
    '"scale" "0.75"\n"rendermode" "0"\n}\n'
    '{\n"classname" "env_sprite"\n"model" "test_additive.spr"\n"origin" "-60 -100 96"\n"framerate" "4"\n'
    '"rendermode" "5"\n"renderamt" "255"\n"scale" "0.5"\n}\n'
    '{\n"classname" "monster_oldsrc_test"\n"origin" "-60 -64 0"\n"angles" "0 180 0"\n}\n'
    '{\n"classname" "game_spinner"\n"targetname" "spinner"\n"origin" "-60 64 0"\n"speed" "120"\n}\n'
)
# Entities that only have a classname, as Half-Life maps leave them: the engine's class defaults
# give their models (models/scientist.mdl and models/w_crowbar.mdl, written by make_test_mdl.py).
# The trigger_once behind the player start (x -376..-344) fires the scripted_sequence.
CLASS_DEFAULT_ENTITIES = (
    '{\n"classname" "monster_scientist"\n"targetname" "sci"\n"origin" "-232 0 40"\n"angles" "0 180 0"\n"body" "-1"\n}\n'
    '{\n"classname" "weapon_crowbar"\n"origin" "-270 -30 24"\n"angles" "0 60 0"\n}\n'
    '{\n"classname" "scripted_sequence"\n"targetname" "sci_script"\n"origin" "-232 0 0"\n"m_iszEntity" "sci"\n'
    '"m_iszPlay" "wave"\n"spawnflags" "4"\n}\n'
    '{\n"classname" "trigger_once"\n"origin" "-360 0 64"\n"mins" "-16 -128 -64"\n"maxs" "16 128 64"\n"target" "sci_script"\n}\n'
)

# Combat: a game.dll target with a hit box per hit group (models/oldsrc_target.mdl), the pistol
# and a clip of rounds lying on the floor near the player start. They come last, after the
# level change entities, so the indexes of everything before them stay where they were.
COMBAT_ENTITIES = (
    '{\n"classname" "game_target"\n"targetname" "target"\n"origin" "-250 60 0"\n"angles" "0 180 0"\n}\n'
    '{\n"classname" "weapon_9mmhandgun"\n"origin" "-300 -60 24"\n}\n'
    '{\n"classname" "ammo_9mmclip"\n"origin" "-290 -90 24"\n}\n'
)

# The AI test map (--ai-map): the box room with one full height wall across most of its width, so
# a monster on one side has to walk through the gap at the north end to reach the player on the
# other. The wall is a world brush added to COURSE (solid in every hull, so the walking graph and
# the traces see it); the entities are only the player, a pistol, a light and the monster.
AI_WALL = ("aiwall", "box", (140, -128, 0), (172, 32, 128))
AI_MAP_ENTITIES = (
    '{\n"classname" "worldspawn"\n"wad" "\\oldsrc\\test\\oldsrc_test.wad"\n"skyname" "' + SKY_NAME + '"\n'
    '"message" "AI test room {test}"\n"mapversion" "220"\n}\n'
    '{\n"classname" "info_player_start"\n"origin" "20 -70 37"\n"angle" "0"\n}\n'
    '{\n"classname" "light"\n"origin" "0 0 100"\n"_light" "255 240 200 300"\n}\n'
    '{\n"classname" "light"\n"origin" "300 0 100"\n"_light" "255 240 200 300"\n}\n'
    '{\n"classname" "weapon_9mmhandgun"\n"origin" "-40 -70 24"\n}\n'
    '{\n"classname" "monster_aitest"\n"targetname" "npc"\n"origin" "380 -70 0"\n"angles" "0 180 0"\n}\n'
)

# The monster play test (--people-map): the same room without the wall, with only the player, a light
# and a pistol. The monsters are created by the test's console script (ent_create), so each part of the
# test starts when it is ready.
PEOPLE_MAP_ENTITIES = (
    '{\n"classname" "worldspawn"\n"wad" "\\oldsrc\\test\\oldsrc_test.wad"\n"skyname" "' + SKY_NAME + '"\n'
    '"message" "People test room {test}"\n"mapversion" "220"\n}\n'
    '{\n"classname" "info_player_start"\n"origin" "20 60 37"\n"angle" "270"\n}\n'
    '{\n"classname" "light"\n"origin" "0 0 100"\n"_light" "255 240 200 300"\n}\n'
    '{\n"classname" "light"\n"origin" "300 0 100"\n"_light" "255 240 200 300"\n}\n'
    '{\n"classname" "light"\n"origin" "-300 0 100"\n"_light" "255 240 200 300"\n}\n'
)

# Level change between the map and a second one (--second-map). The second map is the same room
# with other entities (the first wall a func_wall in +0lava, no fence, door or trigger_once), and
# its info_landmark stands SECOND_MAP_SHIFT units further west than the first map's, so the east
# end of the first map lines up with the open middle of the second (west of it is the movement
# course, where a player would arrive inside a step).
#   first map:  landmark at x 512; walking east, the player's box reaches the trigger_changelevel
#               (x 496..528) at origin x 480 and arrives in the second map at x 480 - 768 = -288,
#               between its return trigger (x -416..-384) and the wall. 0.5 s later the
#               changetarget shows the "arrived" sprite in front of it.
#   second map: landmark at x -256; walking west, the box reaches the way back at origin x -368
#               and arrives in the first map at x 400, west of the trigger it came through. The
#               changetarget there shows the first map's "glow" sprite.
# A player standing at x 352..416 of the first map maps to inside the second map's way back:
# "changelevel <second map> box_link" from there tests that arriving inside a trigger_changelevel
# does not bounce the player back.
LANDMARK_NAME = "box_link"
SECOND_MAP_SHIFT = 768
FIRST_LANDMARK = (512, 0, 64)
SECOND_LANDMARK = (FIRST_LANDMARK[0] - SECOND_MAP_SHIFT, 0, 64)
SECOND_RETURN_X = -400  # centre of the second map's trigger_changelevel, 32 wide


def changelevel_entities(landmark, trigger_x, next_map, change_target):
    return ('{\n"classname" "info_landmark"\n"targetname" "' + LANDMARK_NAME + '"\n'
            '"origin" "%g %g %g"\n}\n' % landmark +
            '{\n"classname" "trigger_changelevel"\n"origin" "%g 0 64"\n"mins" "-16 -128 -64"\n"maxs" "16 128 64"\n' % trigger_x +
            '"map" "' + next_map + '"\n"landmark" "' + LANDMARK_NAME + '"\n"changetarget" "' + change_target + '"\n'
            '"changedelay" "0.5"\n}\n')


def second_map_entities(first_map):
    return (
        '{\n"classname" "worldspawn"\n"wad" "\\oldsrc\\test\\oldsrc_test.wad"\n"skyname" "' + SKY_NAME + '"\n'
        '"message" "Second box {test}"\n"mapversion" "220"\n}\n'
        '{\n"classname" "info_player_start"\n"origin" "200 -80 37"\n"angle" "180"\n}\n'
        '{\n"classname" "light"\n"origin" "0 0 100"\n"_light" "255 240 200 300"\n}\n'
        '{\n"classname" "func_wall"\n"model" "*1"\n"rendermode" "0"\n}\n'
        '{\n"classname" "cycler"\n"model" "models/oldsrc_test.mdl"\n"origin" "-160 -64 0"\n"angles" "0 90 0"\n'
        '"sequence" "1"\n"skin" "1"\n}\n'
        '{\n"classname" "env_sprite"\n"targetname" "arrived"\n"model" "test_indexalpha.spr"\n"origin" "-120 0 64"\n'
        '"scale" "0.75"\n"rendermode" "0"\n}\n'
        + changelevel_entities(SECOND_LANDMARK, SECOND_RETURN_X, first_map, "glow")
    )


# Movement course, in the west end of the room. Every brush is (name, kind, mins, maxs) where
# kind "box" is an axis-aligned box and "ramp-x" a wedge over the box that rises from z = mins
# at x = maxs to z = maxs at x = mins (towards -X), so it is climbed walking away from the
# player start. The y bands: stairs north, then the ledge, then the low beam and the steep
# ramp, and the walkable ramp south. Everything leaves at least 72 units (a standing player)
# under the 128-unit ceiling where a player can stand.
COURSE = [
    # Stairs: 16-unit steps, 32 deep, up to a landing at 48
    ("step1", "box", (-416, 64, 0), (-384, 128, 16)),
    ("step2", "box", (-448, 64, 0), (-416, 128, 32)),
    ("landing", "box", (-640, 64, 0), (-448, 128, 48)),
    # A 40-unit ledge: too high to step onto (18), low enough to jump onto (45)
    ("ledge", "box", (-544, 0, 0), (-480, 64, 40)),
    # A beam with a 40-unit opening under it: the standing hull (72) does not fit, the
    # crouching one (36) does. A gap of exactly 36 would not do: traces stop 1/32 unit short
    # of every surface, so a crouching player on the floor is a little more than 36 tall.
    ("beam", "box", (-480, -64, 40), (-448, 0, 128)),
    # Steep ramp: 48 up over 24, normal z 0.45 (under 0.7), so the player slides off it, against
    # a block as high as its top
    ("steep", "ramp-x", (-600, -64, 0), (-576, 0, 48)),
    ("steepblock", "box", (-640, -64, 0), (-600, 0, 48)),
    # Walkable ramp: 32 up over 64, normal z 0.89, onto a plateau at 32
    ("ramp", "ramp-x", (-448, -128, 0), (-384, -64, 32)),
    ("plateau", "box", (-640, -128, 0), (-448, -64, 32)),
]

# Engine hull sizes for hulls 1..3 (standing, large, crouching).
HULL_SIZES = {
    1: ((-16, -16, -36), (16, 16, 36)),
    2: ((-32, -32, -32), (32, 32, 32)),
    3: ((-16, -16, -18), (16, 16, 18)),
}

# Texture table. Names follow the WAD conventions: +N animated frames,
# -N random tiling, sky special. A trailing None is a missing texture (-1).
TEXTURES = [
    ("brick", 64, 64, True),
    ("+0lava", 32, 32, True),
    ("+1lava", 32, 32, True),
    ("-0tile", 64, 64, False),
    ("-1tile", 64, 64, False),
    ("sky", 128, 128, False),
    None,
    # No face uses these two: a texture animation includes every frame in the BSP's texture
    # list, as compilers store them.
    ("+2lava", 32, 32, True),
    ("+alava", 32, 32, True),
    ("{fence", 64, 64, False),
]
# Colour of each lava frame (and of the alternate frame)
LAVA_COLORS = {"+0lava": (230, 40, 20), "+1lava": (240, 220, 30), "+2lava": (220, 40, 220), "+alava": (40, 210, 60)}
TEX_INDEX = {t[0]: i for i, t in enumerate(TEXTURES) if t}


def dot(a, b):
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]


def sub(a, b):
    return (a[0] - b[0], a[1] - b[1], a[2] - b[2])


def cross(a, b):
    return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])


class Builder:
    def __init__(self):
        self.planes = []
        self.plane_lookup = {}
        self.vertices = []
        self.vertex_lookup = {}
        # Edge 0 is reserved: surfedge 0 could not be negated to reverse it.
        self.edges = [(0, 0)]
        self.edge_lookup = {}
        self.surfedges = []
        self.texinfos = []
        self.texinfo_lookup = {}
        self.faces = []
        self.face_info = []  # per face: dict used for the manifest
        self.lighting = bytearray()
        self.nodes = []
        self.clipnodes = []
        self.leafs = []
        self.marksurfaces = []

    def plane(self, axis, dist):
        """Axial plane with a positive normal, as compilers store them."""
        key = (axis, dist)
        if key not in self.plane_lookup:
            normal = [0.0, 0.0, 0.0]
            normal[axis] = 1.0
            self.plane_lookup[key] = len(self.planes)
            self.planes.append((tuple(normal), float(dist), axis))
        return self.plane_lookup[key]

    def vertex(self, v):
        if v not in self.vertex_lookup:
            self.vertex_lookup[v] = len(self.vertices)
            self.vertices.append(v)
        return self.vertex_lookup[v]

    def edge(self, a, b):
        if (b, a) in self.edge_lookup:
            return -self.edge_lookup[(b, a)]
        if (a, b) not in self.edge_lookup:
            self.edge_lookup[(a, b)] = len(self.edges)
            self.edges.append((a, b))
        return self.edge_lookup[(a, b)]

    def texinfo(self, normal_axis, tex_name):
        """Axis-aligned projection like the classic map editors use."""
        if normal_axis == 2:
            s, t = (1, 0, 0), (0, -1, 0)
        elif normal_axis == 0:
            s, t = (0, 1, 0), (0, 0, -1)
        else:
            s, t = (1, 0, 0), (0, 0, -1)
        flags = TEX_SPECIAL if tex_name == "sky" else 0
        key = (s, t, tex_name)
        if key not in self.texinfo_lookup:
            self.texinfo_lookup[key] = len(self.texinfos)
            self.texinfos.append((s + (0.0,), t + (0.0,), TEX_INDEX[tex_name], flags))
        return self.texinfo_lookup[key]

    def face(self, corners, plane_axis, plane_dist, inward_normal, tex_name, styles):
        """Add a quad. corners are ordered so that (v0-v1)x(v2-v1) == inward_normal."""
        n = cross(sub(corners[0], corners[1]), sub(corners[2], corners[1]))
        assert all((n[i] > 0) == (inward_normal[i] > 0) and (n[i] < 0) == (inward_normal[i] < 0) for i in range(3))
        plane_num = self.plane(plane_axis, plane_dist)
        side = 0 if inward_normal[plane_axis] > 0 else 1
        return self.add_face(corners, plane_num, side, plane_axis, tex_name, styles)

    def plane_from(self, normal, dist):
        """Any plane, stored as compilers do with its largest normal component positive (axial
        ones through plane()). Returns (index, flipped): flipped means the stored plane faces
        the other way, so the given side of it is the stored plane's back."""
        axis = max(range(3), key=lambda i: abs(normal[i]))
        flipped = normal[axis] < 0
        if flipped:
            normal, dist = tuple(-c for c in normal), -dist
        if all(normal[i] == 0 for i in range(3) if i != axis):
            return self.plane(axis, dist), flipped
        key = (tuple(round(c, 6) for c in normal), round(dist, 4))
        if key not in self.plane_lookup:
            self.plane_lookup[key] = len(self.planes)
            self.planes.append((tuple(normal), float(dist), 3 + axis))
        return self.plane_lookup[key], flipped

    def polygon_face(self, corners, normal, dist, tex_name, styles):
        """Add a convex polygon on any plane, seen from the side normal points to. corners are
        wound so that (v0-v1)x(v2-v1) points along normal."""
        n = cross(sub(corners[0], corners[1]), sub(corners[2], corners[1]))
        assert dot(n, normal) > 0
        plane_num, flipped = self.plane_from(normal, dist)
        # Textures are projected along the normal's main axis, as the classic editors do
        axis = max(range(3), key=lambda i: abs(normal[i]))
        return self.add_face(corners, plane_num, 1 if flipped else 0, axis, tex_name, styles)

    def add_face(self, corners, plane_num, side, plane_axis, tex_name, styles):
        first_edge = len(self.surfedges)
        indices = [self.vertex(c) for c in corners]
        for i in range(len(indices)):
            self.surfedges.append(self.edge(indices[i], indices[(i + 1) % len(indices)]))
        tex_info = self.texinfo(plane_axis, tex_name)
        s_vec, t_vec, _, flags = self.texinfos[tex_info]

        # Lightmap layout with the engine's rules: 16-unit luxels on floored/ceiled bounds.
        ss = [dot(c, s_vec[:3]) + s_vec[3] for c in corners]
        ts = [dot(c, t_vec[:3]) + t_vec[3] for c in corners]
        bmin_s, bmax_s = math.floor(min(ss) / 16), math.ceil(max(ss) / 16)
        bmin_t, bmax_t = math.floor(min(ts) / 16), math.ceil(max(ts) / 16)
        w = bmax_s - bmin_s + 1
        h = bmax_t - bmin_t + 1
        assert (bmax_s - bmin_s) * 16 <= 256 and (bmax_t - bmin_t) * 16 <= 256, "engine rejects extents above 256"

        info = {
            "texmins": (bmin_s * 16, bmin_t * 16),
            "extents": ((bmax_s - bmin_s) * 16, (bmax_t - bmin_t) * 16),
            "size": (w, h),
            "offsets": [],
        }
        if flags & TEX_SPECIAL:
            styles = []
            light_ofs = -1
        else:
            light_ofs = len(self.lighting)
            for si, style in enumerate(styles):
                info["offsets"].append(len(self.lighting))
                # Gradient across the face; each style gets its own blue level.
                for y in range(h):
                    for x in range(w):
                        r = (x * 255) // max(w - 1, 1)
                        g = (y * 255) // max(h - 1, 1)
                        b = (64 + 96 * si) & 0xFF
                        self.lighting += bytes((r, g, b))
        style_bytes = list(styles) + [255] * (4 - len(styles))
        self.faces.append((plane_num, side, first_edge, len(corners), tex_info, style_bytes, light_ofs))
        self.face_info.append(info)
        return len(self.faces) - 1


def box_faces(b, mins, maxs, inward, tex_for, styles_for, x_splits=None):
    """Faces of an axis-aligned box. inward=True faces into the box (room),
    False faces out (solid brush). X-spanning faces are split at x_splits.
    Returns {plane key: [face indices]} so nodes can reference them."""
    x0, y0, z0 = mins
    x1, y1, z1 = maxs
    sign = 1 if inward else -1
    xs = x_splits if x_splits else [x0, x1]
    groups = {}

    def add(key, corners_list, axis, dist, normal, name):
        for corners in corners_list:
            f = b.face(corners, axis, dist, normal, tex_for(name, corners), styles_for(name))
            groups.setdefault(key, []).append(f)

    def orient(corners, normal):
        # Reverse the quad when its winding normal disagrees with the wanted one.
        n = cross(sub(corners[0], corners[1]), sub(corners[2], corners[1]))
        return corners if dot(n, normal) > 0 else corners[::-1]

    def strip(make):
        return [make(xs[i], xs[i + 1]) for i in range(len(xs) - 1)]

    for name, axis, dist, normal, corners_list in (
        ("floor", 2, z0, (0, 0, sign), strip(lambda a, c: [(a, y0, z0), (c, y0, z0), (c, y1, z0), (a, y1, z0)])),
        ("ceiling", 2, z1, (0, 0, -sign), strip(lambda a, c: [(a, y0, z1), (c, y0, z1), (c, y1, z1), (a, y1, z1)])),
        ("south", 1, y0, (0, sign, 0), strip(lambda a, c: [(a, y0, z0), (c, y0, z0), (c, y0, z1), (a, y0, z1)])),
        ("north", 1, y1, (0, -sign, 0), strip(lambda a, c: [(a, y1, z0), (c, y1, z0), (c, y1, z1), (a, y1, z1)])),
        ("west", 0, x0, (sign, 0, 0), [[(x0, y0, z0), (x0, y1, z0), (x0, y1, z1), (x0, y0, z1)]]),
        ("east", 0, x1, (-sign, 0, 0), [[(x1, y0, z0), (x1, y1, z0), (x1, y1, z1), (x1, y0, z1)]]),
    ):
        add((axis, dist), [orient(c, normal) for c in corners_list], axis, dist, normal, name)
    return groups


def build(wall_keys="", wall_texture="brick", wall_class="func_door", second_map=None, first_map=None, ai_map=False):
    b = Builder()

    # World faces, slab-split so every face stays inside one leaf and under 256 texels.
    slab_x = [ROOM_MIN[0] + i * SLAB_WIDTH for i in range(NUM_SLABS + 1)]

    def room_tex(name, corners):
        if name == "ceiling":
            return "sky"
        if name == "floor":
            # Alternate tiling variants per slab like a mapper would.
            return "-0tile" if (int(corners[0][0]) // SLAB_WIDTH) % 2 == 0 else "-1tile"
        if name == "west":
            return "+0lava"
        if name == "east":
            return "+1lava"
        return "brick"

    def room_styles(name):
        # The end walls carry a second, switchable light style to test style offsets; the
        # north wall's second style starts switched off.
        if name in ("west", "east"):
            return [0, 32]
        return [0, 33] if name == "north" else [0]

    world_groups = box_faces(b, ROOM_MIN, ROOM_MAX, True, room_tex, room_styles, slab_x)
    course_face_list = course_faces(b, slab_x)
    world_face_count = len(b.faces)

    # Leaf 0 is the shared solid leaf; slab i is leaf i + 1.
    b.leafs.append(dict(contents=CONTENTS_SOLID, visofs=-1, mins=(0, 0, 0), maxs=(0, 0, 0), marks=[]))
    for i in range(NUM_SLABS):
        x0, x1 = slab_x[i], slab_x[i + 1]
        marks = []
        for key, faces in world_groups.items():
            for f in faces:
                xs = [b.vertices[v][0] for v in face_vertex_indices(b, f)]
                if (key[0] != 0 and min(xs) >= x0 and max(xs) <= x1) or (key[0] == 0 and key[1] in (x0, x1)):
                    marks.append(f)
        # Course faces on a slab boundary go into both slabs, like the end walls
        for f in course_face_list:
            xs = [b.vertices[v][0] for v in face_vertex_indices(b, f)]
            if min(xs) >= x0 - EPSILON and max(xs) <= x1 + EPSILON:
                marks.append(f)
        b.leafs.append(dict(contents=CONTENTS_EMPTY, visofs=0,
                            mins=(x0, ROOM_MIN[1], ROOM_MIN[2]), maxs=(x1, ROOM_MAX[1], ROOM_MAX[2]), marks=marks))

    # The AI test room has every slab see every other: a monster and the wall between it and the
    # player have to be drawn from anywhere in it.
    # Visibility rows, run-length compressed exactly like the vis compiler does.
    visibility = bytearray()
    pvs_rows = {}
    row_size = (NUM_SLABS + 7) // 8
    for i in range(NUM_SLABS):
        row = bytearray(row_size)
        for j in range(NUM_SLABS):
            if abs(i - j) <= (NUM_SLABS if ai_map else VIS_RANGE):
                row[j >> 3] |= 1 << (j & 7)
        pvs_rows[i + 1] = bytes(row)
        b.leafs[i + 1]["visofs"] = len(visibility)
        visibility += compress_vis(row)

    # Hull 0 tree: six box planes in a chain, then a balanced split over the slabs.
    def bounds_node(plane, children, faces, mins, maxs):
        b.nodes.append(dict(plane=plane, children=children, faces=faces, mins=mins, maxs=maxs))
        return len(b.nodes) - 1

    def faces_range(face_list):
        if not face_list:
            return (0, 0)
        assert face_list == list(range(face_list[0], face_list[0] + len(face_list)))
        return (face_list[0], len(face_list))

    course_planes = [(mins, maxs, course_brush_planes(kind, mins, maxs)) for _, kind, mins, maxs in COURSE]

    def solid_nodes(brushes, empty_ref, lo, hi):
        """Hull 0 nodes inside the box lo..hi: leaf 0 (solid) inside any of the brushes,
        empty_ref elsewhere. Planes the whole box is behind are left out. Unlike clip_union
        this is a tree, with the remaining brushes copied under every plane, because the
        renderer walks from leaves up to their parent nodes."""
        if not brushes:
            return empty_ref
        corners = [(x, y, z) for x in (lo[0], hi[0]) for y in (lo[1], hi[1]) for z in (lo[2], hi[2])]
        planes = [(n, d) for n, d in brushes[0] if any(dot(n, c) > d + EPSILON for c in corners)]
        if not planes:
            return -1
        chain = []
        for n, d in planes:
            index, flipped = b.plane_from(n, d)
            chain.append((bounds_node(index, [0, 0], (0, 0), lo, hi), flipped))
        for k, (node, flipped) in enumerate(chain):
            inside = chain[k + 1][0] if k + 1 < len(chain) else -1
            outside = solid_nodes(brushes[1:], empty_ref, lo, hi)
            b.nodes[node]["children"] = [inside, outside] if flipped else [outside, inside]
        return chain[0][0]

    def build_slabs(lo, hi):
        """Node splitting slabs [lo, hi); returns a child reference."""
        if hi - lo == 1:
            # A slab the course reaches into is split by the course's brushes
            x0, x1 = slab_x[lo], slab_x[lo + 1]
            inside = [planes for mins, maxs, planes in course_planes if mins[0] < x1 and maxs[0] > x0]
            return solid_nodes(inside, -(lo + 1) - 1, (x0, ROOM_MIN[1], ROOM_MIN[2]), (x1, ROOM_MAX[1], ROOM_MAX[2]))
        mid = (lo + hi) // 2
        index = bounds_node(b.plane(0, slab_x[mid]), [0, 0], (0, 0),
                            (slab_x[lo], ROOM_MIN[1], ROOM_MIN[2]), (slab_x[hi], ROOM_MAX[1], ROOM_MAX[2]))
        # Front (x >= split) holds the higher slabs.
        b.nodes[index]["children"] = [build_slabs(mid, hi), build_slabs(lo, mid)]
        return index

    chain = [
        ((0, ROOM_MIN[0]), True), ((0, ROOM_MAX[0]), False),
        ((1, ROOM_MIN[1]), True), ((1, ROOM_MAX[1]), False),
        ((2, ROOM_MIN[2]), True), ((2, ROOM_MAX[2]), False),
    ]
    chain_nodes = [bounds_node(b.plane(axis, dist), [0, 0], faces_range(world_groups[(axis, dist)]), ROOM_MIN, ROOM_MAX)
                   for (axis, dist), _ in chain]
    slab_root = build_slabs(0, NUM_SLABS)
    for k, (_, inside_front) in enumerate(chain):
        inside = chain_nodes[k + 1] if k + 1 < len(chain_nodes) else slab_root
        outside = -1  # leaf 0, the shared solid leaf
        b.nodes[chain_nodes[k]]["children"] = [inside, outside] if inside_front else [outside, inside]

    # Clip hulls: the same box shrunk by each hull's extents, solid outside; inside it the
    # course's brushes grown by the hull.
    world_hulls = {}
    for hull, (hmins, hmaxs) in HULL_SIZES.items():
        lo = tuple(ROOM_MIN[i] - hmins[i] for i in range(3))
        hi = tuple(ROOM_MAX[i] - hmaxs[i] for i in range(3))
        course = clip_union(b, [expand_brush(planes, hmins, hmaxs) for _, _, planes in course_planes])
        world_hulls[hull] = clip_box(b, lo, hi, inside=course, outside=CONTENTS_SOLID)

    # func_walls: their own faces, nodes and two private leaves (solid inside, empty outside).
    def brush_model(mins, maxs, texture):
        first_face = len(b.faces)
        groups = box_faces(b, mins, maxs, False, lambda n, c: texture, lambda n: [0])
        face_count = len(b.faces) - first_face
        solid_leaf = len(b.leafs)
        b.leafs.append(dict(contents=CONTENTS_SOLID, visofs=-1, mins=mins, maxs=maxs, marks=[]))
        empty_leaf = len(b.leafs)
        b.leafs.append(dict(contents=CONTENTS_EMPTY, visofs=-1, mins=mins, maxs=maxs, marks=[]))
        chain_list = []
        for axis in range(3):
            for dist, inside_front in ((mins[axis], True), (maxs[axis], False)):
                chain_list.append((bounds_node(b.plane(axis, dist), [0, 0], faces_range(groups[(axis, dist)]), mins, maxs), inside_front))
        for k, (node, inside_front) in enumerate(chain_list):
            inside = chain_list[k + 1][0] if k + 1 < len(chain_list) else -(solid_leaf + 1)
            outside = -(empty_leaf + 1)
            b.nodes[node]["children"] = [inside, outside] if inside_front else [outside, inside]
        hulls = {}
        for hull, (hmins, hmaxs) in HULL_SIZES.items():
            lo = tuple(mins[i] + hmins[i] for i in range(3))
            hi = tuple(maxs[i] + hmaxs[i] for i in range(3))
            hulls[hull] = clip_box(b, lo, hi, inside=CONTENTS_SOLID, outside=CONTENTS_EMPTY)
        model = dict(mins=mins, maxs=maxs, origin=(0, 0, 0),
                     heads=[chain_list[0][0], hulls[1], hulls[2], hulls[3]],
                     visleafs=0, firstface=first_face, numfaces=face_count)
        return model, (solid_leaf, empty_leaf)

    wall_model, wall_leaves = brush_model(WALL_MIN, WALL_MAX, wall_texture)
    fence_model, _ = brush_model(FENCE_MIN, FENCE_MAX, "{fence")

    models = [
        dict(mins=ROOM_MIN, maxs=ROOM_MAX, origin=(0, 0, 0),
             heads=[chain_nodes[0], world_hulls[1], world_hulls[2], world_hulls[3]],
             visleafs=NUM_SLABS, firstface=0, numfaces=world_face_count),
        wall_model,
        fence_model,
    ]

    for leaf in b.leafs:
        leaf["firstmark"] = len(b.marksurfaces)
        b.marksurfaces += leaf["marks"]

    entities = (
        '{\n"classname" "worldspawn"\n"wad" "\\oldsrc\\test\\oldsrc_test.wad"\n"skyname" "' + SKY_NAME + '"\n'
        '"message" "Box room {test}"\n"mapversion" "220"\n}\n'
        '{\n"classname" "info_player_start"\n"origin" "-320 0 37"\n"angle" "0"\n}\n'
        '{\n"classname" "light"\n"origin" "0 0 100"\n"_light" "255 240 200 300"\n}\n'
        '{\n"classname" "' + wall_class + '"\n"model" "*1"\n' + (wall_keys or '"rendermode" "0"\n') +
        (DOOR_KEYS if wall_class == "func_door" else '') + '}\n'
        '{\n"classname" "func_wall_toggle"\n"targetname" "fence"\n"model" "*2"\n"rendermode" "4"\n"renderamt" "255"\n}\n'
        '{\n"classname" "light"\n"origin" "560 0 64"\n"_light" "255 128 64 200"\n"style" "32"\n'
        '"pattern" "mmamammmmammamamaaamammma"\n}\n'
        '{\n"classname" "light"\n"origin" "0 100 64"\n"_light" "128 160 255 200"\n"style" "33"\n'
        '"spawnflags" "1"\n}\n'
        '{\n"classname" "cycler"\n"model" "models/oldsrc_test.mdl"\n"origin" "-232 -48 0"\n"angles" "0 0 0"\n'
        '"sequence" "1"\n}\n'
        '{\n"classname" "cycler"\n"model" "models/oldsrc_test.mdl"\n"origin" "-232 48 0"\n"angles" "0 180 0"\n'
        '"sequence" "1"\n"skin" "1"\n"body" "1"\n"framerate" "0.5"\n}\n'
        + CLASS_DEFAULT_ENTITIES
        + TRIGGER_ENTITIES
    )
    if second_map:
        entities += changelevel_entities(FIRST_LANDMARK, FIRST_LANDMARK[0], second_map, "arrived")
    entities += COMBAT_ENTITIES
    if first_map:
        entities = second_map_entities(first_map)
    if ai_map:
        entities = AI_MAP_ENTITIES if ai_map is True else ai_map

    return b, dict(entities=entities, visibility=bytes(visibility), models=models, pvs_rows=pvs_rows,
                   wall_leaves=wall_leaves)


def face_vertex_indices(b, f):
    _, _, first, count, _, _, _ = b.faces[f]
    out = []
    for se in b.surfedges[first:first + count]:
        out.append(b.edges[se][0] if se >= 0 else b.edges[-se][1])
    return out


def clip_box(b, lo, hi, inside, outside):
    """Chain of six clipnodes classifying a box; returns the first clipnode index."""
    first = len(b.clipnodes)
    steps = []
    for axis in range(3):
        steps.append((b.plane(axis, lo[axis]), True))
        steps.append((b.plane(axis, hi[axis]), False))
    for k, (plane, inside_front) in enumerate(steps):
        nxt = first + k + 1 if k + 1 < len(steps) else inside
        b.clipnodes.append((plane, (nxt, outside) if inside_front else (outside, nxt)))
    return first


# Convex brushes and windings for the movement course. A brush is a list of outward planes
# (normal, dist): a point x is inside when dot(normal, x) <= dist for every one of them.
EPSILON = 0.01


def course_brush_planes(kind, mins, maxs):
    planes = [((-1, 0, 0), -mins[0]), ((0, 1, 0), maxs[1]), ((0, -1, 0), -mins[1]), ((0, 0, -1), -mins[2])]
    if kind == "box":
        planes += [((1, 0, 0), maxs[0]), ((0, 0, 1), maxs[2])]
    else:
        # ramp-x: the slope runs from (maxs x, mins z) up to (mins x, maxs z); its low edge
        # replaces the +X face
        run, rise = maxs[0] - mins[0], maxs[2] - mins[2]
        length = math.hypot(run, rise)
        normal = (rise / length, 0.0, run / length)
        planes.append((normal, dot(normal, (maxs[0], 0, mins[2]))))
    return planes


def snap(v):
    """Coordinates within 1/1000 of a whole number become that number, so vertices that the
    clipping math put a hair apart are shared."""
    return tuple(float(round(c)) if abs(c - round(c)) < 0.001 else c for c in v)


def winding_area2(points):
    total = (0.0, 0.0, 0.0)
    for i in range(1, len(points) - 1):
        c = cross(sub(points[i], points[0]), sub(points[i + 1], points[0]))
        total = (total[0] + c[0], total[1] + c[1], total[2] + c[2])
    return math.sqrt(dot(total, total))


def clean_winding(points):
    """Drops repeated and collinear points; None when nothing with an area is left."""
    out = []
    for p in points:
        p = snap(p)
        if not out or any(abs(p[i] - out[-1][i]) > EPSILON for i in range(3)):
            out.append(p)
    while len(out) > 1 and all(abs(out[0][i] - out[-1][i]) <= EPSILON for i in range(3)):
        out.pop()
    changed = True
    while changed and len(out) >= 3:
        changed = False
        for i in range(len(out)):
            a, p, c = out[i - 1], out[i], out[(i + 1) % len(out)]
            n = cross(sub(p, a), sub(c, p))
            if dot(n, n) < 1e-6:
                del out[i]
                changed = True
                break
    if len(out) < 3 or winding_area2(out) < 0.01:
        return None
    return out


def split_winding(points, normal, dist):
    """(front, back) parts of a convex winding; a winding lying on the plane counts as back,
    so a face against a brush's side is inside that brush."""
    dists = [dot(p, normal) - dist for p in points]
    sides = [1 if d > EPSILON else (-1 if d < -EPSILON else 0) for d in dists]
    if all(sd <= 0 for sd in sides):
        return None, points
    if all(sd >= 0 for sd in sides) and any(sd > 0 for sd in sides):
        return points, None
    front, back = [], []
    for i, p in enumerate(points):
        j = (i + 1) % len(points)
        if sides[i] >= 0:
            front.append(p)
        if sides[i] <= 0:
            back.append(p)
        if sides[i] * sides[j] < 0:
            t = dists[i] / (dists[i] - dists[j])
            q = points[j]
            mid = tuple(p[k] + t * (q[k] - p[k]) for k in range(3))
            front.append(mid)
            back.append(mid)
    return clean_winding(front), clean_winding(back)


def plane_winding(normal, dist, size=8192.0):
    """A big square on the plane, wound to face along normal."""
    axis = max(range(3), key=lambda i: abs(normal[i]))
    up = (0.0, 0.0, 1.0) if axis != 2 else (1.0, 0.0, 0.0)
    d = dot(up, normal)
    up = tuple(up[i] - d * normal[i] for i in range(3))
    length = math.sqrt(dot(up, up))
    up = tuple(c / length * size for c in up)
    right = cross(up, normal)
    org = tuple(normal[i] * dist for i in range(3))
    corners = [tuple(org[i] + sx * right[i] + sy * up[i] for i in range(3))
               for sx, sy in ((-1, 1), (1, 1), (1, -1), (-1, -1))]
    return orient_winding(corners, normal)


def orient_winding(points, normal):
    n = cross(sub(points[0], points[1]), sub(points[2], points[1]))
    return points if dot(n, normal) > 0 else points[::-1]


def brush_face_winding(planes, index):
    normal, dist = planes[index]
    w = plane_winding(normal, dist)
    for k, (n, d) in enumerate(planes):
        if k != index and w:
            _, w = split_winding(w, n, d)
    return w


def brush_vertices(planes):
    verts = []
    for i in range(len(planes)):
        verts += brush_face_winding(planes, i) or []
    return verts


def carve_winding(points, planes):
    """The parts of a winding outside a convex brush (the part inside is hidden by it)."""
    for n, d in planes:
        dists = [dot(p, n) - d for p in points]
        if all(x > -EPSILON for x in dists) and any(x > EPSILON for x in dists):
            return [points]  # wholly on the outer side of one plane: untouched
    pieces = []
    rest = points
    for n, d in planes:
        front, rest = split_winding(rest, n, d)
        if front:
            pieces.append(front)
        if not rest:
            break
    return pieces


def expand_brush(planes, hull_mins, hull_maxs):
    """The brush grown by a hull box, as a compiler's clip hull has it: the positions of the
    box's origin at which the box overlaps the brush. Each plane moves out by the box's
    extent along its normal (the box corner that leads along -normal), then the box-aligned
    planes of the grown brush's bounds are added as bevels. For boxes and wedges extruded
    along an axis these give the exact grown shape; without the bevels a box sliding past a
    sloped brush would reach further into its corners than the brush itself."""
    out = []
    for n, d in planes:
        out.append((n, d - sum(n[i] * (hull_mins[i] if n[i] > 0 else hull_maxs[i]) for i in range(3))))
    verts = brush_vertices(planes)
    for axis in range(3):
        unit = tuple(1.0 if i == axis else 0.0 for i in range(3))
        neg = tuple(-c for c in unit)
        high = max(v[axis] for v in verts) - hull_mins[axis]
        low = min(v[axis] for v in verts) - hull_maxs[axis]
        for normal, dist in ((unit, high), (neg, -low)):
            if not any(all(abs(normal[i] - n[i]) < 1e-6 for i in range(3)) and abs(dist - d) < EPSILON for n, d in out):
                out.append((normal, dist))
    return out


def clip_union(b, brushes):
    """Clipnodes that are solid inside any of the brushes and empty elsewhere; returns the
    first clipnode (or CONTENTS_EMPTY for none). Each brush is a chain of its planes: the
    inner side leads to its next plane and finally to solid, the outer side of every one of
    them goes on to the next brush. Those chains share the next brush's nodes, which is
    fine for clipnodes, as nothing walks them upwards."""
    ref = CONTENTS_EMPTY
    for planes in reversed(brushes):
        first = len(b.clipnodes)
        for k, (n, d) in enumerate(planes):
            index, flipped = b.plane_from(n, d)
            inside = first + k + 1 if k + 1 < len(planes) else CONTENTS_SOLID
            b.clipnodes.append((index, (inside, ref) if flipped else (ref, inside)))
        ref = first
    return ref


def course_faces(b, slab_x):
    """Adds the visible faces of the course to the world: each brush side minus the parts
    hidden inside other brushes or against the room's walls, cut at the slab boundaries so
    every face lies in one leaf. Returns the new face indices."""
    brushes = [course_brush_planes(kind, mins, maxs) for _, kind, mins, maxs in COURSE]
    faces = []
    for bi, planes in enumerate(brushes):
        for i, (normal, dist) in enumerate(planes):
            w = brush_face_winding(planes, i)
            if not w:
                continue
            if any(all(abs(v[a] - bound[a]) < EPSILON for v in w) for a in range(3) for bound in (ROOM_MIN, ROOM_MAX)):
                continue  # against the floor, a wall or the ceiling
            pieces = [w]
            for bj, other in enumerate(brushes):
                if bj != bi:
                    pieces = [q for piece in pieces for q in carve_winding(piece, other)]
            for piece in pieces:
                parts = [piece]
                for x in slab_x[1:-1]:
                    cut = []
                    for part in parts:
                        front, back = split_winding(part, (1, 0, 0), x)
                        cut += [p for p in (front, back) if p]
                    parts = cut
                for part in parts:
                    tex = "-0tile" if normal[2] > 0.7 else "brick"
                    faces.append(b.polygon_face(orient_winding(part, normal), normal, dist, tex, [0]))
    return faces


def compress_vis(row):
    out = bytearray()
    i = 0
    while i < len(row):
        if row[i]:
            out.append(row[i])
            i += 1
            continue
        run = 0
        while i < len(row) and row[i] == 0 and run < 255:
            run += 1
            i += 1
        out += bytes((0, run))
    return bytes(out)


def mip_pixels(texture_index, w, h, level):
    """Deterministic pattern so the test can checksum every level."""
    return bytes(((x * 7 + y * 13 + texture_index * 31 + level * 5) & 0xFF)
                 for y in range(h >> level) for x in range(w >> level))


def palette_bytes(texture_index):
    return bytes(((i * 3 + c * 85 + texture_index * 17) & 0xFF) for i in range(256) for c in range(3))


# 5x7 glyphs for the frame numbers on the lava textures and the side names on the sky.
GLYPHS = {
    "0": ["01110", "10001", "10011", "10101", "11001", "10001", "01110"],
    "1": ["00100", "01100", "00100", "00100", "00100", "00100", "01110"],
    "2": ["01110", "10001", "00001", "00010", "00100", "01000", "11111"],
    "A": ["01110", "10001", "10001", "11111", "10001", "10001", "10001"],
    "B": ["11110", "10001", "10001", "11110", "10001", "10001", "11110"],
    "D": ["11110", "10001", "10001", "10001", "10001", "10001", "11110"],
    "F": ["11111", "10000", "10000", "11110", "10000", "10000", "10000"],
    "K": ["10001", "10010", "10100", "11000", "10100", "10010", "10001"],
    "L": ["10000", "10000", "10000", "10000", "10000", "10000", "11111"],
    "N": ["10001", "11001", "10101", "10011", "10001", "10001", "10001"],
    "P": ["11110", "10001", "10001", "11110", "10000", "10000", "10000"],
    "R": ["11110", "10001", "10001", "11110", "10100", "10010", "10001"],
    "T": ["11111", "00100", "00100", "00100", "00100", "00100", "00100"],
    "U": ["10001", "10001", "10001", "10001", "10001", "10001", "01110"],
}


def text_mask(text, scale):
    """Set of (x, y) pixels covered by text drawn with GLYPHS at scale, and its size."""
    pixels = set()
    for i, ch in enumerate(text):
        for gy, row in enumerate(GLYPHS[ch]):
            for gx, bit in enumerate(row):
                if bit == "1":
                    for dy in range(scale):
                        for dx in range(scale):
                            pixels.add(((i * 6 + gx) * scale + dx, gy * scale + dy))
    return pixels, ((len(text) * 6 - 1) * scale, 7 * scale)


def lava_texture(name, w, h):
    """Wavy lava in the frame's own colour with the frame character (0, 1, 2, A) drawn in white,
    so a screenshot shows which frame is up. Index 255 is white."""
    color = LAVA_COLORS[name]
    palette = bytearray(256 * 3)
    for i in range(255):
        k = 0.35 + 0.65 * i / 254
        palette[i * 3:i * 3 + 3] = bytes(int(c * k) for c in color)
    palette[255 * 3:255 * 3 + 3] = b"\xff\xff\xff"
    glyph, (gw, gh) = text_mask(name[1].upper(), 3)
    ox, oy = (w - gw) // 2, (h - gh) // 2
    mip0 = bytearray(w * h)
    for y in range(h):
        for x in range(w):
            wave = 0.5 + 0.5 * math.sin((x + 4 * math.sin(y * 0.4)) * 0.45)
            mip0[y * w + x] = 255 if (x - ox, y - oy) in glyph else int(60 + 150 * wave)
    mips = [bytes(mip0)]
    for level in range(1, 4):
        step = 1 << level
        mips.append(bytes(mip0[(y * step) * w + x * step] for y in range(h >> level) for x in range(w >> level)))
    return mips, bytes(palette)


def textures_lump():
    count = len(TEXTURES)
    header = bytearray(struct.pack("<i", count))
    body = bytearray()
    offsets = []
    checksums = {}
    base = 4 + 4 * count
    for i, tex in enumerate(TEXTURES):
        if tex is None:
            offsets.append(-1)
            continue
        name, w, h, embedded = tex
        offsets.append(base + len(body))
        name_bytes = name.encode("ascii").ljust(16, b"\0")
        if not embedded:
            body += name_bytes + struct.pack("<II4I", w, h, 0, 0, 0, 0)
            continue
        if name in LAVA_COLORS:
            mips, palette = lava_texture(name, w, h)
        else:
            mips, palette = [mip_pixels(i, w, h, level) for level in range(4)], palette_bytes(i)
        mip_offsets = []
        cursor = 40
        for m in mips:
            mip_offsets.append(cursor)
            cursor += len(m)
        body += name_bytes + struct.pack("<II4I", w, h, *mip_offsets)
        for m in mips:
            body += m
        body += struct.pack("<H", 256) + palette + b"\0\0"
        checksums[i] = [sum(m) for m in mips] + [sum(palette)]
        # Keep each miptex 4-byte aligned like the compilers do.
        while len(body) % 4:
            body += b"\0"
    for off in offsets:
        header += struct.pack("<i", off)
    return bytes(header + body), offsets, checksums


def tile_texture(base, grout):
    """64x64 floor tiles: 16-texel squares with a one-texel grout line and a light bevel, so
    texture alignment and scale are easy to check in screenshots."""
    size = 64
    palette = bytearray(256 * 3)
    for i in range(256):
        for c in range(3):
            palette[i * 3 + c] = min(255, base[c] * i // 128)
    palette[0:3] = bytes(grout)
    indices = bytearray(size * size)
    for y in range(size):
        for x in range(size):
            u, v = x % 16, y % 16
            if u == 0 or v == 0:
                index = 0
            elif u == 1 or v == 1:
                index = 150  # bevel catching the light
            else:
                index = 110 + ((x // 16 + y // 16) % 2) * 8
            indices[y * size + x] = index
    return bytes(indices), bytes(palette)


def grate_texture():
    """64x64 '{' texture: metal bars every 16 texels, index 255 (blue) in the holes."""
    size = 64
    palette = bytearray(256 * 3)
    for i in range(255):
        palette[i * 3:i * 3 + 3] = bytes((60 + i // 3, 60 + i // 3, 70 + i // 3))
    palette[255 * 3:255 * 3 + 3] = bytes((0, 0, 255))
    indices = bytearray(size * size)
    for y in range(size):
        for x in range(size):
            u, v = x % 16, y % 16
            bar = u < 4 or v < 4
            indices[y * size + x] = (100 + 20 * ((u + v) % 3)) if bar else 255
    return bytes(indices), bytes(palette)


def write_test_wad(out_dir):
    # The WAD writer is shared with make_test_assets.py, next to this file
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    from make_test_assets import write_wad3, fence_texture
    light, light_pal = tile_texture((200, 196, 180), (40, 38, 34))
    dark, dark_pal = tile_texture((120, 140, 170), (30, 34, 44))
    path = os.path.join(out_dir, "oldsrc_test.wad")
    grate, grate_pal = grate_texture()
    fence, fence_pal = fence_texture()
    write_wad3(path, [("-0tile", 64, 64, light, light_pal), ("-1tile", 64, 64, dark, dark_pal),
                      ("{grate", 64, 64, grate, grate_pal), ("{fence", 64, 64, bytes(fence), bytes(fence_pal))])
    return path


# Sky sides in GoldSrc's file order, each with its own colour
SKY_SIDES = [("rt", (200, 60, 60)), ("bk", (60, 170, 60)), ("lf", (60, 90, 220)),
             ("ft", (220, 200, 50)), ("up", (60, 200, 210)), ("dn", (200, 70, 200))]


def write_sky(out_dir):
    """The six sides of the test sky as gfx/env/<SKY_NAME><side>.tga: 128x128, the side's colour
    with a checker so motion shows, its name in black in the middle and a white bar along the
    top edge of the image. The first three are 24-bit uncompressed bottom-up, the others
    32-bit run-length encoded top-down, so both TGA layouts the loader reads are used."""
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    from make_test_assets import write_tga
    size = 128
    env = os.path.join(out_dir, "gfx", "env")
    os.makedirs(env, exist_ok=True)
    paths = []
    for index, (side, color) in enumerate(SKY_SIDES):
        label, (lw, lh) = text_mask(side.upper(), 6)
        ox, oy = (size - lw) // 2, (size - lh) // 2
        rgba = bytearray()
        for y in range(size):
            for x in range(size):
                if y < 10:
                    pixel = (255, 255, 255)
                elif (x - ox, y - oy) in label:
                    pixel = (0, 0, 0)
                else:
                    k = 1.0 if ((x // 16) + (y // 16)) % 2 else 0.8
                    pixel = tuple(int(c * k) for c in color)
                rgba += bytes(pixel) + b"\xff"
        path = os.path.join(env, SKY_NAME + side + ".tga")
        write_tga(path, size, size, bytes(rgba), bits=24 if index < 3 else 32, rle=index >= 3, top_down=index >= 3)
        paths.append(path)
    return paths


def write(out_dir, map_name="test_box", wall_keys="", wall_texture="brick", wall_class="func_door",
          second_map=None, first_map=None, ai_map=False):
    """first_map: this is the second map of a level change pair, leading back to first_map."""
    if wall_texture not in TEX_INDEX:
        # An extra texture slot that only stores the name: the pixels come from the WAD
        TEXTURES.append((wall_texture, 64, 64, False))
        TEX_INDEX[wall_texture] = len(TEXTURES) - 1
    b, extra = build(wall_keys, wall_texture, wall_class, second_map, first_map, ai_map)
    tex_lump, tex_offsets, tex_checksums = textures_lump()

    lumps = [b""] * 15
    lumps[LUMP_ENTITIES] = extra["entities"].encode("ascii") + b"\0"
    lumps[LUMP_PLANES] = b"".join(struct.pack("<4fi", *n, d, t) for n, d, t in b.planes)
    lumps[LUMP_TEXTURES] = tex_lump
    lumps[LUMP_VERTICES] = b"".join(struct.pack("<3f", *v) for v in b.vertices)
    lumps[LUMP_VISIBILITY] = extra["visibility"]
    lumps[LUMP_NODES] = b"".join(
        struct.pack("<i2h3h3hHH", n["plane"], *n["children"], *n["mins"], *n["maxs"], *n["faces"]) for n in b.nodes)
    lumps[LUMP_TEXINFO] = b"".join(struct.pack("<8f2i", *s, *t, m, f) for s, t, m, f in b.texinfos)
    lumps[LUMP_FACES] = b"".join(
        struct.pack("<Hhihh4Bi", p, side, fe, ne, ti, *styles, lo) for p, side, fe, ne, ti, styles, lo in b.faces)
    lumps[LUMP_LIGHTING] = bytes(b.lighting)
    lumps[LUMP_CLIPNODES] = b"".join(struct.pack("<i2h", p, *c) for p, c in b.clipnodes)
    lumps[LUMP_LEAFS] = b"".join(
        struct.pack("<ii3h3hHH4B", l["contents"], l["visofs"], *l["mins"], *l["maxs"], l["firstmark"], len(l["marks"]), 0, 0, 0, 0)
        for l in b.leafs)
    lumps[LUMP_MARKSURFACES] = b"".join(struct.pack("<H", m) for m in b.marksurfaces)
    lumps[LUMP_EDGES] = b"".join(struct.pack("<2H", *e) for e in b.edges)
    lumps[LUMP_SURFEDGES] = b"".join(struct.pack("<i", s) for s in b.surfedges)
    lumps[LUMP_MODELS] = b"".join(
        struct.pack("<9f4i3i", *m["mins"], *m["maxs"], *m["origin"], *m["heads"], m["visleafs"], m["firstface"], m["numfaces"])
        for m in extra["models"])

    data = bytearray(4 + 15 * 8)
    struct.pack_into("<i", data, 0, 30)
    for i, lump in enumerate(lumps):
        while len(data) % 4:
            data += b"\0"
        struct.pack_into("<ii", data, 4 + i * 8, len(data), len(lump))
        data += lump

    os.makedirs(out_dir, exist_ok=True)
    bsp_path = os.path.join(out_dir, map_name + ".bsp")
    with open(bsp_path, "wb") as f:
        f.write(data)

    # Manifest: one fact per line, "key values...", read by Tests/BspParseTest.
    lines = []
    counts = dict(planes=len(b.planes), textures=len(TEXTURES), vertices=len(b.vertices),
                  visibility=len(extra["visibility"]), nodes=len(b.nodes), texinfo=len(b.texinfos),
                  faces=len(b.faces), lighting=len(b.lighting), clipnodes=len(b.clipnodes), leafs=len(b.leafs),
                  marksurfaces=len(b.marksurfaces), edges=len(b.edges), surfedges=len(b.surfedges),
                  models=len(extra["models"]), entities=extra["entities"].count('"classname"'))
    for k, v in counts.items():
        lines.append(f"count {k} {v}")
    for i, tex in enumerate(TEXTURES):
        if tex is None:
            lines.append(f"texture {i} - 0 0 missing")
            continue
        name, w, h, embedded = tex
        if embedded:
            lines.append(f"texture {i} {name} {w} {h} embedded " + " ".join(str(c) for c in tex_checksums[i]))
        else:
            lines.append(f"texture {i} {name} {w} {h} external")
    for i, info in enumerate(b.face_info):
        p, side, fe, ne, ti, styles, lo = b.faces[i]
        verts = face_vertex_indices(b, i)
        lines.append("face {} {} {} {} {} {} {} {} {} {}".format(
            i, ne, *info["texmins"], *info["extents"], *info["size"], len(info["offsets"]),
            " ".join(str(o) for o in info["offsets"]) or "-"))
        lines.append("facevertices {} ".format(i) + " ".join("{} {} {}".format(*b.vertices[v]) for v in verts))
    for leaf, row in extra["pvs_rows"].items():
        lines.append(f"pvs {leaf} " + row.hex())

    solid_leaf, empty_leaf = extra["wall_leaves"]
    # Point queries: (model, point) -> leaf, and (hull, model, point) -> contents.
    for model, point, leaf in (
        (0, (0, 0, 64), NUM_SLABS // 2 + 1),
        (0, (-639, 0, 64), 1),
        (0, (639, 127, 1), NUM_SLABS),
        (0, (-1000, 0, 64), 0),
        (0, (0, 0, 200), 0),
        (0, (0, 0, -1), 0),
        (1, (130, 0, 50), solid_leaf),
        (1, (300, 0, 50), empty_leaf),
        # The course: inside a step is solid, above it the slab's own leaf
        (0, (-400, 96, 8), 0),
        (0, (-400, 96, 24), 8),
        (0, (-416, -96, 8), 0),
        (0, (-416, -96, 20), 8),
    ):
        lines.append("leafat {} {} {} {} {}".format(model, *point, leaf))
    for hull, model, point, contents in (
        (0, 0, (0, 0, 64), CONTENTS_EMPTY),
        (0, 0, (0, 0, 129), CONTENTS_SOLID),
        (1, 0, (0, 0, 64), CONTENTS_EMPTY),
        (1, 0, (0, 0, 20), CONTENTS_SOLID),
        (1, 0, (630, 0, 64), CONTENTS_SOLID),
        (0, 0, (630, 0, 64), CONTENTS_EMPTY),
        (2, 0, (0, 0, 64), CONTENTS_EMPTY),
        (2, 0, (0, 100, 64), CONTENTS_SOLID),
        (3, 0, (0, 0, 20), CONTENTS_EMPTY),
        (3, 0, (0, 0, 10), CONTENTS_SOLID),
        (0, 1, (130, 0, 50), CONTENTS_SOLID),
        (0, 1, (90, 0, 50), CONTENTS_EMPTY),
        (1, 1, (90, 0, 50), CONTENTS_SOLID),
        (1, 1, (60, 0, 50), CONTENTS_EMPTY),
        (2, 1, (70, 0, 50), CONTENTS_SOLID),
        (3, 1, (130, 0, 110), CONTENTS_SOLID),
        (3, 1, (130, 0, 120), CONTENTS_EMPTY),
        # Course, hull 0: the step and the ramp (16 high at x -416)
        (0, 0, (-400, 96, 8), CONTENTS_SOLID),
        (0, 0, (-400, 96, 24), CONTENTS_EMPTY),
        (0, 0, (-416, -96, 15), CONTENTS_SOLID),
        (0, 0, (-416, -96, 17), CONTENTS_EMPTY),
        # Standing on the first step puts the origin at 16 + 36; on the ledge at 40 + 36
        (1, 0, (-400, 96, 51), CONTENTS_SOLID),
        (1, 0, (-400, 96, 53), CONTENTS_EMPTY),
        (1, 0, (-512, 32, 75), CONTENTS_SOLID),
        (1, 0, (-512, 32, 77), CONTENTS_EMPTY),
        # The beam: no room for a standing player under it, room for a crouching one
        (1, 0, (-464, -32, 37), CONTENTS_SOLID),
        (3, 0, (-464, -32, 19), CONTENTS_EMPTY),
        (3, 0, (-464, -32, 23), CONTENTS_SOLID),
        # On the ramp at x -416 the box's -X bottom edge rests on the slope at z 24
        (1, 0, (-416, -96, 59), CONTENTS_SOLID),
        (1, 0, (-416, -96, 61), CONTENTS_EMPTY),
        # Large hull: the course grows by 32 on each side
        (2, 0, (-360, 90, 40), CONTENTS_SOLID),
        (2, 0, (-340, 90, 40), CONTENTS_EMPTY),
    ):
        lines.append("contents {} {} {} {} {} {}".format(hull, model, *point, contents))

    manifest_path = os.path.join(out_dir, map_name + ".manifest.txt")
    with open(manifest_path, "w", newline="\n") as f:
        f.write("\n".join(lines) + "\n")
    wad_path = write_test_wad(out_dir)
    sky_paths = write_sky(out_dir)
    make_test_mdl.write_show_model(out_dir)
    make_test_mdl.write_class_default_models(out_dir)
    make_test_mdl.write_combat_models(out_dir)
    # The entity definitions the map was made with: the engine loads every .fgd in the game folder
    shutil.copyfile(os.path.join(os.path.dirname(os.path.abspath(__file__)), "oldsrc_test.fgd"),
                    os.path.join(out_dir, "oldsrc_test.fgd"))
    print(f"wrote {bsp_path} ({len(data)} bytes), {manifest_path}, {wad_path} and {len(sky_paths)} sky sides in "
          f"{os.path.dirname(sky_paths[0])}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description="Write the synthetic test map, its manifest and its WAD.")
    parser.add_argument("output_dir", nargs="?", default=os.path.join(os.path.dirname(os.path.abspath(__file__)), "out"))
    parser.add_argument("--wall-rendermode", type=int, default=None)
    parser.add_argument("--wall-renderamt", type=int, default=255)
    parser.add_argument("--wall-texture", default="brick")
    parser.add_argument("--wall-frame", type=int, default=0)
    parser.add_argument("--wall-class", default="func_door")
    parser.add_argument("--wall-angles", default=None)
    parser.add_argument("--name", default="test_box")
    parser.add_argument("--second-map", default=None)
    parser.add_argument("--people-map", default=None, help="also write the monster play test room under this name (test_people)")
    parser.add_argument("--ai-map", default=None, help="also write the AI test room under this name (test_ai)")
    args = parser.parse_args()
    keys = ""
    if args.wall_rendermode is not None:
        keys = f'"rendermode" "{args.wall_rendermode}"\n"renderamt" "{args.wall_renderamt}"\n'
    if args.wall_frame:
        keys = (keys or '"rendermode" "0"\n') + f'"frame" "{args.wall_frame}"\n'
    if args.wall_angles is not None:
        keys = (keys or '"rendermode" "0"\n') + f'"angles" "{args.wall_angles}"\n'
    write(args.output_dir, args.name, keys, args.wall_texture, args.wall_class, args.second_map)
    if args.second_map:
        write(args.output_dir, args.second_map, wall_texture="+0lava", wall_class="func_wall", first_map=args.name)
    if args.people_map:
        write(args.output_dir, args.people_map, ai_map=PEOPLE_MAP_ENTITIES)
    if args.ai_map:
        # The wall joins the course for this map only; the manifest of the other maps stays as it was
        COURSE.append(AI_WALL)
        write(args.output_dir, args.ai_map, ai_map=True)
