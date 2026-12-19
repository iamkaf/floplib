# floplib's model format

A model (`.flm`) is what `tools/glb` makes of a glTF 2.0 binary, and what a game's core reads with `model/flm.c`. This is version 2, which the reader reads; the importer writes [version 4](#version-4), and can write [version 3](#version-3), each version 2 made smaller, which the reader unpacks into version 2 first. It is made to be packed: under the LZMA that packs a game's data, like numbers sit together, in planes of bytes, and the same `.glb` always gives the same bytes.

Everything is little-endian, with no alignment: a reader takes it byte by byte, in place.

## The numbers

glTF's frame: +y up, a model faces +z, metres.

| what | as |
|---|---|
| a position, a translation | Q16 metres: 65536 a metre |
| a rotation | a unit quaternion (x, y, z, w), Q14: 16384 is 1 |
| a scale, a matrix entry | Q16: 65536 is 1 |
| a normal | Q7, three signed bytes: 127 is 1 |
| a texture coordinate | Q16: 65536 across the texture, (0, 0) its top left |
| a colour | sRGB bytes, alpha linear 0 .. 255 |
| a time | Q16 seconds |
| a name | a byte offset into the strings; 0 is the empty name |
| none | 0xffff in a u16, 0xffffffff in a u32 |

Every float the `.glb` holds becomes an integer by `floor(x * scale + 0.5)` in IEEE doubles; a linear colour becomes an sRGB byte by the nearest of the 256 levels. `tests/reference.py` does the same sums.

## The file

A header of 84 bytes, then 19 sections, one after another in this order, each as long as the header says (any may be empty). A section's records' count is its length over its record's size.

| bytes | |
|---|---|
| 0 | `FLMD` |
| 4 | u16 version: 2 (1 had no animation's loop; 3 and 4, below, unpack to 2) |
| 6 | u16 flags: bit 0, indices in three planes, not two (a mesh has more than 65536 vertices) |
| 8 | u32 × 19: each section's length in bytes |

| # | section | record | |
|---|---|---|---|
| 0 | strings | | every name, each ending in a NUL; it starts with one, the empty name |
| 1 | nodes | 44 | |
| 2 | meshes | 56 | |
| 3 | parts | 16 | |
| 4 | materials | 20 | |
| 5 | textures | 24 | |
| 6 | animations | 16 | |
| 7 | channels | 16 | |
| 8 | skins | 12 | |
| 9 | joints | 50 | |
| 10 | positions | | the vertex streams, below |
| 11 | normals | | |
| 12 | texcoords | | |
| 13 | colours | | |
| 14 | skinning | | |
| 15 | indices | | |
| 16 | key times | 4 | u32 each |
| 17 | key values | 4 | i32 each |
| 18 | pixels | | each texture's, below |

### Records

**Node** (44). Parents come first: a node's parent has a smaller number (the tree depth first, the default scene's roots first, then any other node with no parent).

| | |
|---|---|
| 0 u32 | name |
| 4 u16 | parent, or none |
| 6 u16 | mesh, or none |
| 8 u16 | skin, or none |
| 10 u8 | collider: 0 none, 1 convex hull, 2 triangle mesh, 3 box |
| 11 u8 | a collider's motion: 0 not said, 1 static, 2 kinematic, 3 dynamic; plus 4 for a trigger (an area, not solid) |
| 12 i32 × 3 | translation |
| 24 i16 × 4 | rotation |
| 32 i32 × 3 | scale |

A glTF node given as a matrix is taken apart into these three. Empties come through as nodes with their names, so a part goes where a `socket_*` node is, at its matrix; a part's own origin is its mount point.

A node with a collider (`OMI_physics_body`) names its shape's mesh (`OMI_physics_shape`), which is not drawn: a convex hull's or a triangle mesh's is the glTF's mesh; a box's is a mesh of its own after the glTF's, named `box`: its 8 corners about the node's origin and 12 triangles facing out, no material.

**Mesh** (56). Its vertices are its own: a part's indices number them from 0.

| | |
|---|---|
| 0 u32 | name |
| 4 u16, 6 u16 | its first part, and how many |
| 8 u32, 12 u32 | its first vertex in the positions, and how many |
| 16 u32 | its first vertex in the normals, or none if it has none |
| 20 u32 | the same in the texcoords |
| 24 u32 | the same in the colours |
| 28 u32 | the same in the skinning |
| 32 i32 × 3 | the positions' origin |
| 44 i32 × 2 | the texcoords' origin |
| 52 u8, 53 u8 | the positions' and the texcoords' shift |
| 54 u8 | what it has: 1 normals, 2 texcoords, 4 colours, 8 skinning |
| 55 u8 | 0 |

A position is `origin + (q << shift)` for each axis, q a u16 from the stream; a texcoord the same. The shift is the least that holds the mesh's extent in 16 bits, and no finer than 1/1024 m for positions or 1/4096 for texcoords (`glb -p`, `-u`).

**Part** (16): one material's triangles.

| | |
|---|---|
| 0 u16 | material, or none |
| 2 u16 | 0 |
| 4 u32, 8 u32 | its first index, and how many (three a triangle) |
| 12 u32 | its mesh's vertices seen before it |

**Material** (20).

| | |
|---|---|
| 0 u32 | name |
| 4 u8 × 4 | base colour and alpha |
| 8 u8 × 3 | emissive colour (times KHR_materials_emissive_strength, to at most 1) |
| 11 u8 | alpha: 0 opaque, 1 mask, 2 blend |
| 12 u8 | alpha cutoff |
| 13 u8, 14 u8 | metallic and roughness factors |
| 15 u8 | 1 double sided, 2 unlit (KHR_materials_unlit) |
| 16 u16 | its base colour's texture, or none |
| 18 u16 | 0 |

A face's colour is the base colour times its texture's texel times its vertices' colour. A game finds a material by its name (render/model.h's `md_paint_name`, `md_recolour`), so materials that play one part across a kit share one name (`Seat A`, `kit_shirt`).

**Texture** (24): a base colour texture, decoded.

| | |
|---|---|
| 0 u32 | name (its image's) |
| 4 u16, 6 u16 | width and height |
| 8 u8 | 1 a palette, 0 planes |
| 9 u8 | 1 if a texel is not opaque |
| 10 u16 | the palette's colours, 1 .. 256 |
| 12 u32, 16 u32 | its bytes in the pixels: where, and how many |
| 20 u8, 21 u8 | wrap across and down: 0 repeat, 1 clamp, 2 mirror |
| 22 u8 | magnification: 0 not said, 1 nearest, 2 linear |
| 23 u8 | 1 if its pixels are in the shared file: then 12 is that file's texture number, 16 its bytes' count |

Each image's pixels are in a file once, however many textures use them, and two textures alike in every byte of their record are one. With 256 colours or fewer it is a palette, exact: the colours, 4 bytes each (R, G, B, A), in the order they first appear, then a byte a texel. With more, planes: red, green, blue and, if any texel is not opaque, alpha, each width × height bytes, rows from the top, each byte the texel less the one left of it (mod 256), the row's first as it is.

**The shared file.** `glb -t FILE` puts every texture's pixels in FILE instead, a model of its own with nothing but strings, textures and pixels, each texture once however many models use it (alike in size, kind and pixels), and adds to it on each run. Each model's records keep their own name, wrap and magnification; a reader is given the file (`flm_share`) and checks that each texture it names is there alike in size, kind and colours.

**Animation** (16): u32 name; u16 its first channel and u16 how many; u32 its length, its last key's time; u32 1 if it loops (the glTF animation's `extras.loop` is true), else 0.

**Channel** (16): u16 node; u8 what it moves: 0 translation, 1 rotation, 2 scale; u8 how between keys: 0 step, 1 linear, 2 cubic spline; u32 its first key time and u32 how many; u32 the byte where its values start in the key values.

A key's value is 3 numbers (translation, scale: Q16) or 4 (rotation: Q14), each an i32; a cubic key is three of them, glTF's in-tangent, value and out-tangent, the tangents per second. The reader turns between linear rotations by normalized linear interpolation.

A channel that holds its node's rest value at every key (as the node's record has it, once quantized; a cubic key's tangents 0) moves nothing, and is left out: an exporter that samples every node of a rig writes many, and a pose starts from the rest. The animation's length still counts its keys.

**Skin** (12): u32 name; u16 its skeleton's root node, or none; u16 its joints; u32 its first joint.

**Joint** (50): u16 node; i32 × 12 the inverse bind matrix, three rows of four, Q16, the translation in the fourth column.

### The vertex streams

Each stream holds every mesh's vertices that have it, in mesh order, and is split into planes: all of one byte of one number, then the next.

| stream | planes, each as many bytes as the stream has vertices |
|---|---|
| positions | x low, x high, y low, y high, z low, z high |
| normals | x, y, z |
| texcoords | u low, u high, v low, v high |
| colours | r, g, b, a |
| skinning | joints 0 .. 3, then weights 0 .. 3 (summing to 255); a joint numbers its skin's list |

A mesh's vertices are numbered in the order its triangles first use them, each once (two corners alike in every number once quantized are one vertex).

**Indices.** Two planes (low byte, high byte), or three with the header's flag, each as many bytes as there are indices. Each index is coded against hw, the vertices its mesh has used so far, which starts at the part's record: the code is hw − index, so a vertex used for the first time is 0, and then hw grows by one.

## Version 3

What `glb -3` writes: version 2 made smaller, which a reader turns back into version 2 before it reads it (`model/flm.c`'s `flm_unpack`, `render/model.h`'s `md_load`). Lossless at first: it unpacks to the version 2 file `glb -2` writes, byte for byte, so a game's pictures are the same either way. `tests/reference.py`'s `pack3` and `unpack3` are the reference.

Everything not said here is version 2's.

**The header** is 88 bytes: `FLMD`, u16 version 3, u16 flags (bit 0: version 3's own indices are in three planes), then the lengths of 20 sections: version 2's 19, then the given normals (below).

**A flat mesh**: one whose every face's three corners have one normal, as an exporter of flat shading writes them. Its "what it has" byte holds 16 as well as 1. Its streams (positions, and texcoords, colours and skinning where it has them) hold each of its corners once, a corner being a vertex but its normal, in the order its faces first use them; the normals stream holds none of it. Its record's vertices are its corners, and its first vertex in the normals (16) is instead how many vertices it has in version 2. Its indices number its corners, coded as version 2's are, against the corners used so far; a part's record says the corners seen before it.

Each face's normal is worked out from its corners' positions, as u16s from the stream (the shift is the same on every axis): the cross product of the second less the first and the third less the first, each of its axes halved (rounding down) until all are under 2^30 across, then each axis to Q7 as floor((254 x + l) / 2l), l the integer square root of their squares' sum, held to ±127; 0s if l is 0. A face whose normal is not that is **given** its own: the faces of every flat mesh in the file, counted in order (mesh, part, face), are listed in the last section. It holds the gaps, u16 in two planes, each the faces worked out before the next given one; then that face's normal as its step from the one worked out, three planes of bytes (x, y, z), added mod 256. A gap is never more than 65535: a face past that is given, even if its normal is the one worked out.

The reader makes a vertex of each corner and normal the first time a face uses them, which is version 2's numbering, and codes the face's indices against them.

**Animations** (16): the last u32 holds the loop in bit 0 and, in bits 8 to 15, the frames a second its keys are on (0: none, their times as they are). The importer takes the fewest frames a second, 1 to 255, at which every key time is a whole frame f: floor((131072 f + fps) / 2 fps), Q16 seconds.

**Channel** (8): u16 node; u8 path; u8 interp; u24 its keys; u8 its shift. Its first key and value follow the channel before.

**Key times**: each channel's times as steps from the time before (the first from 0), in frames if its animation has them; u32 in four planes.

**Key values**: each number of each key as its step from the same number of the key before (the first from 0), mod 2^32, zigzagged (a step d is 2d, or −2d − 1 if d is negative); u32 in four planes. A value is its sum shifted left by the channel's shift.

**The roundings**, off unless asked: `glb -n DEG` gives a flat face its own normal only where the one worked out is more than DEG degrees from it, so a face's light may move by a level or two; `glb -k BITS` keeps translations to 1 / 2^BITS metres (the channel's shift: 16 − BITS), so a moving part may move by that much.

**Unpacking** needs the version 2 file's room and, beside it, a word for each corner and each version 2 vertex of the largest flat mesh; `flm_unpacked` says both.

## Version 4

What `tools/glb` writes: version 3 made smaller again, for what a world is built of. A world's corners sit on few values (a wall's share their x, a floor's their y), and a light baked into its colours takes few colours. Lossless: it unpacks to the version 2 file `glb -2` writes, byte for byte, as version 3 does. `tests/reference.py`'s `pack4` and `unpack4` (version 4 to version 3) are the reference; the reader unpacks it into version 2 at once.

Everything not said here is version 3's.

**The header** is 92 bytes: `FLMD`, u16 version 4, u16 flags as version 3's, then the lengths of 21 sections: version 3's 20, then the tables (below).

**Mesh** (56): bytes 4 to 5, 8 to 11 and 20 to 31 are 0, and 16 to 19 too but in a flat mesh: the reader works them out, each a running count, as version 3 has them (the first part, the first vertex in each stream, or none where the mesh has none). Byte 55 says how its streams are kept: bits 0, 1 and 2, its positions' x, y and z each by a table; bit 3, its colours by a palette.

**Part** (16): bytes 4 to 7 and 12 to 15 are 0: its first index is the count of the parts' indices before it, and the corners (or vertices) seen before it the count of codes of 0 in its mesh's parts before it.

**Positions**: for x, then y, then z, a plane over every vertex in the stream, each a byte: the step in its mesh's table for that axis, or the low byte where the mesh keeps that axis as it is; then a plane of the high bytes of the vertices whose mesh keeps that axis as it is. A table holds its mesh's values on that axis, each once, in ascending order; a vertex's step is its value's place in the table less the place of the vertex before (the first from 0), mod 256 as a signed byte, zigzagged (a step d is 2d, or −2d − 1 if d is negative). The importer keeps an axis by a table when its mesh has at most 256 values on it.

**Colours**: a plane over every vertex with colours: its palette's place's low byte, or its red where its mesh keeps its colours as they are; then those vertices' green and their blue, each a plane; then a plane of the place's high byte for the vertices whose palette holds more than 256 colours; then alpha over every vertex. A palette holds its mesh's colours' red, green and blue, each once, in ascending order (by red, then green, then blue); alpha is kept as it is. The importer keeps a mesh's colours by a palette when it holds at most half as many colours as the mesh has vertices.

**The tables**, the last section: a byte for each table, its values less one, in mesh order and x, y, z within a mesh; then every table's values as steps from the one before (the first from 0), u16 in two planes; then each palette's colours less one, u16 in two planes; then every palette's colours as three planes of bytes: red, green, blue.

**Unpacking** needs what version 3's does, and for each flat mesh another 6 bytes a corner and, if it has colours, 4: its corners' positions and colours, made before its vertices are; `flm_unpacked` says it all.

## What it leaves out

The importer names what it drops as it drops it: lines and points, morph targets, tangents, a second set of colours, texture coordinates but the set each part's base-colour texture names (the first when it names none), the metallic-roughness, normal, occlusion and emission maps (their factors are kept), texture transforms, cameras and lights (their nodes are kept), a sphere, capsule or cylinder collider, and any extension but KHR_materials_unlit, KHR_materials_emissive_strength, OMI_physics_shape and OMI_physics_body. A triangle whose corners are not three once quantized is left out and counted.

## Beside the models

A model is one kind of what a game's data file holds. Three more are floplib's own, each made by a maker in C held to its Python byte for byte (`tests/makers.py`): TUNE, a game's music, made by `pack/tunes.c` and laid out in `sound/synth.c`'s header comment; WORD, its cast and lines, made by `pack/words.c` and laid out in `pack/words.py`'s docstring; and ICON, its icon at 64 and 32 pixels, made by `pack/icon.c`, laid out in `pack/icon.py`'s docstring and read by `base/icon.h`. The data file around them is `pack/datafile.py`'s.

# Effects

Fire, smoke, sparks and trails, as a table a game's core plays. `tools/fx` compiles effects files (`effects/SET.fx.json`: JSON, format `particle-effects`, version 1) into packed rows, and `fx -n NAMES.h` gives each effect its number by name. `tests/fx.py` is the reference, held byte for byte. `render/fx.h` plays them, and says how a tick goes, where the births of a moving emitter fall, and how wide a particle is drawn by the eye.

An effect is a few emitters, each giving birth to one kind of particle on a schedule. A kind says how its particles look, move and end. Every number in a file is whole: millimetres, mm/s, ticks of 1/60 s, degrees, and thousandths for a share. A name is a small letter, then up to 63 more, digits or `_`.

```json
{
  "format": "particle-effects",
  "version": 1,
  "kinds": {
    "spark": { "shape": "streak", "colors": ["FFF0C0", "FF8020"], "life": [12, 24], "radius": [20, 4], "rise": -9800 }
  },
  "effects": {
    "burst": { "emit": [{ "kind": "spark", "count": 20, "spread": 180, "speed": [2000, 5000] }] }
  }
}
```

**The rows**: u8, how many kinds; u8, how many effects; the kinds; the effects, each with its emitters. A number is seven bits a byte, the least first, each byte but the last with bit 7 set; a signed one is 0, -1, 1, -2 … as 0, 1, 2, 3 …; a kind's number is a byte. A field at its default is not written, and a mask says which are: kinds no effect reaches are not written either.

**A kind**: u8, its shape (bits 0 to 2, in the order below), its colours less one (bits 3, 4) and its growth (bits 5, 6); the mask, a number; its colours, three bytes each (0 for `tint`); its life, the least, then how much more the most is; its radius at birth and at its end; then, by the mask:

| bit | field | range, and its default | |
|---|---|---|---|
| | `shape` | | `ball`, `glow`, `streak`, `shard`, `ribbon` |
| | `colors` | 2 to 4 | six hexadecimal digits, or `tint`, the colour the game gives |
| | `life` | [1 to 3600, 1 to 3600] | ticks, the least and the most |
| | `radius` | [0 to 10000, 0 to 10000] | at birth and at its end; a streak's and a ribbon's half width |
| | `grow` | `linear` | how the radius goes from one to the other: `linear`, `early`, `late` |
| 0 | `vary` | 0 to 500: 0 | a particle's radius is up to this share more or less |
| 1 | `fade` | 0 to 1000: 0 | the last share of its life, in which it thins to nothing |
| 2 | `rise` | -30000 to 30000: 0 | signed; mm/s² along the world's up |
| 3 | `drag` | 0 to 1000: 0 | the share of its own velocity it loses a tick |
| 4 | `wind` | 0 to 1000: 0 | the share of the wind that carries it |
| 5 | `stretch` | 1 to 30: 3 | a streak's length, in ticks of its motion |
| 6 | `becomes` | none | a kind's number: what it turns into at its end, not a ribbon |
| 7 | `leaves` | none | a kind's number, then every how many ticks (1 to 600) it leaves one |
| 8 | | | u8, bit i set where colour i is `tint` |
| 9 | `motion` | `world` | nothing more is written: the bit is `own`, a streak drawn along its motion less what is left in it of its mount's |

**An effect**: its `loop` (0 to 3600 ticks; 0, the default, plays once); its `seed` (0 to 65535, 1 by default); u8, how many emitters; the emitters.

**An emitter**: its kind's number; the mask, a number; then, by the mask:

| bit | field | range, and its default | |
|---|---|---|---|
| 0 | `at` | 0 to 3600: 0 | the tick of its first births, before the loop's end |
| 1 | `for` | 0 to 3600: 0 | how long it gives them, within the loop; 0: once, at `at` |
| 2 | `every` | 1 to 600: 1 | ticks between births |
| 3 | `count` | 1 to 200: 1 | births each time; a ribbon's is 1 |
| 4 | `offset` | three of -10000 to 10000: 0 | signed; where from its mount |
| 5 | `area` | three of 0 to 10000: 0 | signed, as `offset`; half the sides of the box births fall in |
| 6 | `dir` | three of -1000 to 1000: 0, 1000, 0 | signed; the way they go, its length nothing, and not 0, 0, 0 |
| 7 | `spread` | 0 to 180: 0 | degrees from `dir` they may go |
| 8 | `speed` | [0 to 50000, 0 to 50000]: 0, 0 | the least and the most, both as they are |
| 9 | `inherit` | 0 to 1000: 0 | the share of the mount's velocity they take |
| 10 | `space` | `world` | nothing more is written: the bit is `local`, births that ride the mount |

No kind may give birth to itself, whether by `becomes`, `leaves` or the kinds between. Those numbers that are bytes hold a table to 255 kinds, 255 effects and 255 emitters in one.
