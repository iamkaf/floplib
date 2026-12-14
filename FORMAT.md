# floplib's model format

A model (`.flm`) is what `tools/glb` makes of a glTF 2.0 binary, and what a game's core reads with `model/flm.c`. It is made to be packed: under the LZMA that packs a game's data, like numbers sit together, in planes of bytes, and the same `.glb` always gives the same bytes.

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
| 4 | u16 version: 2 (1 had no animation's loop) |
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

A face's colour is the base colour times its texture's texel times its vertices' colour.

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

## What it leaves out

The importer names what it drops as it drops it: lines and points, morph targets, tangents, a second set of texture coordinates or colours, the metallic-roughness, normal, occlusion and emission maps (their factors are kept), texture transforms, cameras and lights (their nodes are kept), a sphere, capsule or cylinder collider, and any extension but KHR_materials_unlit, KHR_materials_emissive_strength, OMI_physics_shape and OMI_physics_body. A triangle whose corners are not three once quantized is left out and counted.

## Beside the models

A model is one kind of what a game's data file holds. Three more are floplib's own, each made by a maker in C held to its Python byte for byte (`tests/makers.py`): TUNE, a game's music, made by `pack/tunes.c` and laid out in `sound/synth.c`'s header comment; WORD, its cast and lines, made by `pack/words.c` and laid out in `pack/words.py`'s docstring; and ICON, its icon at 64 and 32 pixels, made by `pack/icon.c`, laid out in `pack/icon.py`'s docstring and read by `base/icon.h`. The data file around them is `pack/datafile.py`'s.
