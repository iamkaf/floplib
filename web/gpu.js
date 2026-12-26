// web/gpu.js: a listed frame (render/list.h) drawn by WebGL2 as the core's
// own finish would show it, pixel for pixel but for rounding. web/build
// --gpu puts it in the page (shell.html), which lists its frames for it.
//
//   const gpu = flopGpu(X)     X: the module's exports (web/main.c); null without WebGL2, or with one
//                              the browser runs on the processor, slower than the core; flopGpu(X, true)
//                              takes that too (a check's)
//   gpu.ready                  false while the browser has taken the context
//   gpu.draw()                 the last listed frame, onto gpu.canvas: false if it could not; it throws
//                              what is wrong with a game's own GLSL (pass.h's fr_paint)
//   gpu.forget()               the picture drawn last was not the one before the next (a check's, which
//                              leaves pictures out): a fade from it takes the game's own copy, and
//                              none fr_hold kept is laid over another
//
// What the core kept it takes as it is: the corners, the triangles and the
// images are copied to the GPU out of the module's memory with no work per
// corner here. Then, as the software does (draw.c, frame.c):
//
// - The triangles are drawn in order, in one call, into buffers like the
//   core's: fr_g's word, the light's share of it, fr_ic's texel and fr_z. A corner lands on the
//   same 1/256 of a pixel, light and fog go straight across the picture,
//   an image's coordinates in perspective. A depth is FR_ZK / ahead, whole,
//   and only a nearer one draws over another, so the first of two faces in
//   one plane stays. Those that lie on what is drawn (draw.h's dr_lay) are
//   held to a copy of the depth taken before them, and change only the word.
// - A texel is read by its address from one store of every image's bytes,
//   through the image's own colours; far off, from the image's own smaller
//   copies, the level picked per pixel with draw.c's ordered pattern.
//   Nothing is filtered.
// - A material (tex.h) moves a pixel's level by its tile's bytes, its two
//   nearest smaller copies mixed by how far off the pixel is, as draw.c's
//   span does, but asked at each pixel where the span asks at every eighth.
// - The shadows of the light (shadow.h, cast.h) are asked of each pixel as
//   the core asks, of what was drawn before them, into a buffer of their
//   own: which are dark. What stands in place, by one pass over the
//   picture and the levels' grids; each body's, over the box on the
//   picture it can reach, by its mask; a part's own, as triangles.
// - The finish is one pass over the picture, in whole numbers: the light's
//   share off what is dark, what
//   pass.h's calls laid on what was drawn before them (a triangle's segment
//   says which), then a texel lit by its level, or the ramp's colour at it,
//   the sky's colour over it by its fog, and the sky where nothing is
//   drawn.
// - A pass of the game's own (pass.h's fr_paint) makes the picture again by
//   the game's GLSL, whose program is made the first time it is asked; the
//   next is done to what it made, and so is all that follows.
// - Then pass.h's calls on the finished picture, its glow gathered and
//   blurred in two small pictures first, and over it what the game laid,
//   each pixel's top byte saying how much shows through (FR_CLEAR: all).
//   Last, the picture kept for the next (fr_hold), or that one over this
//   (fr_held), or that one in its place, under what the game laid (fr_under).
//
// In a build with RD_TINT the polygons' program is made another way (TINT) at
// the first list: red and blue are lit apart, each by its own level.
//
// A sized picture's (frame.h's bands) is as large as the window, and filtered,
// blended and smoothed by the core, so its programs are made another way
// (SIZED) at its first list:
//
// - A texel is mixed from its neighbours and its two nearest levels, as
//   draw.c's img_smooth mixes them.
// - Where the depths are brought nearer (frame.h's fr_near), those there were
//   are kept aside for what asks them of what was drawn before.
// - What is blended over (decal.c, particle.c, list.h's fr_list_veil) is a box
//   each on the finished picture, in order.
// - Then the smoothing of the edges, and the tilt-shift, in frame.c's whole
//   numbers; the bend and what the game laid, whose bands alone are copied;
//   and over all of it the last picture shown, kept small from one draw to
//   the next (list.h's struct fr_fade).
//
// An image is copied once and again when its `changed` does, and all are
// when the module's memory was put back from another time (list.h's `kept`).
"use strict";
function flopGpu(X, any = false) {
  const mem = X.memory, canvas = document.createElement("canvas");
  const gl = canvas.getContext("webgl2", { alpha: false, antialias: false, depth: false, stencil: false, powerPreference: "high-performance",
                                             failIfMajorPerformanceCaveat: !any });
  if (!gl) return null;
  const STORE = 4096;                              /* texels across each store */
  let u8 = null, u32 = null, i16 = null, R = null; /* the memory's views; what the context holds */

  /* ---- the shaders ---- */
  const QUAD = `#version 300 es
    void main() { gl_Position = vec4(vec2(gl_VertexID & 1, gl_VertexID >> 1) * 4.0 - 1.0, 0, 1); }`;
  /* what a program is made with, defined at its head: SIZED for a sized picture (list.h's `sized`), TINT for a list whose corners have one */
  const HEAD = `#version 300 es
    /*DEFINES*/
    precision highp float; precision highp int; precision highp usampler2D; precision highp sampler2D;
    const float ZK = 274877906944.0, ZONE = 2147483648.0;   /* FR_ZK; the depth that is 1 in the buffer */
    /* Never one within another's arguments: Direct3D's compiler then reads
       both from the inner one's texture. Name the inner value first. */
    uint at(usampler2D s, uint i) { return texelFetch(s, ivec2(i & ${STORE - 1}u, i / ${STORE}u), 0).r; }
    `;
  const POLY_V = `${HEAD}
    layout(location = 0) in vec3 at3;              /* right, up, ahead */
    layout(location = 1) in uint word;             /* ramp, level and fog as fr_g has them */
    layout(location = 2) in vec2 st;               /* on the image, Q16 of it */
    layout(location = 3) in uint image;            /* list.h's im */
#ifdef SIZED
    layout(location = 4) in uvec2 box;             /* FR_HAS_BOX's */
    flat out uvec2 keep;
#endif
#ifdef TINT
    layout(location = 5) in uint tint;             /* FR_HAS_TINT's */
    out vec2 rb;
#endif
    layout(location = 6) in uvec3 whole;
    layout(location = 7) in uvec4 frac;            /* and list.h's taps */
#ifdef FACE
    layout(location = 8) in uint faces;            /* FR_HAS_FACE's */
    flat out uint side;
#endif
    flat out uvec3 zWhole, zFrac;
    flat out uint taps;
    uniform vec3 view;                             /* the picture's width, its height, VW_F */
    uniform float slack;                           /* not 0: these lie on what is drawn */
    uniform usampler2D images;
    out vec2 lf; out vec2 uv;
    flat out uint lit;                             /* the light's share of the level */
    flat out uint ramp; flat out uvec4 img; flat out uint top; flat out uint seg;
    flat out uint on;                              /* 1: it has an image, whose w is 0 when that is one texel */
    flat out uint mat;                             /* a material's: im, or 0 */
    void main() {
      /* where it lands, 1/256 pixel, cut to whole ones as setup() does; row 0, the picture's top, is the first */
      vec2 p = trunc(at3.xy * view.z * 256.0 / at3.z) * vec2(1, -1);
      zWhole = whole, zFrac = frac.xyz, taps = frac.w;
#ifdef FACE
      side = faces;
#endif
      float z = at3.z;
      if (slack > 0.0) p += 32.0 - vec2(image & 1u, image >> 1 & 1u) * 64.0, z = ZK / st.x;
      gl_Position = vec4(p / (view.xy * 128.0) * z, 0, z);
      /* times ahead, and in the fragment over it again: straight across the picture */
      lf = vec2(word >> 8 & 255u, word >> 16 & 255u) * z;
      ramp = word & 15u;
      seg = image >> 24;
      lit = word >> 24;
#ifdef SIZED
      keep = box;
#endif
#ifdef TINT
      rb = vec2(tint & 255u, tint >> 8 & 255u) * z;
#endif
      uint i = slack > 0.0 ? 0u : image & 0xffffu;
      img = uvec4(0); top = 0u; uv = vec2(0); mat = 0u; on = 0u;
      if ((image >> 20 & 15u) != 0u) mat = image, uv = st;
      else if (i != 0u) {
        img = texelFetch(images, ivec2(i - 1u, 0), 0), on = 1u;
        top = min(img.w >> 24, image >> 16 & 15u);
        uv = st / 65536.0 * vec2(1u << (img.w & 255u), 1u << (img.w >> 8 & 255u));
      }
    }`;
  /* The last vertex gives the triangle's plane. A rasterizer snapping
     corners to sixteenths of a pixel can otherwise reverse two faces.
     As in draw.c's tri, only the low 32 whole bits of the sum matter. */
  const PLANE = `
    flat in uvec3 zWhole, zFrac;
    float polyDepth() {
      if (all(equal(zWhole | zFrac, uvec3(0)))) return floor(gl_FragCoord.w * ZK);
      uvec2 p = uvec2(gl_FragCoord.xy);
      uint carry = (zFrac.x + zFrac.y * p.x + zFrac.z * p.y) >> 16;
      return float(int(zWhole.x + zWhole.y * p.x + zWhole.z * p.y + carry));
    }`;
  const POLY_F = `${HEAD}${PLANE}
    in vec2 lf; in vec2 uv;
    flat in uint lit; flat in uint ramp; flat in uvec4 img; flat in uint top; flat in uint seg; flat in uint mat; flat in uint on;   /* img: its texels, its smaller copies, its colours; w: wlog, hlog, cutoff, mips */
    uniform usampler2D bytes, words;
    uniform sampler2D under; uniform float slack;  /* the depth these lie on; how near it they must be, beside their slope's share: 0, they do not lie */
    layout(location = 0) out uint word; layout(location = 1) out uint texel; layout(location = 2) out uint share;
#ifdef FACE
    flat in uint side; layout(location = 3) out uint face;
#endif
    flat in uint taps;
    /* draw.c's taps along a pixel's longer step on the image, r its square and rs the shorter's: how many */
    int slanted(float r, float rs) { return taps < 2u || r < 4.0 || r < 4.0 * rs ? 1 : taps > 2u && r >= 16.0 && r >= 16.0 * rs ? 4 : 2; }
    uniform uint tiles; uniform uint mats[9];      /* where tex.h's tiles are in bytes, and each one's contrast */
    /* a material's texel at t, 1/256 texel, of its smaller copy m */
    int tile(uint a, ivec2 t, int m) {
      ivec2 c = t >> (8 + m) & (127 >> m);
      return int(at(bytes, a + uint((16384 - (16384 >> 2 * m)) * 4 / 3 + (c.y << (7 - m)) + c.x)));
    }
    int lg8(int x) { return (floatBitsToInt(float(x)) >> 15) - 32512; }
    /* draw.c's span: the level l moved by the material */
    int moved(int l) {
      int a = int(1.0 / gl_FragCoord.w), which = int(mat >> 20 & 15u) - 1, lod8 = (3 * lg8(a) - int(mat & 32767u)) >> 1, lod = lod8 >> 6;
      int fine = lod > -4 || (mat & 32768u) != 0u ? 0 : lod < -8 ? 128 : (-4 - lod) * 32;
      int amp = (a < 122880 ? 256 : a >= 655360 ? 0 : (655360 - a) * 31 >> 16) * int(mats[which]);   /* TX_NEAR, TX_FAR */
      if (amp == 0) return l;
      lod8 = clamp(lod8, 0, 1792);
      int m = lod8 >> 8, fr = m < 7 ? lod8 & 255 : 0;
      uint from = tiles + uint(which * 21846);     /* TX_BYTES */
      ivec2 t = ivec2(floor(uv));
      int c = ((tile(from, t, m) * (256 - fr) + (fr != 0 ? tile(from, t, m + 1) * fr : 0)) >> 8) - 128;
      if (fine != 0) c += (int(at(bytes, tiles + uint(6 * 21846 + ((t.y >> 5 & 127) << 7 | t.x >> 5 & 127)))) - 128) * fine >> 8;   /* TX_GRAIN */
      return clamp(l + ((c * amp >> 16) * (l + 64) >> 8), 0, 255);
    }
    const uint bayer[16] = uint[16](0u, 8u, 2u, 10u, 12u, 4u, 14u, 6u, 3u, 11u, 1u, 9u, 15u, 7u, 13u, 5u);
#ifdef TINT
    in vec2 rb;
#endif
#ifdef SIZED
    /* draw.c's img_smooth: a texel is the four nearest at its level, mixed, the art's own by contour, held to the patch or repeating */
    flat in uvec2 keep;
    uvec4 four(uint c) { return uvec4(c >> 16, c >> 8, c, c >> 24) & 255u; }
    uvec4 lerp2(uvec4 a, uvec4 b, uint k) { return (a * (256u - k) + b * k) >> 8; }
    uvec4 contour(uint c00, uint c10, uint c01, uint c11, uvec2 f, int k) {
      if (c00 == c10 && c01 == c11 || c00 == c01 && c10 == c11) {
        int t = int(c00 == c10 ? f.y : f.x);
        bool flip = t > 128;
        t = (((flip ? 256 - t : t) - 128) * k >> 8) + 128;
        return lerp2(four(flip ? c11 : c00), four(flip ? c00 : c11), uint(max(t, 0)));
      }
      uint c[4] = uint[4](c00, c10, c01, c11), w[4] = uint[4]((256u - f.x) * (256u - f.y), f.x * (256u - f.y), (256u - f.x) * f.y, f.x * f.y);
      uint ca = c00, wa = 0u, cb = 0u, wb = 0u, all4[4];
      bool other = false;
      for (int i = 0; i < 4; i++) {                /* each colour's weight: its corners' */
        uint a = 0u;
        for (int j = 0; j < 4; j++) a += c[j] == c[i] ? w[j] : 0u;
        all4[i] = a;
      }
      for (int i = 0; i < 4; i++) if (all4[i] > wa) ca = c[i], wa = all4[i];
      for (int i = 0; i < 4; i++) if (c[i] != ca && (!other || all4[i] > wb)) cb = c[i], wb = all4[i], other = true;
      if (!other) return four(ca);
      int t = int(wa + wb == 65536u ? wb >> 8 : (wb << 8) / (wa + wb));
      return lerp2(four(ca), four(cb), uint(max(((t - 128) * k >> 8) + 128, 0)));
    }
    uvec4 bilinear(vec2 uv, uint l, int k) {
      uint wl = img.w & 255u, hl = img.w >> 8 & 255u;
      vec2 q = uv / float(1u << l) - 0.5, whole = floor(q);
      uvec2 f = uvec2((q - whole) * 256.0);
      ivec2 a = ivec2(whole), b = a + 1, m = ivec2((1u << wl) - 1u, (1u << hl) - 1u) >> l;
      if (keep.x != 0u || keep.y != 0xffffffffu) {
        ivec2 lo = ivec2(keep.x & 65535u, keep.x >> 16) >> l, hi = ivec2(keep.y & 65535u, keep.y >> 16) >> l;
        a = clamp(a, lo, hi), b = clamp(b, lo, hi);
      }
      a &= m, b &= m;
      if (l == 0u) {
#define ART(X, Y) at(bytes, img.x + (uint(Y) << wl) + uint(X))
        uint c00 = ART(a.x, a.y), c10 = ART(b.x, a.y), c01 = ART(a.x, b.y), c11 = ART(b.x, b.y);
        c00 = at(words, img.z + c00), c10 = at(words, img.z + c10), c01 = at(words, img.z + c01), c11 = at(words, img.z + c11);
        return contour(c00, c10, c01, c11, f, k);
      }
      uint n = img.y;
      for (uint i = 1u; i < l; i++) n += (1u << wl >> i) * (1u << hl >> i);
#define FAR(X, Y) four(at(words, n + uint(Y) * (1u << wl >> l) + uint(X)))
      return lerp2(lerp2(FAR(a.x, a.y), FAR(b.x, a.y), f.x), lerp2(FAR(a.x, b.y), FAR(b.x, b.y), f.x), f.y);
    }
    vec2 patched(vec2 q) { return keep.x != 0u || keep.y != 0xffffffffu ? clamp(q, vec2(keep.x & 65535u, keep.x >> 16), vec2(keep.y & 65535u, keep.y >> 16) + 0.999) : q; }
#else
    uint one(vec2 at2, uint l) {                   /* the texel there of its smaller copy l, past the larger ones before it */
      uint wl = img.w & 255u, hl = img.w >> 8 & 255u, n = 0u;
      uvec2 t = uvec2(ivec2(floor(at2))) & uvec2((1u << wl) - 1u, (1u << hl) - 1u);
      if (l == 0u) {
        uint c = at(bytes, img.x + (t.y << wl) + t.x);
        return at(words, img.z + c);
      }
      for (uint i = 1u; i < l; i++) n += (1u << wl >> i) * (1u << hl >> i);
      return at(words, img.y + n + ((t.y >> l) * (1u << wl >> l)) + (t.x >> l));
    }
#endif
    void main() {
      uvec2 q = uvec2(clamp(floor(lf * gl_FragCoord.w + 0.5), 0.0, 255.0));
      vec2 dx = dFdx(uv) * 65536.0, dy = dFdy(uv) * 65536.0;
      if (mat != 0u) q.x = uint(moved(int(q.x)));
      word = ramp | q.x << 8 | q.y << 16 | seg << 24;
      texel = 0u, share = lit;
#ifdef FACE
      face = side;
#endif
      if (slack > 0.0) {                           /* draw.c's lay_tri */
        float z = gl_FragCoord.w * ZK, down = texelFetch(under, ivec2(gl_FragCoord.xy), 0).r * ZONE;
        if (abs(z - down) > (abs(dFdx(z)) + abs(dFdy(z))) / 4.0 + z / 8192.0 + slack || down == 0.0) discard;
      }
#ifdef SIZED
      if (on != 0u) {
        uint lq = 0u;
        float r = top > 0u ? max(dot(dx, dx), dot(dy, dy)) / 4294967296.0 : 0.0;
        int nt = slanted(r, min(dot(dx, dx), dot(dy, dy)) / 4294967296.0);
        r /= float(nt * nt);
        if (r >= 1.0) {
          float e = floor(log2(r));
          e = exp2(e) > r ? e - 1.0 : exp2(e + 1.0) <= r ? e + 1.0 : e;
          lq = min((uint(e) * 16u + uint(floor((r / exp2(e) - 1.0) * 16.0))) >> 1, top << 4);
        }
        vec2 s = max(abs(dx), abs(dy)) / 65536.0;  /* texels a pixel goes, across the image and down it */
        uvec4 c = uvec4(nt / 2);
        for (int i = 0; i < nt; i++) {
          vec2 q = nt == 1 ? uv : patched(uv + (dot(dx, dx) > dot(dy, dy) ? dx : dy) / 65536.0 * float(2 * i + 1 - nt) / float(2 * nt));
          uvec4 one = bilinear(q, lq >> 4, int(clamp(256.0 / max(max(s.x, s.y), 1.0 / 256.0), 256.0, 65536.0)));
          if ((lq & 15u) != 0u) one = lerp2(one, bilinear(q, (lq >> 4) + 1u, 256), (lq & 15u) << 4);
          c += one;
        }
        c /= uint(nt);
        if (c.a < (img.w >> 16 & 255u)) discard;
        texel = c.r << 16 | c.g << 8 | c.b | 0x88000000u;
      }
#else
      if (on != 0u) {
        uint l = 0u;
        int nt = 1;
        if (top > 0u) {                            /* by the larger of a pixel's steps across and down the picture, in texels */
          float r = max(dot(dx, dx), dot(dy, dy)) / 4294967296.0;
          nt = slanted(r, min(dot(dx, dx), dot(dy, dy)) / 4294967296.0);
          r /= float(nt * nt);
          if (r >= 1.0) {
            float e = floor(log2(r));
            e = exp2(e) > r ? e - 1.0 : exp2(e + 1.0) <= r ? e + 1.0 : e;
            uint lq = min((uint(e) * 16u + uint(floor((r / exp2(e) - 1.0) * 16.0))) >> 1, top << 4);
            l = min((lq + bayer[(uint(gl_FragCoord.y) & 3u) * 4u + (uint(gl_FragCoord.x) & 3u)]) >> 4, top);
          }
        }
        if (nt == 1) texel = one(uv, l);
        else {                                     /* an opaque image at a slant: the taps' mean */
          vec2 far = (dot(dx, dx) > dot(dy, dy) ? dx : dy) / 65536.0;
          uvec3 sum = uvec3(nt / 2);
          for (int i = 0; i < nt; i++) { uint c = one(uv + far * float(2 * i + 1 - nt) / float(2 * nt), l); sum += uvec3(c >> 16, c >> 8, c) & 255u; }
          sum /= uint(nt);
          texel = 0xff000000u | sum.r << 16 | sum.g << 8 | sum.b;
        }
        if (texel >> 24 < (img.w >> 16 & 255u)) discard;
        texel = texel & 0xffffffu | 0x88000000u;   /* an image's, never 0: its top byte, how red and blue are lit beside green, 8 each alike */
      }
#endif
#ifdef TINT
      if (on != 0u) { uvec2 k = uvec2(clamp(rb * gl_FragCoord.w + 0.0625, 0.0, 127.0)) >> 3; texel = texel & 0xffffffu | k.x << 28 | k.y << 24; if (texel == 0u) texel = 0x88000000u; }   /* black, however it is lit */
#endif
      gl_FragDepth = polyDepth() / ZONE;
    }`;
  /* The shadows, each giving the segment it falls on all before (list.h),
     where it falls on something. What is left out of the light's share, or
     shades itself (254, shadow.h's SH_SELF), they ask of `shares`. */
  const DEEP = `uniform usampler2D words; uniform sampler2D depth;
#ifdef SIZED
    /* what was drawn before the last of the depths brought nearer (list.h's FR_CUT_NEAR), of a segment before that cut, has its own depth in past */
    uniform sampler2D past; uniform uint before;
    float deep(ivec2 p) { return (before != 0u && texelFetch(words, p, 0).r >> 24 < before ? texelFetch(past, p, 0).r : texelFetch(depth, p, 0).r) * ZONE; }
#else
    float deep(ivec2 p) { return texelFetch(depth, p, 0).r * ZONE; }
#endif
    `;
  const DARK = `${DEEP}uniform usampler2D shares;
    out uint dusk;
    bool lit(ivec2 p, uint seg) { uint s = texelFetch(shares, p, 0).r; return s != 0u && s != 255u && texelFetch(words, p, 0).r >> 24 < seg && deep(p) > 0.0; }
    `;
  /* what stands in place: shadow.c's ask, dark and dark_off, p its struct fr_sun's */
  const SUN_F = `${HEAD}${DARK}
    uniform highp isampler2D grids; uniform ivec4 sun[13];
    const float RS = 8388608.0;
    int height(int grid, ivec2 i) { return texelFetch(grids, ivec2(i.x, 384 * grid + i.y), 0).r; }
    bool dark(int k, ivec2 at, int py) {
      ivec4 l = sun[4 + 3 * k];
      at -= l.xy + (1 << l.z >> 1);
      ivec2 i = at >> l.z, f = at >> (l.z - 8) & 255, c = i + (f >> 7);
      int a = height(3 * k, i), b = height(3 * k, i + ivec2(0, 1));
      a = a * 256 + (height(3 * k, i + ivec2(1, 0)) - a) * f.x;
      b = b * 256 + (height(3 * k, i + ivec2(1, 1)) - b) * f.x - a;
      if (py < (a + (b >> 8) * f.y + ((b & 255) * f.y >> 8)) >> 8) return true;
      int t = height(3 * k + 2, c);
      return t != -32768 && py >= height(3 * k + 1, c) && py < t;
    }
    vec3 ray(ivec2 p) { return vec3(sun[0].xyz + sun[1].xyz * p.x + sun[2].xyz * p.y); }
    vec3 there(ivec2 p, float z) { return floor(ZK / z) * ray(p) / RS; }
    /* how far q's depth is from z, one of another face's farther than any of p's own */
    float far(ivec2 q, float z, uint share, uint ramp) {
      if (any(lessThan(q, ivec2(0))) || any(greaterThanEqual(q, textureSize(depth, 0)))) return 1e20;
      float o = deep(q);
      uint s = texelFetch(shares, q, 0).r;
      return o == 0.0 ? 1e20 : abs(o - z) + ((texelFetch(words, q, 0).r & 15u) == ramp && (s == share || s == 0u) ? 0.0 : 1073741824.0);
    }
    void main() {
      ivec2 p = ivec2(gl_FragCoord.xy);
      uint share = texelFetch(shares, p, 0).r, w = texelFetch(words, p, 0).r, ramp = w & 15u;
      if (!lit(p, uint(sun[0].w)) || share == 254u) discard;
      dusk = uint(sun[0].w);
      float z = deep(p);
      vec3 v = there(p, z);
      ivec2 at = ivec2(sun[1].w, sun[2].w) + ivec2(v.xy);
      int py = (sun[3].x + int(v.z)) / 128, k = 0;
      for (; k < 3; k++) {
        ivec4 b = sun[5 + 3 * k], j = sun[6 + 3 * k];
        if (uint(at.x - b.z) < uint(b.w) && uint(at.y - j.x) < uint(j.y)) break;
      }
      if (k == 3) discard;
      at.x -= sun[5 + 3 * k].x, py += sun[5 + 3 * k].y;
      if (!dark(k, at, py)) discard;
      if (ramp >= 1u && ramp <= 3u || int(w >> 8 & 255u) - int(share) >= sun[3].y) return;   /* RP_GROUND .. RP_PATH */
      /* asked again from out of its own face */
      ivec2 sx = ivec2(1, 0), sy = ivec2(0, 1);
      float l = far(p - sx, z, share, ramp), r = far(p + sx, z, share, ramp), u = far(p - sy, z, share, ramp), d = far(p + sy, z, share, ramp);
      if (min(l, r) > 1e19 || min(u, d) > 1e19) return;
      if (r > l) sx = -sx;
      if (d > u) sy = -sy;
      vec3 a = (there(p + sx, deep(p + sx)) - v) * float(sx.x), b = (there(p + sy, deep(p + sy)) - v) * float(sy.y), n = cross(a, b);
      if (dot(n, ray(p)) > 0.0) n = -n;
      vec3 m = abs(n);
      float big = max(m.x, max(m.y, m.z)), len = big + (m.x + m.y + m.z - big) * 0.375;
      if (len > 0.0 && !dark(k, at + ivec2(n.xy * float(4 << sun[4 + 3 * k].z) / len), py)) discard;
    }`;
  /* the bodies': a box on the picture each, cast.c's shaded in it, the last of them drawn first */
  const CAST_V = `${HEAD}
    uniform highp isampler2D ops; uniform int last; uniform vec2 size;
#ifdef SIZED
    uniform int way;                               /* -1: the first of them first */
#else
    const int way = 1;
#endif
    flat out int i;
    void main() {
      i = last - gl_InstanceID * way;
      ivec4 a = texelFetch(ops, ivec2(0, i), 0);
      int v = gl_VertexID;                         /* two triangles */
      vec2 p = mix(vec2(a.zw), vec2(texelFetch(ops, ivec2(1, i), 0).xy), vec2(v == 1 || v > 3, v == 2 || v == 3 || v == 5));
      gl_Position = vec4(p / size * 2.0 - 1.0, 0, 1);
    }`;
  const CAST_F = `${HEAD}${DARK}
    uniform highp isampler2D ops; uniform usampler2D cells; uniform float f;   /* VW_F */
    flat in int i;
    ivec4 op(int k) { return texelFetch(ops, ivec2(k, i), 0); }
    void main() {
      ivec2 p = ivec2(gl_FragCoord.xy);
      ivec4 o1 = op(1), v1 = op(2), v5 = op(3), v9 = op(4);
      int seg = op(0).y, far = op(5).x, csh = far & 15, cl = 1 << csh;
      if (!lit(p, uint(seg))) discard;
      ivec3 d = v9.xyz + ivec3(floor(ZK / deep(p)) * vec3(ivec3(o1.w, v1.xy) + ivec3(v1.zw, v5.x) * p.x + v5.yzw * p.y) / (f * 32768.0));
      if (d.z > 1024 || d.z < -(far >> 4)) discard;   /* on the light's side of the body, or past its reach */
      d.xy += (128 << csh) - cl / 2;
      ivec2 c = d.xy >> csh, q = d.xy & (cl - 1), lo = ivec2(v9.w & 255, v9.w >> 16 & 255), n = ivec2(v9.w >> 8 & 255, v9.w >> 24 & 255) - lo + 1;
      if (any(lessThan(c, ivec2(0))) || any(greaterThanEqual(c, ivec2(255)))) discard;
      int sum = 0;                                 /* the four cells round it, weighed */
      for (int k = 0; k < 4; k++) {
        ivec2 o = ivec2(k & 1, k >> 1), e = c + o - lo, by = (cl - q) * (1 - o) + q * o;
        if (all(greaterThanEqual(e, ivec2(0))) && all(lessThan(e, n))) sum += by.x * by.y * int(at(cells, uint(o1.z + e.y * n.x + e.x)));
      }
      if (sum < 255 * cl * cl / 2) discard;
      dusk = uint(seg);
    }`;
  /* a part's own: draw.c's dr_decal, within 1 / 2^ramp of the depth there */
  const SHADE_F = `${HEAD}${DARK}${PLANE}
    in vec2 lf; in vec2 uv; flat in uint ramp; flat in uint seg;
    void main() {
      ivec2 p = ivec2(gl_FragCoord.xy);
      float z = deep(p);
      if (!lit(p, seg) || abs(polyDepth() - z) >= floor(z / exp2(float(ramp)))) discard;
      dusk = seg;
    }`;
  const CLEAR_F = `#version 300 es
    void main() { gl_FragDepth = 0.0; }`;
  /* FR_CUT_NEAR's two: the depths of what is of segment `from` or after, for past; and every depth, z */
  const PAST_F = `${HEAD}
    uniform usampler2D words; uniform sampler2D depth; uniform uint from;
    void main() {
      ivec2 p = ivec2(gl_FragCoord.xy);
      if (texelFetch(words, p, 0).r >> 24 < from) discard;
      gl_FragDepth = texelFetch(depth, p, 0).r;
    }`;
  const NEAR_F = `${HEAD}
    uniform float z;
    void main() { gl_FragDepth = z / ZONE; }`;
  /* FR_OP_STAMP, FR_OP_MIST, FR_OP_VEIL and FR_OP_TRI, a box each in order, blended on the finished picture; or with PAINT, their segment where there is any */
  const BLEND_F = `${HEAD}${DEEP}
    uniform highp isampler2D ops; uniform usampler2D pixels, masks;
    flat in int i;
#ifdef PAINT
    out uint o;
#else
    out vec4 o;
#endif
    ivec4 op(int k) { return texelFetch(ops, ivec2(k, i), 0); }
    void main() {
      ivec2 p = ivec2(gl_FragCoord.xy);
      ivec4 o0 = op(0), o1 = op(1), v1 = op(2), v5 = op(3), v9 = op(4), v13 = op(5);
      if (texelFetch(words, p, 0).r >> 24 >= uint(o0.y)) discard;
      uint rgb = 0u;
      int a = 0;
      float z = deep(p);
      if (o0.x == 6) {                             /* decal.c's paint */
        if (z <= 1.0) discard;
        ivec2 q = ivec2(p.x - o0.z, p.y);
        vec3 ray = vec3(ivec3(o1.w, v1.xy) + ivec3(v1.zw, v5.x) * q.x + v5.yzw * q.y) / 268435456.0, d = vec3(v9.xyz) + ray * floor(ZK / z);
        float r = float(v9.w);
        int side = v13.y, how = v13.z;
        if (abs(float(v9.z) + ray.z * (ZK / z)) > float(v13.x)) discard;   /* a floor may lie just past it: not by the whole a */
        ivec2 t = ivec2(floor((floor(d.xy) + r) * float(side) / (2.0 * r)));
        if (any(lessThan(t, ivec2(0))) || any(greaterThanEqual(t, ivec2(side)))) discard;
        if ((how >> 12 & 1) != 0) t.y = side - 1 - t.y;
        if ((how & 1) != 0) t = ivec2(t.y, side - 1 - t.x);
        if ((how & 2) != 0) t = side - 1 - t;
        rgb = at(pixels, uint(o1.z) + uint(t.y * side + t.x));
        a = int(rgb >> 24) * (how >> 2 & 1023) / 255;
      } else if (o0.x == 7) {                      /* particle.c's mist_job */
        ivec2 m = ivec2(o1.w, v1.x), d = p - m;
        int r = v1.y, dx = v1.z, dy = v1.w, front = v5.y, back = v5.z;
        ivec2 u = ivec2((64 << 14) + d.x * dx + d.y * dy, (64 << 14) + d.y * dx - d.x * dy), t = u >> 14;
        if (z >= float(front) || any(lessThan(u, ivec2(0))) || any(greaterThanEqual(t, ivec2(128)))) discard;
        uint from = uint(o1.z) + uint(t.y * 128 + t.x);
        a = int(at(masks, from));
        if (r > 64 && all(lessThan(t, ivec2(127)))) {
          ivec2 f = u >> 6 & 255;
          a = ((a * (256 - f.x) + int(at(masks, from + 1u)) * f.x) * (256 - f.y) + (int(at(masks, from + 128u)) * (256 - f.x) + int(at(masks, from + 129u)) * f.x) * f.y) >> 16;
        }
        a = a * v5.x >> 8;
        if (z > float(back)) a = int(float(a) * (float(front) - z) / float(front - back));
        rgb = uint(v5.w);
      } else if (o0.x == 13) {                     /* decal.c's veil_job */
        vec3 x = vec3(ivec3(o1.w, v1.xy)), y = vec3(ivec3(v1.zw, v5.x)), deeps = vec3(v5.yzw), much = vec3(v9.xyz);
        float at = float(p.x) * 256.0 + 129.0, row = float(p.y) * 256.0 + 128.0;
        if (row < y.x || row >= y.z) discard;
        float k = (row - y.x) / (y.z - y.x);
        vec3 l = vec3(mix(x.x, x.z, k), mix(deeps.x, deeps.z, k), mix(much.x, much.z, k)), r;
        if (row < y.y) k = (row - y.x) / (y.y - y.x), r = vec3(mix(x.x, x.y, k), mix(deeps.x, deeps.y, k), mix(much.x, much.y, k));
        else k = (row - y.y) / (y.z - y.y), r = vec3(mix(x.y, x.z, k), mix(deeps.y, deeps.z, k), mix(much.y, much.z, k));
        if (min(l.x, r.x) >= at || max(l.x, r.x) < at) discard;
        l = mix(l, r, (at - 1.0 - l.x) / (r.x - l.x));
        if (l.y <= z) discard;
        rgb = uint(v9.w), a = min(256, int(l.z));
      } else rgb = uint(o1.w), a = v1.x;           /* FR_OP_VEIL */
      if (a <= 0) discard;
#ifdef PAINT
      o = uint(o0.y);
#else
      /* each blend cuts down to a whole level as fr_blend does, where the GPU rounds */
      o = vec4(max(vec3(rgb >> 16 & 255u, rgb >> 8 & 255u, rgb & 255u) * float(a) / 256.0 - 0.49, 0.0) / 255.0, float(a) / 256.0);
#endif
    }`;
  /* list.h's struct fr_op, six texels of four: o[0] kind, segment, x0, y0; o[1] x1, y1, image, v[0]; then v[1] on */
  const OPS = `uniform highp isampler2D ops; uniform int from, to;
    ivec4 op(int i, int k) { return texelFetch(ops, ivec2(k, i), 0); }
    bool within(int i, ivec4 a, ivec2 p) { ivec2 e = op(i, 1).xy; return all(greaterThanEqual(p, a.zw)) && all(lessThan(p, e)); }
    uvec3 rgb(uint c) { return uvec3(c >> 16, c >> 8, c) & 255u; }
    `;
  const FINISH_F = `${HEAD}${OPS}
    uniform usampler2D drawn, texels, sky, lut, words, rows, cols, shares, dusks;
    uniform ivec4 air;                             /* whether the sky is a picture; whether the list has its rows and columns; clouds; cloud */
    uniform sampler2D depth;
    uniform uint dark; uniform ivec3 view;         /* the picture's size, VW_F */
#ifdef SIZED
    uniform usampler2D painted; uniform ivec4 window;
    uniform uint sky_seg; uniform uvec3 hard; uniform uvec2 tones;   /* list.h's flat, haze, hazemax; tones */
    uniform uint sky_over;
    out vec4 shown;                                /* its lightness in its top byte, for the edges */
    uvec4 o;
#else
    out uvec4 o;
#endif
    /* sky.c's sky at p, or what it lends the fog of what is drawn there */
    uvec3 heaven(ivec2 p, bool fog) {
      uvec2 r = texelFetch(rows, ivec2(p.y, 0), 0).rg, c = texelFetch(cols, ivec2(p.x, 0), 0).rg;
      int lit = int(r.y * c.x >> 16), l = int(r.x & 255u) + (fog ? lit / 2 : lit);
      uint w = r.x >> 8 & 255u;
      if (!fog && w != 0u) l += (air.w + lit - l) * clamp((int((c.y >> 8u * (r.x >> 16) & 255u) * w >> 8) - 255 + air.z) * 8, 0, 256) >> 8;
      return rgb(texelFetch(lut, ivec2(min(l, 255), 16), 0).r);
    }
#ifdef SIZED
    /* frame.h's fr_sky at p: the sky's level, how much lies over it, that's level, the fog's level */
    uvec4 corner(ivec2 c) { uint v = texelFetch(sky, c, 0).r; return uvec4(v, v >> 8, v >> 16, v >> 24) & 255u; }
    uvec4 between(ivec2 p) {
      ivec2 c = p >> 4;
      uvec2 to = uvec2(p & 15);
      return ((corner(c) * (16u - to.y) + corner(c + ivec2(0, 1)) * to.y) * (16u - to.x)
        + (corner(c + ivec2(1, 0)) * (16u - to.y) + corner(c + ivec2(1, 1)) * to.y) * to.x) >> 8;
    }
#endif
    void main() {
      ivec2 p = ivec2(gl_FragCoord.xy);
#ifdef SIZED
      shown = vec4(0, 0, 0, 1);
      if (any(lessThan(p, window.xy)) || any(greaterThanEqual(p, window.zw))) return;
      uvec4 given = air.x != 0 ? between(p) : uvec4(0);
      uint own = given.w << 24, much = given.y + (given.y >> 7);
      uvec3 c = air.x == 0 ? heaven(p, false) : (rgb(texelFetch(lut, ivec2(given.x, 16), 0).r) * (256u - much) + rgb(texelFetch(lut, ivec2(given.z, sky_over), 0).r) * much) >> 8, s;
#else
      uint own = texelFetch(sky, p, 0).r;
      uvec3 c = air.x != 0 ? rgb(own) : heaven(p, false), s;
#endif
      float z = texelFetch(depth, p, 0).r * ZONE;
      if (z > 0.0) {
        s = air.y != 0 ? heaven(p, true) : rgb(texelFetch(lut, ivec2(own >> 24, 16), 0).r);
        uint w = texelFetch(drawn, p, 0).r, l = w >> 8 & 255u, f = w >> 16 & 255u, image = texelFetch(texels, p, 0).r, seg = w >> 24;
        uvec3 t = rgb(image);
        bool has = image != 0u;
        uint dusk = texelFetch(dusks, p, 0).r;
#ifdef SIZED
        uint paint = texelFetch(painted, p, 0).r;  /* blended over before the shadow came: it has no light to lose */
        if (paint != 0u && paint < dusk) dusk = 0u;
        if (paint != 0u && paint < sky_seg) s = rgb(texelFetch(lut, ivec2(texelFetch(shares, p, 0).r, 0), 0).r);   /* RP_SKY's */
#endif
        if (dusk != 0u) {                          /* shadow.c's sh_dark */
          uint share = texelFetch(shares, p, 0).r;
          share = share == 254u ? 64u : share;
#ifdef SIZED
          uint n = tones[w >> 3 & 1u] >> 4u * (w & 7u) & 15u;
          if (hard.x != 0u && n > 1u) n = 255u / (n - 1u), share = max((share + n / 2u) / n, 1u) * n;
#endif
          l -= min(l, share);
        }
        for (int i = from; i < to; i++) {
          ivec4 a = op(i, 0);
          if (uint(a.y) <= seg || !within(i, a, p)) continue;
          ivec4 b = op(i, 1), v1 = op(i, 2);
          if (a.x == 1) {                          /* FR_OP_SHADOW: pass.c's fr_shadows */
            int r = b.w, h = v1.x, y = v1.y, rad = v1.z, strength = v1.w;
            ivec2 sc = op(i, 3).xy;
            int down = (2 * p.y + 1 - view.y) * sc.y - 2 * view.z * sc.x;
            if (down <= 0) continue;
            float deep = floor(float(y) * float(2 * view.z) * 16384.0 / float(down));
            if (deep < 409.0 || deep > 163840.0) continue;
            int dh = int((deep * 16384.0 + float(y) * float(sc.x)) / float(sc.y)) - h;
            float zf = floor(ZK / deep);
            if (abs(dh) >= rad || abs(z - zf) > floor(zf / 200.0)) continue;
            int dx = int(float(2 * p.x + 1 - view.x) * deep / float(2 * view.z)) - r, d = dx * dx + dh * dh, r2 = rad * rad;
            if (abs(dx) >= rad || d >= r2) continue;
            uint k = rad < 4096 ? uint(r2 - d) * 256u / uint(r2) : uint(float(r2 - d) * 256.0 / float(r2));
            l -= l * uint(strength) * k * k >> 24;
          } else if (has) {                        /* FR_OP_LAY: pass.c's fr_lay */
            ivec4 v5 = op(i, 3), v9 = op(i, 4), v13 = op(i, 5);
            vec2 q = vec2(p);
            vec3 ray = (vec3(b.w, v1.xy) + vec3(v1.zw, v5.x) * q.x + vec3(v5.yzw) * q.y) / 268435456.0, off = vec3(v9.xyz);
            float rad = float(v9.w), deep = ZK / z;
            int side = v13.y, how = v13.w;
            if (abs(off.z + ray.z * deep) > float(v13.x)) continue;
            if ((how & 256) != 0 && ray.z != 0.0) deep = (float(v13.z) - off.z) / ray.z;
            vec2 at2 = floor((off.xy + ray.xy * deep + rad) * float(side) / (2.0 * rad));
            if (any(lessThan(at2, vec2(0))) || any(greaterThanEqual(at2, vec2(side)))) continue;
            if ((how & 512) != 0) at2.y = float(side - 1) - at2.y;
            uint g = at(words, uint(b.z) + uint(at2.y) * uint(side) + uint(at2.x)), al = g >> 24;
            t = (t * (255u - al) + rgb(g) * al) / 255u;
            l = (l * (255u - al) + uint(how & 255) * al) / 255u;
          }
        }
        uvec3 each = uvec3(clamp(ivec3(int(l)) + ivec3(int(image >> 28) - 8, 0, int(image >> 24 & 15u) - 8) * 8, 0, 255));   /* frame.c's tint_k */
        c = has ? t * (dark + ((256u - dark) * each + 127u) / 255u) >> 8 : rgb(texelFetch(lut, ivec2(l, w & 15u), 0).r);
#ifdef SIZED
        if (hard.x != 0u) {
          uint e = 3u * f + 128u >> 8;
          ivec3 to = ivec3(rgb(hard.y)) - ivec3(c);
          if (has) c = uvec3(ivec3(c) + sign(to) * (abs(to) * int(e * hard.z / 3u) / 255));
          else if (e != 0u) c = rgb(texelFetch(lut, ivec2(l, 1u + 16u * e + (w & 15u)), 0).r);
          f = 0u;
        }
#endif
        f += f >> 7;
        c = (c * (256u - f) + s * f) >> 8;
      }
      o = uvec4(c, 255);
#ifdef SIZED
      shown = vec4(vec3(c) / 255.0, float((c.r * 77u + c.g * 150u + c.b * 29u) >> 8) / 255.0);
#endif
    }`;
  /* ---- a sized picture's finish (frame.c): its colours pushed from grey and their lightness; its edges smoothed; its halves blurred ---- */
  const TONE_F = `${HEAD}
    uniform sampler2D scene; uniform int sat;
    out vec4 o;
    void main() {
      ivec3 c = ivec3(texelFetch(scene, ivec2(gl_FragCoord.xy), 0).rgb * 255.0 + 0.5);
      const ivec3 by = ivec3(77, 150, 29);
      int l = (c.r * 77 + c.g * 150 + c.b * 29) >> 8;
      if (sat != 256) c = clamp(l * 256 + (c - l) * sat, 0, 65535) >> 8;
      o = vec4(vec3(c) / 255.0, float((c.r * 77 + c.g * 150 + c.b * 29) >> 8) / 255.0);
    }`;
  /* edges_job and edge_px */
  const EDGES_F = `${HEAD}
    uniform sampler2D scene; uniform ivec4 window;
    out vec4 o;
    const int reach[8] = int[8](1, 1, 2, 2, 2, 2, 4, 8);
    ivec2 held(ivec2 p) { return clamp(p, window.xy, window.zw - 1); }
    int L(ivec2 p) { return int(texelFetch(scene, held(p), 0).a * 255.0 + 0.5); }
    void main() {
      ivec2 p = ivec2(gl_FragCoord.xy), dx = ivec2(1, 0), dy = ivec2(0, 1);
      o = texelFetch(scene, p, 0);
      if (held(p) != p) return;
      int m = int(o.a * 255.0 + 0.5), n = L(p - dy), s = L(p + dy), w = L(p - dx), e = L(p + dx);
      int hi = max(max(max(m, n), max(s, w)), e), lo = min(min(min(m, n), min(s, w)), e), range = hi - lo;
      if (range < 8 || range * 8 < hi) return;
      int nw = L(p - dx - dy), ne = L(p + dx - dy), sw = L(p - dx + dy), se = L(p + dx + dy);
      int sub = min(abs(2 * (n + s + w + e) + nw + ne + sw + se - 12 * m) * 256 / (12 * range), 256);
      sub = (768 - 2 * sub) * (sub * sub >> 8) >> 8;
      sub = (sub * sub >> 8) * 3 / 4;
      int eh = abs(nw + sw - 2 * w) + 2 * abs(n + s - 2 * m) + abs(ne + se - 2 * e);
      int ev = abs(nw + ne - 2 * n) + 2 * abs(w + e - 2 * m) + abs(sw + se - 2 * s);
      bool horz = eh >= ev;
      int ln = horz ? n : w, ls = horz ? s : e, gn = abs(ln - m), gs = abs(ls - m);
      bool first = gn >= gs;
      int grad = first ? gn : gs, pair = (first ? ln : ls) + m;
      ivec2 along = horz ? dx : dy, across = (horz ? dy : dx) * (first ? -1 : 1);
      bool below = 2 * m < pair, dn = false, dp = false;
      int kn = 0, kp = 0, en = 0, ep = 0, at = horz ? p.x : p.y, from = horz ? window.x : window.y, to = (horz ? window.z : window.w) - 1;
      for (int j = 0; j < 8 && !(dn && dp); j++) {
        if (!dn) {
          kn += reach[j];
          ivec2 q = p - along * kn;
          en = L(q) + L(q + across) - pair;
          dn = 2 * abs(en) >= grad || at - kn <= from;
        }
        if (!dp) {
          kp += reach[j];
          ivec2 q = p + along * kp;
          ep = L(q) + L(q + across) - pair;
          dp = 2 * abs(ep) >= grad || at + kp >= to;
        }
      }
      bool good = kn < kp ? (en < 0) != below : (ep < 0) != below;
      int off = max(good ? 128 - min(kn, kp) * 256 / (kn + kp) : 0, sub);
      uvec3 a = uvec3(o.rgb * 255.0 + 0.5), b = uvec3(texelFetch(scene, held(p + across), 0).rgb * 255.0 + 0.5);
      o.rgb = vec3((a * uint(256 - off) + b * uint(off)) >> 8) / 255.0;
    }`;
  /* the tilt-shift: half_job; then tilt_job's box down, and across; then over the picture */
  const TILT = `uniform ivec4 lens;                        /* struct tilted's top, bottom, fall and most */
    int radius(int at) {
      int d = at < lens.x ? lens.x - at : at > lens.y ? at - lens.y : 0;
      return d == 0 ? 0 : d >= lens.z ? lens.w : int(float(lens.w) * float(d) / float(lens.z));
    }
    int box(int y) { return (radius(y * 512 + 256) + 255) >> 8; }
    `;
  const HALF_F = `${HEAD}
    uniform sampler2D scene;
    out uvec4 o;
    uvec3 c(ivec2 p) { return uvec3(texelFetch(scene, min(p, textureSize(scene, 0) - 1), 0).rgb * 255.0 + 0.5); }
    void main() { ivec2 p = ivec2(gl_FragCoord.xy) * 2; o = uvec4(c(p) + c(p + ivec2(1, 0)) + c(p + ivec2(0, 1)) + c(p + 1), 1); }`;
  const DOWN_F = `${HEAD}${TILT}
    uniform usampler2D half4;
    out uvec4 o;
    void main() {
      ivec2 p = ivec2(gl_FragCoord.xy);
      int r = box(p.y), h = textureSize(half4, 0).y;
      o = uvec4(0);
      for (int y = max(p.y - r, 0); y <= min(p.y + r, h - 1); y++) o.rgb += texelFetch(half4, ivec2(p.x, y), 0).rgb;
    }`;
  const ALONG_F = `${HEAD}${TILT}
    uniform usampler2D columns;
    out uvec4 o;
    void main() {
      ivec2 p = ivec2(gl_FragCoord.xy), size = textureSize(columns, 0);
      int r = box(p.y);
      uint n = uint(4 * (min(p.y + r + 1, size.y) - max(p.y - r, 0)) * (2 * r + 1));
      uvec3 s = uvec3(n / 2u);
      for (int x = p.x - r; x <= p.x + r; x++) s += texelFetch(columns, ivec2(clamp(x, 0, size.x - 1), p.y), 0).rgb;
      o = uvec4(s / n, 1);
    }`;
  const TILT_F = `${HEAD}${TILT}
    uniform sampler2D scene; uniform usampler2D blurred;
    out vec4 o;
    void main() {
      ivec2 p = ivec2(gl_FragCoord.xy), m = textureSize(blurred, 0) - 1, k = p >> 1, f = clamp(k + (p & 1) * 2 - 1, ivec2(0), m);
      o = texelFetch(scene, p, 0);
      int by = min(radius(p.y * 256 + 128), 256);
      if (by == 0) return;
      uvec3 c = (9u * texelFetch(blurred, k, 0).rgb + 3u * (texelFetch(blurred, ivec2(f.x, k.y), 0).rgb + texelFetch(blurred, ivec2(k.x, f.y), 0).rgb)
                 + texelFetch(blurred, f, 0).rgb + 8u) >> 4;
      o.rgb = vec3((uvec3(o.rgb * 255.0 + 0.5) * uint(256 - by) + c * uint(by)) >> 8) / 255.0;
    }`;
  /* the last picture shown, over this one (list.h's struct fr_fade); with KEEP, the next one's last */
  const FADE_F = `${HEAD}
    uniform sampler2D scene; uniform usampler2D last;
    uniform ivec4 how, line;                       /* keep, way, edge, line; its three colours */
#ifdef KEEP
    out uint o;
#else
    out vec4 o;
#endif
    void main() {
      ivec2 p = ivec2(gl_FragCoord.xy), size = textureSize(scene, 0), small = textureSize(last, 0);
#ifdef KEEP
      p = ivec2(uint(p.x) * (uint(size.x << 16) / uint(small.x)) >> 16, (p.y * size.y + small.y - 1) / small.y);
#else
      p.y = size.y - 1 - p.y;                      /* the canvas's first row is its last */
#endif
      uvec3 c = uvec3(texelFetch(scene, p, 0).rgb * 255.0 + 0.5);
      uint step = uint(small.x << 16) / uint(size.x), x = uint(p.x) * step;
      if (how.y != 0) {
        int d = size.y / 2 - p.y, at = how.z + (d < 0 ? -(-d / 3) : d / 3), u = how.y > 0 ? p.x : size.x - 1 - p.x;
        if (u >= max(at, 0)) {
          d = u - at;
          uint w = d < how.w ? uint(line.x) : d < 4 * how.w ? uint(line.y) : d < 6 * how.w ? uint(line.z)
                 : texelFetch(last, ivec2((x + step - 1u) >> 16, p.y * small.y / size.y), 0).r;
          c = uvec3(w >> 16, w >> 8, w) & 255u;
        }
      } else if (how.x != 0) {
        uint w = texelFetch(last, ivec2(x >> 16, p.y * small.y / size.y), 0).r, k = uint(how.x);
        c = (c * (256u - k) + (uvec3(w >> 16, w >> 8, w) & 255u) * k) >> 8;
      }
#ifdef KEEP
      o = c.r << 16 | c.g << 8 | c.b;
#else
      o = vec4(vec3(c) / 255.0, 1);
#endif
    }`;
  /* the glow's cells, warm and cool (pass.h's fr_glow): gathered, then blurred twice */
  const GATHER_F = `${HEAD}
    uniform usampler2D scene; uniform uvec4 k;     /* over, warm_under, warm, cool */
    out uvec2 o;
    void main() {
      o = uvec2(0);
      for (int i = 0; i < 64; i++) {
        ivec2 p = ivec2(gl_FragCoord.xy) * 8 + ivec2(i & 7, i >> 3);
        if (any(greaterThanEqual(p, textureSize(scene, 0)))) continue;
        uvec3 c = texelFetch(scene, p, 0).rgb;
        if (c.g > k.x) o += c.b < k.y ? uvec2(k.z, 0) : uvec2(0, k.w);
      }
    }`;
  const BLUR_F = `${HEAD}
    uniform usampler2D cells; uniform ivec2 lastCell;
    out uvec2 o;
    void main() {
      ivec2 p = ivec2(gl_FragCoord.xy), m = lastCell;
      uvec2 n = uvec2(0);
      for (int y = -1; y <= 1; y++) for (int x = -1; x <= 1; x++)
        n += uint((2 - abs(x)) * (2 - abs(y))) * texelFetch(cells, clamp(p + ivec2(x, y), ivec2(0), m), 0).rg;
      o = n >> 4;
    }`;
  /* FR_OP_PAINT: a game's pass, its GLSL after this (pass.h's fr_paint says what it has) */
  const OWN_F = `${HEAD}
    uniform usampler2D words, texels, shares, dusks, faces; uniform sampler2D depths; uniform highp isampler2D given;
    uniform ivec2 size;
#ifdef SIZED
    uniform sampler2D scene; uniform uint hard; uniform uvec2 tones;   /* list.h's flat and tones */
    out vec4 o;
    uvec3 seen(ivec2 p) { return uvec3(texelFetch(scene, p, 0).rgb * 255.0 + 0.5); }
    void put(uvec3 c) { o = vec4(vec3(c) / 255.0, 1); }
#else
    uniform usampler2D scene;
    out uvec4 o;
    uvec3 seen(ivec2 p) { return texelFetch(scene, p, 0).rgb; }
    void put(uvec3 c) { o = uvec4(c, 255); }
#endif
    float depth(ivec2 p) { return texelFetch(depths, p, 0).r * ZONE; }
    uint word(ivec2 p) { return texelFetch(depths, p, 0).r > 0.0 ? texelFetch(words, p, 0).r : 0u; }
    uint texel(ivec2 p) { return texelFetch(depths, p, 0).r > 0.0 ? texelFetch(texels, p, 0).r : 0u; }
    uint face(ivec2 p) { return texelFetch(depths, p, 0).r > 0.0 ? texelFetch(faces, p, 0).r : 0u; }
    uint level(ivec2 p) {                          /* shadow.c's sh_dark: the light's share off it */
      uint w = word(p), l = w >> 8 & 255u, s = texelFetch(shares, p, 0).r;
      s = s == 254u ? 64u : s;
#ifdef SIZED
      uint n = tones[w >> 3 & 1u] >> 4u * (w & 7u) & 15u;
      if (hard != 0u && n > 1u) n = 255u / (n - 1u), s = max((s + n / 2u) / n, 1u) * n;
#endif
      return texelFetch(dusks, p, 0).r != 0u ? l - min(l, s) : l;
    }
    int data(int i) { return texelFetch(given, ivec2(i & ${STORE - 1}, i / ${STORE}), 0).r; }
    float real(int i) { return float(data(i)); }
    vec3 real3(int i) { return vec3(data(i), data(i + 1), data(i + 2)); }
    uvec3 rgb(uint c) { return uvec3(c >> 16, c >> 8, c) & 255u; }
    uvec3 blend(uvec3 c, uint to, int k) { return (c * uint(256 - k) + rgb(to) * uint(k)) >> 8; }
    uvec3 own(ivec2 p, uvec3 c);
    void main() { ivec2 p = ivec2(gl_FragCoord.xy); put(own(p, seen(p))); }
    `;
  const SHOW_F = `${HEAD}${OPS}
    uniform usampler2D cells, laid;
    uniform sampler2D depth; uniform float f;      /* VW_F */
#ifdef SIZED
    uniform sampler2D scene; uniform bool up;      /* up: onto the canvas, not for what comes after */
    uvec3 seen(ivec2 p) { return uvec3(texelFetch(scene, p, 0).rgb * 255.0 + 0.5); }
#else
    uniform usampler2D scene;
    uniform sampler2D held; uniform ivec4 last;    /* fr_held's picture; its zoom, up and keep; whether it is asked: 1 over all, 2 under what the game laid, 3 black there */
    const bool up = true;
    uvec3 seen(ivec2 p) { return texelFetch(scene, p, 0).rgb; }
#endif
    /* FR_OP_GRADE: pass.c's graded(), its quotients cut toward 0 as C's are */
    int dv(int a, int b) { int q = abs(a) / max(abs(b), 1); return (a < 0) != (b < 0) ? -q : q; }
    int lo16(int v) { return v << 16 >> 16; }
    ivec3 rgb3(int v) { return ivec3(v >> 16, v >> 8, v) & 255; }
    uvec3 graded(uvec3 u, ivec2 p, int i) {
      ivec4 v0 = op(i, 1), v1 = op(i, 2), v5 = op(i, 3), v9 = op(i, 4), v13 = op(i, 5);
      ivec3 ch = ivec3(u);
      int l = (ch.r * 77 + ch.g * 150 + ch.b * 29) >> 8;
      ch = clamp(128 + ((l + ((ch - l) * lo16(v0.w) >> 8) - 128) * (v0.w >> 16) >> 8), 0, 255);
      int tint = v1.w >> 16;
      if (tint != 0) {
        int at = clamp(dv((l - (v1.x >> 24 & 255)) * 256, v1.y >> 24 & 255), 0, 256) * clamp(dv((lo16(v1.z) - p.y) * 256, v1.z >> 16), 0, 256) >> 8;
        int f = clamp(dv(p.y * 256, lo16(v1.w)), 0, 256);
        ivec3 top = rgb3(v1.x), t = top + ((rgb3(v1.y) - top) * f >> 8);
        ch -= (ch - (ch * t >> 8)) * at * tint >> 11;
      }
      int most = v9.x >> 16;
      if (most != 0) {
        int dx = dv((p.x - lo16(v5.y)) * 256, lo16(v5.z)), dy = dv((p.y - (v5.y >> 16)) * 256, v5.z >> 16);
        int d = (dx * dx + (dy * dy * lo16(v5.w) >> 8)) >> 8;
        int e = clamp(dv((d - (v5.w >> 16)) * most, lo16(v9.x)), 0, most);
        ch += (rgb3(v5.x) - ch) * e >> 8;
      }
      int wmost = v9.w >> 16;
      if (wmost != 0) {
        int dx = p.x - lo16(v9.z), dy = p.y - (v9.z >> 16);
        int w = clamp(wmost - dv(dx * dx + dy * dy * lo16(v9.w), v13.x), 0, wmost);
        ch += w * rgb3(v9.y) / max(v5.x >> 24 & 255, 1);
      }
      return uvec3(clamp(ch, 0, 255));
    }
#ifndef SIZED
    uniform usampler2D below;                      /* the game's own pixels laid before fr_sea, under it */
    /* FR_OP_SEA: pass.c's fr_sea, in floats where its depths and rays are, whole where its waves and glints are */
    int fxsin(int a) {                             /* fix.c's fx_sin */
      int t = (a & 0xffff) >> 4, u = t & 2047;
      float q = float(u) * float(2048 - u);
      int s = int(floor(q * 262144.0 / (20971520.0 - 4.0 * q)));
      return t < 2048 ? s : -s;
    }
    uint fxhash(uint x, uint y) {                  /* fix.c's fx_hash */
      uint h = x * 0x9e3779b1u ^ y * 0x85ebca77u;
      h = (h ^ h >> 15) * 0x2c1b3c6du;
      h = (h ^ h >> 12) * 0x297a2d39u;
      return h ^ h >> 15;
    }
    uvec3 toward(uvec3 c, ivec3 b, int t) { t = clamp(t, 0, 256); return (c * uint(256 - t) + uvec3(b) * uint(t)) >> 8; }
    uvec3 sea(uvec3 c, ivec2 p, int i) {
      uint g = texelFetch(below, p, 0).r, s = g >> 24;
      c = min((c * (s + (s >> 7)) >> 8) + rgb(g), 255u);
      ivec4 a1 = op(i, 1), a2 = op(i, 2), a3 = op(i, 3), a4 = op(i, 4), a5 = op(i, 5), b1 = op(i + 1, 1), b2 = op(i + 1, 2), b3 = op(i + 1, 3);
      float h = float(a1.w), ahead = float(a2.x), zf = texelFetch(depth, p, 0).r * ZONE, clear = float(a5.x), murk = float(a5.y), a = float(b1.w);
      int tick = a4.w;
      vec3 r0 = vec3(a2.zw, a3.x), dx = vec3(a3.yzw), dy = vec3(a4.xyz);
      float sc = exp2(float(a2.y) - 12.0);         /* VW_FINE + 4 */
      vec3 d = (r0 + dx * float(p.x) + dy * float(p.y)) * sc;
      ivec2 m = ivec2(lo16(a5.z), a5.z >> 16) - p;
      bool on = a5.w > 0 && m.x * m.x + m.y * m.y <= a5.w * a5.w;
      if (h >= 0.0) {
        if (d.y >= 0.0 || zf > 0.0 && h * ahead * zf >= ZK * -d.y) return c;
        vec3 e = (r0 + dx * float(p.x & ~1) + dy * float(p.y)) * sc;   /* each pair of pixels shares the waves */
        if (e.y >= 0.0) e = d;
        float q = floor(-h * 65536.0 / e.y), hit = floor(ahead * q / 65536.0);
        int hx = b3.z + int(floor(e.x * q / 65536.0)), hz = b3.w + int(floor(e.z * q / 65536.0));
        int graze = 256 - clamp(int(-e.y * 256.0 / max(length(e), 1.0)), 0, 256);
        int wv = fxsin((hx >> 4) + (hz >> 5) + tick * 300) + fxsin((hz >> 4) - (hx >> 6) - tick * 230);
        uvec3 col = toward(uvec3(rgb3(b2.y)), rgb3(b2.x), 128 + dv(wv, 256));
        uint glint = fxhash(uint(hx >> 13), uint(hz >> 13) * 31u + uint(tick >> 3));
        if (zf > 0.0 && (hit > 4096000.0 || hit * zf >= ZK)) return c;
        float pix = zf <= 0.0 ? 1638400.0 : (hit + clear) * zf <= ZK && !on ? hit + clear : floor(ZK / zf);
        if (hit >= pix) return c;
        if (zf <= 0.0) return toward(col, rgb3(b2.w), clamp(int(hit / 2048.0), 0, 230) * graze / 256);
        col = toward(col, rgb3(b2.w), graze * graze >> 9);
        if ((glint & 1023u) < 3u) col = toward(col, rgb3(b3.x), 200);
        else if ((glint & 511u) < 6u) col = toward(col, rgb3(b3.y), 150);
        int t = clamp(int((pix - hit) * 256.0 / clear), 0, 256);
        if (pix <= a && on) t /= 3;
        return toward(c, ivec3(toward(col, rgb3(b2.z), t * 3 / 4)), 110 + t * 145 / 256);
      }
      float nh = -h, pix = zf <= 0.0 ? 1638400.0 : murk * zf <= ZK && !on ? murk : floor(ZK / zf), w = pix;
      if (d.y > 0.0 && nh * ahead < murk * d.y && nh * ahead < w * d.y) w = min(w, floor(nh * ahead / d.y));
      int t = clamp(int(w * 256.0 / murk), 0, 256);
      if (pix <= a && on) t = t * 2 / 3;
      return toward(c, ivec3(toward(uvec3(rgb3(b2.y)), rgb3(b2.z), t)), 40 + (t * t >> 8) * 216 / 256);
    }
#endif
    out vec4 o;
    void main() {
      ivec2 p = ivec2(gl_FragCoord.xy);
      if (up) p.y = textureSize(scene, 0).y - 1 - p.y;   /* the canvas's first row is its last */
      uvec3 c = seen(p);
      for (int i = from; i < to; i++) {
        ivec4 a = op(i, 0);
        if (!within(i, a, p)) continue;
        ivec4 b = op(i, 1), v1 = op(i, 2), v5 = op(i, 3);
        if (a.x == 2) {                            /* FR_OP_DIM */
          if (!(c.g >= uint(v1.x) && c.b < uint(v1.z) && c.r < uint(v1.y))) c = c * uint(b.w) >> 8;
        } else if (a.x == 3) {                     /* FR_OP_TOWARD */
          ivec3 by = ivec3(v1.zw, v5.x), way = (ivec3(b.w, v1.xy) - ivec3(c)) * by;
          c = uvec3(ivec3(c) + sign(way) * (abs(way) / v5.y));
        } else if (a.x == 10) {                    /* FR_OP_GRADE: pass.c's fr_grade */
          c = graded(c, p, i);
#ifndef SIZED
        } else if (a.x == 11) {                    /* FR_OP_SEA: pass.c's fr_sea, its FR_OP_SEA_MORE after it */
          c = sea(c, p, i);
#endif
        } else if (a.x == 32) {                    /* FR_OP_LIGHT: pass.c's fr_light */
          if (texelFetch(depth, p, 0).r <= 0.0) {
            uint last = uint(textureSize(scene, 0).y - 1), y = uint(p.y);
            c = (rgb(uint(v1.w)) * (last - y) + rgb(uint(v5.x)) * y) / last;
            continue;
          }
          ivec2 q = p & ~1;
          ivec3 g = v1.xyz;
          float z = texelFetch(depth, q, 0).r * ZONE;
          if (z > 0.0) {
            float deep = floor(ZK / z);
            vec3 at3 = vec3(trunc(vec2(2 * q.x + 2 - textureSize(scene, 0).x, textureSize(scene, 0).y - 2 - 2 * q.y) * deep / (2.0 * f)), deep);
            for (int k = 0; k < b.w; k++) {
              ivec4 l = op(i + 1 + k / 2, 2 + 2 * (k & 1));
              vec3 d = at3 - vec3(l.xyz);
              float far = dot(d, d), rr = float(l.w) * float(l.w);
              if (far >= rr) continue;
              int by = 256 - int(far * 256.0 / rr);
              g += op(i + 1 + k / 2, 3 + 2 * (k & 1)).xyz * (by * by >> 8) >> 8;
            }
          }
          c = min(c * uvec3(g) >> 8, 255u);
#ifdef SIZED
        } else if (a.x == 9) {                     /* FR_OP_BEND: the first of them, or it is of the picture before it */
          int r = v1.y, wide = v1.z, dy = p.y - v1.x, rr = r * r - dy * dy, dx = abs(p.x - b.w);
          if (rr <= 0) continue;
          int edge = int(sqrt(float(rr)) + 0.0001), inner = rr - wide * (2 * r - wide), start = inner > 0 ? int(sqrt(float(inner)) + 0.0001) : 0;
          if (dx < start || dx >= edge) continue;
          int to = p.x + (p.x < b.w ? -1 : 1) * clamp((dx - start) * (edge - dx) / (1 + (edge - start) * 2), 0, wide / 6);
          if (to < 0 || to >= textureSize(scene, 0).x) continue;
          if (max(texelFetch(depth, p, 0).r, texelFetch(depth, ivec2(to, p.y), 0).r) * ZONE < float(v1.w)) c = seen(ivec2(to, p.y));
#endif
        } else {                                   /* FR_OP_GLOW: between the cells' middles */
          ivec2 m = max(textureSize(scene, 0) / 8 - 1, ivec2(0)), q = max(p - 4, ivec2(0)), l = q / 8, h = min(l + 1, m);
          uvec2 f = uvec2(q & 7);
          uvec2 g = (texelFetch(cells, l, 0).rg * (8u - f.x) + texelFetch(cells, ivec2(h.x, l.y), 0).rg * f.x) * (8u - f.y)
                 + (texelFetch(cells, ivec2(l.x, h.y), 0).rg * (8u - f.x) + texelFetch(cells, h, 0).rg * f.x) * f.y;
          c = min(c + g.x / 64u / uvec3(v1.w, v5.xy) + g.y / 64u / uvec3(v5.zw, op(i, 4).x), 255u);
        }
      }
#ifndef SIZED
      if (last.w == 3) c = uvec3(0);
      if (last.w == 2) c = uvec3(texelFetch(held, ivec2(p.x, textureSize(scene, 0).y - 1 - p.y), 0).rgb * 255.0 + 0.5);   /* fr_under */
#endif
      uint g = texelFetch(laid, p, 0).r, t = g >> 24;
      c = min((c * (t + (t >> 7)) >> 8) + rgb(g), 255u);
#ifndef SIZED
      if (last.w == 1) {                           /* FR_OP_HELD, its rows the canvas's */
        ivec2 m = textureSize(scene, 0), q = m / 2 + ((p - m / 2) * last.x >> 16);
        c = ((c * uint(last.y) >> 8) * uint(256 - last.z) + uvec3(texelFetch(held, ivec2(q.x, m.y - 1 - q.y), 0).rgb * 255.0 + 0.5) * uint(last.z)) >> 8;
      }
#endif
      o = vec4(c, 255) / 255.0;
    }`;

  function program(vs, fs, units, defines = "") {
    const p = gl.createProgram();
    [vs, fs] = [vs, fs].map(s => s.replace("/*DEFINES*/", defines.replace(/\w+/g, "#define $& 1\n")));
    for (const [type, src] of [[gl.VERTEX_SHADER, vs], [gl.FRAGMENT_SHADER, fs]]) {
      const s = gl.createShader(type);
      gl.shaderSource(s, src);
      gl.compileShader(s);
      gl.attachShader(p, s);
    }
    gl.linkProgram(p);
    if (!gl.getProgramParameter(p, gl.LINK_STATUS))
      throw new Error("web/gpu.js: " + gl.getAttachedShaders(p).map(s => gl.getShaderInfoLog(s)).join("") + gl.getProgramInfoLog(p));
    gl.useProgram(p);
    units.forEach((n, i) => gl.uniform1i(gl.getUniformLocation(p, n), i));
    const at = {};
    for (let i = gl.getProgramParameter(p, gl.ACTIVE_UNIFORMS); i--;) { const n = gl.getActiveUniform(p, i).name; at[n] = gl.getUniformLocation(p, n); }
    return { p, at };
  }
  function texture(format, w, h) {
    const t = gl.createTexture();
    gl.bindTexture(gl.TEXTURE_2D, t);
    gl.texStorage2D(gl.TEXTURE_2D, 1, format, w, h);
    for (const k of [gl.TEXTURE_MIN_FILTER, gl.TEXTURE_MAG_FILTER]) gl.texParameteri(gl.TEXTURE_2D, k, gl.NEAREST);
    for (const k of [gl.TEXTURE_WRAP_S, gl.TEXTURE_WRAP_T]) gl.texParameteri(gl.TEXTURE_2D, k, gl.CLAMP_TO_EDGE);
    return t;
  }
  function use(prog, textures) {
    gl.useProgram(prog.p);
    textures.forEach((t, i) => { gl.activeTexture(gl.TEXTURE0 + i); gl.bindTexture(gl.TEXTURE_2D, t); });
    gl.activeTexture(gl.TEXTURE0);
  }
  /* a w by h picture of the module's words, at p in its memory */
  function words(t, w, h, p) {
    gl.bindTexture(gl.TEXTURE_2D, t);
    gl.texSubImage2D(gl.TEXTURE_2D, 0, 0, 0, w, h, gl.RED_INTEGER, gl.UNSIGNED_INT, u32, p >> 2);
  }

  /* ---- the stores: every image's bytes in one, its colours and its smaller copies in the other ---- */
  const most = Math.min(16384, gl.getParameter(gl.MAX_TEXTURE_SIZE));
  function store(bytes, rows) {
    const t = texture(bytes ? gl.R8UI : gl.R32UI, STORE, rows);
    return { t, rows, top: 0,
      take(n, whole) { if (whole) this.top = Math.ceil(this.top / STORE) * STORE; const a = this.top; this.top += n; return this.top <= STORE * rows ? a : -1; },
      put(a, p, n) {                               /* n of them at p, to a: what is left of a row, the whole ones, the rest */
        const view = bytes ? u8 : u32, type = bytes ? gl.UNSIGNED_BYTE : gl.UNSIGNED_INT;
        if (!bytes) p >>= 2;
        gl.bindTexture(gl.TEXTURE_2D, t);
        while (n > 0) {
          const x = a % STORE, w = Math.min(n, STORE - x), h = w === STORE ? Math.floor(n / STORE) : 1;
          gl.texSubImage2D(gl.TEXTURE_2D, 0, x, Math.floor(a / STORE), w, h, gl.RED_INTEGER, type, view, p);
          a += w * h, p += w * h, n -= w * h;
        }
      } };
  }
  const TILES = 9 * 21846;                         /* TX_TILES of TX_BYTES (render/tex.h) */
  const LIMG = 5;                                  /* struct fr_limg's words: px, pal, mip, {wlog, hlog, cutoff, mips}, changed */
  const held = new Map();                          /* by px, pal, mip and shape: its place in each store, and the change it was copied at */
  const table = new Uint32Array(4 * 1024);
  function fresh(byteRows, wordRows) {
    if (R.bytes) gl.deleteTexture(R.bytes.t), gl.deleteTexture(R.words.t);
    R.bytes = store(true, byteRows), R.words = store(false, wordRows);
    held.clear();
    R.made = [0, 0, 0];
  }
  function image(p, i) {
    const px = u32[p], pal = u32[p + 1], mip = u32[p + 2], shape = u32[p + 3], changed = u32[p + 4];
    const k = px + ":" + pal + ":" + mip + ":" + shape;
    let e = held.get(k);
    if (!e || e.changed !== changed) {
      const wl = shape & 255, hl = shape >> 8 & 255, mips = shape >>> 24, n = 1 << wl + hl;
      let m = 0;
      for (let l = 1; l <= mips; l++) m += (1 << wl >> l) * (1 << hl >> l);
      if (!e) {
        e = { bytes: R.bytes.take(n, n >= STORE), pal: R.words.take(256), mip: R.words.take(m), changed };
        if (e.bytes < 0 || e.pal < 0 || e.mip < 0) return false;
        held.set(k, e);
      }
      e.changed = changed;
      R.bytes.put(e.bytes, px, n);
      R.words.put(e.pal, pal, Math.min(256, u32.length - (pal >> 2)));
      if (m) R.words.put(e.mip, mip, m);
    }
    table.set([e.bytes, e.mip, e.pal, shape], 4 * i);
    return true;
  }
  /* every image the frame names, in its store; a store that is full is made
     twice as large, with only this frame's in it */
  function images(p, n) {
    for (;;) {
      let i = 0;
      while (i < n && image((p >> 2) + LIMG * i, i)) i++;
      if (i === n) break;
      const b = R.bytes.rows, w = R.words.rows, full = R.bytes.top > b * STORE;
      if (held.size <= i && (full ? b : w) >= most) return false;   /* they do not fit this GPU */
      fresh(full ? Math.min(most, 2 * b) : b, full ? w : Math.min(most, 2 * w));
    }
    gl.bindTexture(gl.TEXTURE_2D, R.table);
    if (n) gl.texSubImage2D(gl.TEXTURE_2D, 0, 0, 0, n, 1, gl.RGBA_INTEGER, gl.UNSIGNED_INT, table);
    return true;
  }

  /* tex.h's tiles, in the bytes' store: where they are, or -1 with no room */
  function tiles(p, made) {
    if (!p) return 0;
    let e = held.get("tiles");
    if (!e) {
      e = { at: R.bytes.take(TILES, true), made: -1 };
      if (e.at < 0) return -1;
      held.set("tiles", e);
    }
    if (e.made !== made) e.made = made, R.bytes.put(e.at, p, TILES);
    return e.at;
  }

  /* ---- what the context holds ---- */
  function make() {
    R = { w: 0, h: 0, poly: program(POLY_V, POLY_F, ["bytes", "words", "images", "under"]),
      finish: program(QUAD, FINISH_F, ["drawn", "texels", "sky", "lut", "words", "depth", "ops", "rows", "cols", "shares", "dusks"]),
      gather: program(QUAD, GATHER_F, ["scene"]), blur: program(QUAD, BLUR_F, ["cells"]), show: program(QUAD, SHOW_F, ["scene", "cells", "laid", "ops", "depth", "held", "below"]),
      clear: program(QUAD, CLEAR_F, []), ops: texture(gl.RGBA32I, 6, 256),
      sun: program(QUAD, SUN_F, ["shares", "words", "depth", "grids"]), cast: program(CAST_V, CAST_F, ["shares", "words", "depth", "ops", "cells"]),
      shade: program(POLY_V, SHADE_F, ["shares", "words", "depth", "images"]), cells: null, cellRows: 0, owns: new Map(), given: null, givenRows: 0, grids: null, made: [0, 0, 0], opRows: 256, last: [],
      table: texture(gl.RGBA32UI, 1024, 1), lut: texture(gl.R32UI, 256, 65), verts: gl.createBuffer(), tris: gl.createBuffer(), vao: gl.createVertexArray(),
      none: gl.createVertexArray() };
    gl.pixelStorei(gl.UNPACK_ALIGNMENT, 1);
    fresh(1024, 256);
  }
  /* a corner's `stride` bytes (struct fr_lv), with what its list has */
  function corners(stride, has) {
    if (R.stride === stride && R.has === has) return;
    R.stride = stride, R.has = has;
    gl.bindVertexArray(R.vao);
    gl.bindBuffer(gl.ARRAY_BUFFER, R.verts);
    gl.bindBuffer(gl.ELEMENT_ARRAY_BUFFER, R.tris);
    for (let i = 0; i < 4; i++) gl.enableVertexAttribArray(i);
    gl.vertexAttribPointer(0, 3, gl.INT, false, stride, 0);
    gl.vertexAttribIPointer(1, 1, gl.UNSIGNED_INT, stride, 12);
    gl.vertexAttribPointer(2, 2, gl.INT, false, stride, 16);
    gl.vertexAttribIPointer(3, 1, gl.UNSIGNED_INT, stride, 24);
    let at = 28;
    for (const [bit, i, n] of [[1, 4, 2], [2, 5, 1], [8, 8, 1]]) {
      if (!(has & bit)) continue;
      gl.enableVertexAttribArray(i);
      gl.vertexAttribIPointer(i, n, gl.UNSIGNED_INT, stride, at);
      at += 4 * n;
    }
    if (has & 4) {                                /* FR_HAS_DEPTH */
      gl.enableVertexAttribArray(6), gl.enableVertexAttribArray(7);
      gl.vertexAttribIPointer(6, 3, gl.UNSIGNED_INT, stride, at);
      gl.vertexAttribIPointer(7, 4, gl.UNSIGNED_SHORT, stride, at + 12);
    } else {                                      /* a list from before FR_HAS_DEPTH */
      gl.disableVertexAttribArray(6), gl.disableVertexAttribArray(7);
      gl.vertexAttribI4ui(6, 0, 0, 0, 0), gl.vertexAttribI4ui(7, 0, 0, 0, 0);
    }
  }
  /* the programs a sized picture's finish takes, and its corners', made when there is one: from then on the list is always one */
  function sized(tint) {
    if (R.sized) return;
    const more = "SIZED" + (tint ? " TINT" : ""), on = ["shares", "words", "depth"];
    R.sized = { blend: program(CAST_V, BLEND_F, ["words", "depth", "ops", "pixels", "masks", "past"], "SIZED"),
      paint: program(CAST_V, BLEND_F, ["words", "depth", "ops", "pixels", "masks", "past"], "SIZED PAINT"),
      past: program(QUAD, PAST_F, ["words", "depth"]), near: program(QUAD, NEAR_F, []), tone: program(QUAD, TONE_F, ["scene"]),
      edges: program(QUAD, EDGES_F, ["scene"]), half: program(QUAD, HALF_F, ["scene"]), down: program(QUAD, DOWN_F, ["half4"]),
      along: program(QUAD, ALONG_F, ["columns"]), tilt: program(QUAD, TILT_F, ["scene", "blurred"]),
      fade: program(QUAD, FADE_F, ["scene", "last"]), keep: program(QUAD, FADE_F, ["scene", "last"], "KEEP") };
    R.poly = program(POLY_V, POLY_F, ["bytes", "words", "images", "under"], more);
    R.cast = program(CAST_V, CAST_F, [...on, "ops", "cells", "past"], "SIZED"), R.shade = program(POLY_V, SHADE_F, [...on, "images", "past"], "SIZED");
    R.finish = program(QUAD, FINISH_F, ["drawn", "texels", "sky", "lut", "words", "depth", "ops", "rows", "cols", "shares", "dusks", "painted"], "SIZED");
    R.show = program(QUAD, SHOW_F, ["scene", "cells", "laid", "ops", "depth"], "SIZED");
    R.w = 0;                                       /* its pictures are others */
  }
  function frameOf(...colours) {                   /* a framebuffer of these textures */
    const f = gl.createFramebuffer();
    gl.bindFramebuffer(gl.FRAMEBUFFER, f);
    colours.forEach((t, i) => gl.framebufferTexture2D(gl.FRAMEBUFFER, gl.COLOR_ATTACHMENT0 + i, gl.TEXTURE_2D, t, 0));
    gl.drawBuffers(colours.map((_, i) => gl.COLOR_ATTACHMENT0 + i));
    return f;
  }
  function size(w, h) {
    if (R.w === w && R.h === h) return;
    for (const t of R.pictures || []) gl.deleteTexture(t);
    for (const f of R.frames || []) gl.deleteFramebuffer(f);
    canvas.width = R.w = w, canvas.height = R.h = h;
    /* a sized picture has no glow, a sky of its own making is its corners (frame.h's fr_sky), and what it lays on a face is seldom: of those it has one texel until then */
    const S = !!R.sized, cw = S ? 1 : (w + 7) >> 3, ch = S ? 1 : (h + 7) >> 3, ow = S ? 1 : w, oh = S ? 1 : h, skyW = S ? (w + 15 >> 4) + 1 : w, skyH = S ? (h + 15 >> 4) + 1 : h, half = [S ? w + 1 >> 1 : 1, S ? h + 1 >> 1 : 1];
    const t = R.pictures = [[gl.R32UI, w, h], [gl.R32UI, w, h], [gl.DEPTH32F_STENCIL8, w, h], [gl.R32UI, skyW, skyH], [gl.R32UI, w, h],
      [S ? gl.RGBA8 : gl.RGBA8UI, w, h], [gl.RG16UI, cw, ch], [gl.RG16UI, cw, ch], [gl.RG32UI, h, 1], [gl.RG32UI, w, 1], [gl.DEPTH32F_STENCIL8, ow, oh],
      [gl.R8UI, w, h], [gl.R8UI, w, h], [gl.RGB8, ow, oh], [gl.R32UI, R.has & 8 ? w : 1, R.has & 8 ? h : 1]].map(a => texture(...a));
    [R.drawn, R.texel, R.depth, R.sky, R.laid, R.scene, R.warm, R.warm2, R.rows, R.cols, R.under, R.share, R.dusk, R.held, R.face] = t;
    R.holds = 0;                                   /* the number of the picture in held (pass.c's fr_hold), or none */
    const drawn = [R.drawn, R.texel, R.share, ...R.has & 8 ? [R.face] : []];
    ALL = drawn.map((_, i) => gl.COLOR_ATTACHMENT0 + i);
    R.frames = [frameOf(...drawn), frameOf(R.scene), frameOf(R.warm), frameOf(R.warm2), frameOf(), frameOf(R.dusk)];
    for (const [f, t] of [[R.frames[4], R.under], [R.frames[0], R.depth]]) depthOf(f, t);
    R.more = {}, R.half = half, R.laidHeld = null;
  }
  function depthOf(f, t, at = gl.DEPTH_STENCIL_ATTACHMENT) {
    gl.bindFramebuffer(gl.FRAMEBUFFER, f);
    gl.framebufferTexture2D(gl.FRAMEBUFFER, at, gl.TEXTURE_2D, t, 0);
  }
  /* a picture only some frames need, made at the first that does: { t, f }, its texture and its framebuffer */
  function extra(name, format, w = R.w, h = R.h) {
    if (R.more[name]) return R.more[name];
    const t = texture(format, w, h), f = format === gl.DEPTH_COMPONENT32F ? frameOf() : frameOf(t);
    if (format === gl.DEPTH_COMPONENT32F) depthOf(f, t, gl.DEPTH_ATTACHMENT);
    R.pictures.push(t), R.frames.push(f);
    return R.more[name] = { t, f };
  }

  /* one pass over a whole picture, w by h, into frame f (null: the canvas) */
  function pass(f, w, h, prog, textures) {
    gl.bindFramebuffer(gl.FRAMEBUFFER, f);
    gl.viewport(0, 0, w, h);
    gl.bindVertexArray(R.none);
    use(prog, textures);
    return { go: () => gl.drawArrays(gl.TRIANGLES, 0, 3) };
  }

  /* the triangles, in order, with the holes cut where the list says (pass.h's fr_open), and those that lie on what is drawn (draw.h's dr_lay) */
  let ALL = [];
  const shades = [];
  const some = (a, b) => b > a && gl.drawElements(gl.TRIANGLES, b - a, gl.UNSIGNED_INT, 4 * a);
  let before = 0;                                  /* the last FR_CUT_NEAR's segment, or 0 */
  function triangles(ntri, cut, ncut) {
    shades.length = before = 0;
    let at = 0, shade = false, seg = 0;
    for (let i = 0; i < ncut; i++) {
      const to = u32[cut + 4 * i], kind = u32[cut + 4 * i + 1];
      if (shade) shades.push(at, to, seg);         /* for after */
      else some(at, to);
      at = to, shade = kind === 5, seg = u32[cut + 4 * i + 3];
      if (shade) continue;                         /* FR_CUT_SHADE */
      if (kind === 0) {                            /* FR_CUT_HOLE: marked where it shows, not drawn */
        gl.enable(gl.STENCIL_TEST);
        gl.stencilFunc(gl.ALWAYS, 1, 1);
        gl.stencilOp(gl.KEEP, gl.KEEP, gl.REPLACE);
        gl.colorMask(false, false, false, false), gl.depthMask(false);
      } else if (kind === 1) {                     /* FR_CUT_IN: nothing is drawn there yet */
        gl.stencilFunc(gl.EQUAL, 1, 1);
        gl.stencilOp(gl.KEEP, gl.KEEP, gl.KEEP);
        gl.depthMask(true), gl.depthFunc(gl.ALWAYS);
        use(R.clear, []);
        gl.bindVertexArray(R.none);
        gl.drawArrays(gl.TRIANGLES, 0, 3);
        gl.colorMask(true, true, true, true), gl.depthFunc(gl.GREATER);
        use(R.poly, [R.bytes.t, R.words.t, R.table, R.under]);
        gl.bindVertexArray(R.vao);
      } else if (kind === 6) {                     /* FR_CUT_NEAR: past takes the depths as they are, then each is brought to z */
        const past = extra("past", gl.DEPTH_COMPONENT32F), p = pass(past.f, R.w, R.h, R.sized.past, [R.drawn, R.depth]);
        gl.uniform1ui(R.sized.past.at.from, before);
        gl.depthFunc(gl.ALWAYS);
        p.go();
        before = seg;
        gl.bindFramebuffer(gl.FRAMEBUFFER, R.frames[0]);
        use(R.sized.near, []);
        gl.uniform1f(R.sized.near.at.z, u32[cut + 4 * i + 2]);
        gl.colorMask(false, false, false, false), gl.depthFunc(gl.LESS);
        gl.drawArrays(gl.TRIANGLES, 0, 3);
        gl.colorMask(true, true, true, true), gl.depthFunc(gl.GREATER);
        use(R.poly, [R.bytes.t, R.words.t, R.table, R.under]);
        gl.bindVertexArray(R.vao);
      } else if (kind === 3) {                     /* FR_CUT_LAY: on the depth as it is now, their word alone */
        if (R.sized && !R.more.under) {
          R.under = extra("under", gl.DEPTH32F_STENCIL8).t, depthOf(R.frames[4], R.under);
          gl.bindFramebuffer(gl.FRAMEBUFFER, R.frames[0]);
          use(R.poly, [R.bytes.t, R.words.t, R.table, R.under]);
        }
        gl.bindFramebuffer(gl.DRAW_FRAMEBUFFER, R.frames[4]);
        gl.blitFramebuffer(0, 0, R.w, R.h, 0, 0, R.w, R.h, gl.DEPTH_BUFFER_BIT, gl.NEAREST);
        gl.bindFramebuffer(gl.DRAW_FRAMEBUFFER, R.frames[0]);
        gl.depthMask(false), gl.depthFunc(gl.ALWAYS);
        gl.drawBuffers([gl.COLOR_ATTACHMENT0, gl.NONE, gl.COLOR_ATTACHMENT2]);
        gl.uniform1f(R.poly.at.slack, 16 + (R.w + R.h) / 2);
      } else if (kind === 4) {                     /* FR_CUT_DRAW */
        gl.depthMask(true), gl.depthFunc(gl.GREATER);
        gl.drawBuffers(ALL);
        gl.uniform1f(R.poly.at.slack, 0);
      } else {                                     /* FR_CUT_OUT */
        gl.disable(gl.STENCIL_TEST);
        gl.clearBufferiv(gl.STENCIL, 0, [0]);
      }
    }
    if (!shade) some(at, ntri);
    gl.drawBuffers(ALL);
    gl.uniform1f(R.poly.at.slack, 0);
    if (shade) shades.push(at, ntri, seg);
    gl.disable(gl.STENCIL_TEST), gl.colorMask(true, true, true, true), gl.depthMask(true);
  }

  /* the shadows, the last that falls on a pixel first: sun is 0 or the place in u32 of nsun struct fr_suns, of the same levels, casts where in the ops they are and how many */
  function shadows(sun, nsun, casts, ncast, cells, ncells, w, h, f) {
    const on = [R.share, R.drawn, R.depth], past = R.sized ? [R.more.past ? R.more.past.t : R.depth] : [];
    if (sun) {
      const made = sun + 9, p = made + 3;          /* 64 words in all */
      if (!R.grids) R.grids = texture(gl.R16I, 640, 9 * 384);
      gl.bindTexture(gl.TEXTURE_2D, R.grids);
      for (let k = 0; k < 3; k++) {
        if (R.made[k] === u32[made + k]) continue;
        R.made[k] = u32[made + k];
        for (let g = 0; g < 3; g++)
          gl.texSubImage2D(gl.TEXTURE_2D, 0, 0, 384 * (3 * k + g), u32[p + 4 * (4 + 3 * k) + 3], 384, gl.RED_INTEGER, gl.SHORT, i16, u32[sun + 3 * k + g] >> 1);
      }
      pass(R.frames[5], w, h, R.sun, [...on, R.grids]);
      for (let i = 0; i < nsun; i++) {
        gl.uniform4iv(R.sun.at["sun[0]"], new Int32Array(mem.buffer, 4 * (p + 64 * i), 52));
        gl.drawArrays(gl.TRIANGLES, 0, 3);
      }
    }
    function laid(i) {                             /* shades' ith triangles */
      pass(R.frames[5], w, h, R.shade, [...on, R.table, ...past]);
      gl.uniform3f(R.shade.at.view, w, h, f);
      if (R.sized) gl.uniform1ui(R.shade.at.before, before);
      gl.bindVertexArray(R.vao);
      some(shades[i], shades[i + 1]);
    }
    let left = shades.length;                      /* a sized picture's wait for the casts after them: what is blended between two shadows asks which came first */
    if (!R.sized) for (let i = 0; i < left; i += 3) laid(i);
    if (ncast) {
      const rows = Math.ceil(ncells / STORE);
      if (rows > R.cellRows) gl.deleteTexture(R.cells), R.cells = texture(gl.R8UI, STORE, R.cellRows = rows + 16);
      gl.bindTexture(gl.TEXTURE_2D, R.cells);
      gl.texSubImage2D(gl.TEXTURE_2D, 0, 0, 0, STORE, rows, gl.RED_INTEGER, gl.UNSIGNED_BYTE, u8, cells);
      const seg = i => opTable[24 * (casts + i) + 1];
      for (let to = ncast; to > 0;) {
        while (R.sized && left && shades[left - 1] > seg(to - 1)) laid(left -= 3);
        let from = R.sized ? to - 1 : 0;
        while (from && !(left && shades[left - 1] > seg(from - 1))) from--;
        pass(R.frames[5], w, h, R.cast, [...on, R.ops, R.cells, ...past]);
        gl.uniform1i(R.cast.at.last, casts + to - 1), gl.uniform1i(R.cast.at.way, 1);
        gl.uniform2f(R.cast.at.size, w, h);
        gl.uniform1f(R.cast.at.f, f);
        if (R.sized) gl.uniform1ui(R.cast.at.before, before);
        gl.drawArraysInstanced(gl.TRIANGLES, 0, 6, to - from);
        to = from;
      }
    }
    while (R.sized && left) laid(left -= 3);
  }
  /* FR_OP_STAMP, FR_OP_MIST, FR_OP_VEIL and FR_OP_TRI, n of them from `from` in the ops, in order into f; or the last of them first */
  function blends(f, prog, from, n, w, h, back) {
    pass(f, w, h, prog, [R.drawn, R.depth, R.ops, R.words.t, R.bytes.t, R.more.past ? R.more.past.t : R.depth]);
    gl.uniform1i(prog.at.last, back ? from + n - 1 : from), gl.uniform1i(prog.at.way, back ? 1 : -1);
    gl.uniform2f(prog.at.size, w, h);
    gl.uniform1ui(prog.at.before, before);
    gl.drawArraysInstanced(gl.TRIANGLES, 0, 6, n);
  }

  /* the passes, the casts' after the finish's others and what blends after those, each laid image's pixels in the store, as they are this frame */
  let opTable = new Int32Array(24 * 256);
  let glow = null;
  let casts = 0, blend = 0;                        /* where each starts */
  let full = null;                                 /* the store a pass's image found no room in */
  const blending = kind => kind >= 6 && kind <= 8 || kind === 13;
  function passes(op, n, finished) {
    if (opTable.length < 24 * n) opTable = new Int32Array(24 * 2 * n);
    if (R.opRows < n) gl.deleteTexture(R.ops), R.ops = texture(gl.RGBA32I, 6, R.opRows = 2 * n);
    let at = 0;
    casts = blend = finished, glow = null;
    for (let i = 0; i < finished; i++) { const k = u32[(op >> 2) + 24 * i]; casts -= k === 5 || blending(k), blend -= blending(k); }
    let c = casts, b = blend;
    const put = new Map();                         /* an image many stamps are of, once */
    for (let i = 0; i < n; i++) {
      const o = (op >> 2) + 24 * i, t = 24 * (i >= finished ? i : u32[o] === 5 ? c++ : blending(u32[o]) ? b++ : at++);
      opTable.set(u32.subarray(o, o + 24), t);
      const kind = opTable[t];
      if (kind === 4) glow = opTable.subarray(t + 7, t + 11);   /* over, warm_under, warm, cool */
      if (kind !== 0 && kind !== 6 && kind !== 7) continue;
      const mask = kind === 7, n2 = mask ? 128 * 128 : opTable[t + 7 + 14] ** 2, k = (mask ? "mask:" : "laid:") + u32[o + 6] + ":" + n2, to = mask ? R.bytes : R.words;
      if (put.has(k)) { opTable[t + 6] = put.get(k); continue; }
      let a = held.get(k);
      if (!a) {
        a = { at: to.take(n2), sum: -1 };
        if (a.at < 0) { full = to; return false; }
        held.set(k, a);
      }
      const all = u32.subarray(u32[o + 6] >> 2, (u32[o + 6] >> 2) + (mask ? n2 / 4 : n2));
      let sum = 0;                                 /* as it was the last time, or not */
      if (kind !== 0) for (let j = 0; j < all.length; j++) sum = Math.imul(sum ^ all[j], 0x01000193) >>> 0;
      if (kind === 0 || sum !== a.sum) to.put(a.at, u32[o + 6], n2), a.sum = sum;
      opTable[t + 6] = a.at;
      put.set(k, a.at);
    }
    if (n) {
      gl.bindTexture(gl.TEXTURE_2D, R.ops);
      gl.texSubImage2D(gl.TEXTURE_2D, 0, 0, 0, 6, n, gl.RGBA_INTEGER, gl.INT, opTable);
    }
    return true;
  }

  /* a game's pass, the op at o in u32: the picture `from` ({ t, f }: its texture and framebuffer) made again by it, and where that is now */
  function own(o, w, h, from, hard, tones) {
    const glsl = u32[o + 6], p = u32[o + 7] >> 2, n = u32[o + 8], rows = Math.ceil(n / STORE);
    const to = from.t === R.scene ? extra("other", R.sized ? gl.RGBA8 : gl.RGBA8UI) : { t: R.scene, f: R.frames[1] };
    let prog = R.owns.get(glsl);
    if (!prog) {
      const text = new TextDecoder().decode(u8.slice(glsl, u8.indexOf(0, glsl)));
      R.owns.set(glsl, prog = program(QUAD, OWN_F + text, ["scene", "words", "texels", "depths", "given", "shares", "dusks", "faces"], R.sized ? "SIZED" : ""));
    }
    if (rows > R.givenRows) gl.deleteTexture(R.given), R.given = texture(gl.R32I, STORE, R.givenRows = rows);
    gl.bindTexture(gl.TEXTURE_2D, R.given);
    const all = new Int32Array(mem.buffer, 4 * p, n), whole = Math.floor(n / STORE), left = n % STORE;
    if (whole) gl.texSubImage2D(gl.TEXTURE_2D, 0, 0, 0, STORE, whole, gl.RED_INTEGER, gl.INT, all);
    if (left) gl.texSubImage2D(gl.TEXTURE_2D, 0, 0, whole, left, 1, gl.RED_INTEGER, gl.INT, all, whole * STORE);
    const made = pass(to.f, w, h, prog, [from.t, R.drawn, R.texel, R.depth, R.given, R.share, R.dusk, R.face]);
    gl.uniform2i(prog.at.size, w, h);
    if (R.sized) gl.uniform1ui(prog.at.hard, hard), gl.uniform2uiv(prog.at.tones, tones);
    made.go();
    return to;
  }

  /* ---- a sized picture, from its finish on ---- */

  /* what the game laid, the bands that hold anything and those that did */
  const BAND = 16;                                 /* frame.h's FR_BAND */
  function lay(w, h, laid, pixels) {
    const n = Math.ceil(h / BAND), was = R.laidHeld;
    R.laidHeld = u8.slice(laid, laid + n);
    const now = i => i < n && (!was || was[i] || R.laidHeld[i]);
    gl.bindTexture(gl.TEXTURE_2D, R.laid);
    for (let a = 0, b; a < n; a = b + 1) {
      for (b = a; now(b); b++);
      const y = a * BAND, rows = Math.min(b * BAND, h) - y;
      if (rows > 0) gl.texSubImage2D(gl.TEXTURE_2D, 0, 0, y, w, rows, gl.RED_INTEGER, gl.UNSIGNED_INT, u32, (pixels >> 2) + y * w);
    }
  }
  /* what is drawn and finished in R.scene: blended over, its edges smoothed, tilted: where it is now, { t, f } */
  function finished(w, h, tilt, sat, window, nblend) {
    const P = R.sized, other = extra("other", gl.RGBA8);
    let a = { t: R.scene, f: R.frames[1] }, b = other;
    if (nblend) {
      gl.enable(gl.BLEND), gl.blendFunc(gl.ONE, gl.ONE_MINUS_SRC_ALPHA);
      blends(a.f, P.blend, blend, nblend, w, h, false);
      gl.disable(gl.BLEND);
    }
    if (nblend || tilt && sat !== 256) {
      const tone = pass(b.f, w, h, P.tone, [a.t]);
      gl.uniform1i(P.tone.at.sat, tilt ? sat : 256);
      tone.go();
      [a, b] = [b, a];
    }
    let blurred;
    if (tilt) {
      const [hw, hh] = R.half, half = extra("half", gl.RGBA16UI, hw, hh), down = extra("down", gl.RGBA32UI, hw, hh);
      pass(half.f, hw, hh, P.half, [a.t]).go();
      for (const [to, prog, from] of [[down, P.down, half], [half, P.along, down]]) {
        const p = pass(to.f, hw, hh, prog, [from.t]);
        gl.uniform4i(prog.at.lens, ...tilt);
        p.go();
      }
      blurred = half.t;
    }
    const edges = pass(b.f, w, h, P.edges, [a.t]);
    gl.uniform4i(P.edges.at.window, ...window);
    edges.go();
    if (!tilt) return b;
    const over = pass(a.f, w, h, P.tilt, [b.t, blurred]);
    gl.uniform4i(P.tilt.at.lens, ...tilt);
    over.go();
    return a;
  }
  /* the picture whole in `from`, the last one shown over it as the list's fade says, onto the canvas; and kept, for the next */
  function fade(from, w, h, F) {
    const [last, stride, sw, sh, keep, way, edge, line, c0, c1, c2, own] = new Int32Array(mem.buffer, 4 * F, 12);
    if (!R.last[0] || R.lastW !== sw || R.lastH !== sh) {
      for (const k of R.last) gl.deleteTexture(k.t), gl.deleteFramebuffer(k.f);
      R.last = [0, 1].map(() => { const t = texture(gl.R32UI, sw, sh); return { t, f: frameOf(t) }; });
      R.lastW = sw, R.lastH = sh, R.lastHeld = false;
    }
    if (!R.lastHeld && own) {
      gl.bindTexture(gl.TEXTURE_2D, R.last[0].t);
      gl.pixelStorei(gl.UNPACK_ROW_LENGTH, stride);
      gl.texSubImage2D(gl.TEXTURE_2D, 0, 0, 0, sw, sh, gl.RED_INTEGER, gl.UNSIGNED_INT, u32, last >>> 2);
      gl.pixelStorei(gl.UNPACK_ROW_LENGTH, 0);
      R.lastHeld = true;
    }
    for (const [f, prog, fw, fh] of [[null, R.sized.fade, w, h], [R.last[1].f, R.sized.keep, sw, sh]]) {
      const p = pass(f, fw, fh, prog, [from, R.last[0].t]);
      gl.uniform4i(prog.at.how, R.lastHeld ? keep : 0, R.lastHeld ? way : 0, edge, line);
      gl.uniform4i(prog.at.line, c0, c1, c2, 0);
      p.go();
    }
    R.last.reverse(), R.lastHeld = true;
  }

  let drawn = 0;                                   /* the list's `kept`, as it was left: a draw's number */
  function draw() {
    if (!R || gl.isContextLost()) return false;
    if (!u8 || u8.buffer !== mem.buffer) u8 = new Uint8Array(mem.buffer), u32 = new Uint32Array(mem.buffer), i16 = new Int16Array(mem.buffer);
    /* struct fr_list */
    const L = X.web_list() >> 2, [v, tri, img, nv, ntri, nimg, , lut, sky, dark, w, h, f, op, nop, nfinished, cut, ncut, , , row, col, tone, clouds, cloud, , cells, ncells, sun, tile, mats, made, nsun,
      stride, has, isSized, empty, wx0, wy0, wx1, wy1, tilted, , , , , , laid, fades] = u32.subarray(L, L + 49);
    const [skySeg, ...hard] = u32.subarray(L + 61, L + 68);   /* sky_seg; flat, haze, hazemax, tones, sky_over */
    if (isSized) sized(has & 2);
    else if (has & 10 && !R.richer) R.poly = program(POLY_V, POLY_F, ["bytes", "words", "images", "under"], (has & 2 ? "TINT " : "") + (has & 8 ? "FACE" : "")), R.richer = true;
    corners(stride, has);
    size(w, h);
    if (u32[L + 25] !== drawn) fresh(R.bytes.rows, R.words.rows), R.laidHeld = null, R.lastHeld = false, R.holds = 0;   /* the memory is another time's: every image again */
    let at;                                        /* the tiles' */
    for (;;) {
      if (!images(img, nimg)) return false;
      if ((at = tiles(tile, made)) < 0) {
        if (R.bytes.rows >= most) return false;
        fresh(Math.min(most, 2 * R.bytes.rows), R.words.rows);
        continue;
      }
      if (passes(op, nop, nfinished)) break;
      const bytes = full === R.bytes;
      if (full.rows >= most) return false;
      fresh(bytes ? Math.min(most, 2 * R.bytes.rows) : R.bytes.rows, bytes ? R.words.rows : Math.min(most, 2 * R.words.rows));
    }
    words(R.lut, 256, 16, lut);
    if (sky) words(R.sky, isSized ? (w + 15 >> 4) + 1 : w, isSized ? (h + 15 >> 4) + 1 : h, sky);
    if (row) {                                     /* sky_draw's rows and columns */
      for (const [t, n, p] of [[R.rows, h, row], [R.cols, w, col]]) {
        gl.bindTexture(gl.TEXTURE_2D, t);
        gl.texSubImage2D(gl.TEXTURE_2D, 0, 0, 0, n, 1, gl.RG_INTEGER, gl.UNSIGNED_INT, u32, p >> 2);
      }
    }
    gl.bindTexture(gl.TEXTURE_2D, R.lut);          /* the sky's tones under the ramps' */
    gl.texSubImage2D(gl.TEXTURE_2D, 0, 0, 16, 256, 1, gl.RED_INTEGER, gl.UNSIGNED_INT, u32, tone >> 2);
    if (hard[0]) gl.texSubImage2D(gl.TEXTURE_2D, 0, 0, 17, 256, 48, gl.RED_INTEGER, gl.UNSIGNED_INT, u32, (lut >> 2) + 16 * 256);   /* the flat finish's hazed three */
    if (laid) lay(w, h, laid, X.web_pixels());
    else words(R.laid, w, h, X.web_pixels());

    const painted = i => i < nop && u32[(op >> 2) + 24 * i] === 36;   /* a pass of the game's own */
    let seen = { t: R.scene, f: R.frames[1] };     /* the picture now: the world, finished */
    if (empty) {
      if (painted(nfinished)) {                    /* it asks what is drawn: nothing */
        gl.bindFramebuffer(gl.FRAMEBUFFER, R.frames[0]);
        gl.clearBufferfi(gl.DEPTH_STENCIL, 0, 0, 0);
      }
      gl.bindFramebuffer(gl.FRAMEBUFFER, R.frames[1]);
      gl.clearBufferfv(gl.COLOR, 0, [0, 0, 0, 1]);
    } else {
    gl.bindFramebuffer(gl.FRAMEBUFFER, R.frames[0]);
    gl.viewport(0, 0, w, h);
    gl.enable(gl.DEPTH_TEST);
    gl.depthFunc(gl.GREATER);
    gl.clearBufferfi(gl.DEPTH_STENCIL, 0, 0, 0);
    if (isSized) gl.clearBufferuiv(gl.COLOR, 0, [0, 0, 0, 0]);   /* what is blended asks a word's segment of the sky too */
    use(R.poly, [R.bytes.t, R.words.t, R.table, R.under]);
    gl.uniform3f(R.poly.at.view, w, h, f);
    if (tile) {
      gl.uniform1ui(R.poly.at.tiles, at);
      gl.uniform1uiv(R.poly.at["mats[0]"], Uint32Array.from({ length: 9 }, (_, i) => u8[mats + 2 * i + 1]));
    }
    gl.bindVertexArray(R.vao);
    gl.bindBuffer(gl.ARRAY_BUFFER, R.verts);
    gl.bufferData(gl.ARRAY_BUFFER, u8, gl.STREAM_DRAW, v, stride * nv);
    gl.bufferData(gl.ELEMENT_ARRAY_BUFFER, u8, gl.STREAM_DRAW, tri, 4 * ntri);
    triangles(ntri, cut >> 2, ncut);
    gl.disable(gl.DEPTH_TEST);

    gl.bindFramebuffer(gl.FRAMEBUFFER, R.frames[5]);
    gl.clearBufferuiv(gl.COLOR, 0, [0, 0, 0, 0]);
    shadows(sun >> 2, nsun, casts, blend - casts, cells, ncells, w, h, f);

    const nblend = nfinished - blend, blended = [];
    if (isSized) {                                 /* what was blended before a shadow came, or the sky, where anything was */
      const until = Math.max(blend > casts ? opTable[24 * (blend - 1) + 1] : 0, shades.length ? shades[shades.length - 1] : 0, hard[0] ? 0 : skySeg);
      let n = 0;
      while (n < nblend && opTable[24 * (blend + n) + 1] < until) n++;
      const p = n ? extra("painted", gl.R8UI) : null;
      if (p) {
        gl.bindFramebuffer(gl.FRAMEBUFFER, p.f);
        gl.clearBufferuiv(gl.COLOR, 0, [0, 0, 0, 0]);
        blends(p.f, R.sized.paint, blend, n, w, h, true);
      }
      blended.push(p ? p.t : R.none8 ??= texture(gl.R8UI, 1, 1));
    }
    const finish = pass(R.frames[1], w, h, R.finish, [R.drawn, R.texel, R.sky, R.lut, R.words.t, R.depth, R.ops, R.rows, R.cols, R.share, R.dusk, ...blended]);
    if (isSized) gl.uniform4i(R.finish.at.window, wx0, wy0, wx1, wy1), gl.uniform1ui(R.finish.at.sky_seg, skySeg), gl.uniform3uiv(R.finish.at.hard, hard.slice(0, 3)), gl.uniform2uiv(R.finish.at.tones, hard.slice(3, 5)), gl.uniform1ui(R.finish.at.sky_over, hard[5]);
    gl.uniform4i(R.finish.at.air, sky ? 1 : 0, row ? 1 : 0, clouds, cloud);
    gl.uniform1ui(R.finish.at.dark, dark);
    gl.uniform3i(R.finish.at.view, w, h, f);
    gl.uniform1i(R.finish.at.from, 0), gl.uniform1i(R.finish.at.to, casts);
    finish.go();
    if (isSized) {
      const [top, bottom, fall, most, sat] = new Int32Array(mem.buffer, 4 * (L + 42), 5);
      seen = finished(w, h, tilted ? [top, bottom, fall, most] : null, sat, [wx0, wy0, wx1, wy1], nblend);
    }
    }
    for (let i = nfinished; painted(i); i++) seen = own((op >> 2) + 24 * i, w, h, seen, hard[0], hard.slice(3, 5));
    if (glow) {
      const gather = pass(R.frames[2], (w + 7) >> 3, (h + 7) >> 3, R.gather, [seen.t]);
      gl.uniform4ui(R.gather.at.k, ...glow);
      gather.go();
      /* As in fr_glow, leave partial cells as gathered in R.warm. */
      const bw = Math.max(1, w >> 3), bh = Math.max(1, h >> 3);
      const blur = pass(R.frames[3], bw, bh, R.blur, [R.warm]);
      gl.uniform2i(R.blur.at.lastCell, bw - 1, bh - 1);
      blur.go();
      pass(R.frames[2], bw, bh, R.blur, [R.warm2]).go();
    }
    const whole = fades ? extra("whole", gl.RGBA8) : null;
    /* fr_sea's: what the game laid before it, under it */
    let below = R.laid;
    for (let i = nfinished; !isSized && i < nop; i++) {
      const o = (op >> 2) + 24 * i;
      if (u32[o] === 11) words(below = extra("below", gl.R32UI).t, w, h, u32[o + 6]);
    }
    const show = pass(whole && whole.f, w, h, R.show, [seen.t, R.warm, R.laid, R.ops, R.depth, ...isSized ? [] : [R.held, below]]);
    if (isSized) gl.uniform1i(R.show.at.up, whole ? 0 : 1);
    gl.uniform1i(R.show.at.from, nfinished), gl.uniform1i(R.show.at.to, nop), gl.uniform1f(R.show.at.f, f);
    /* from one picture of one size to the next, the last of its passes (pass.h's fr_hold and fr_held) */
    const end = !isSized && nop > nfinished ? (op >> 2) + 24 * (nop - 1) : 0, over = u32[end] === 35 && end;
    if (!isSized) gl.uniform4i(R.show.at.last, u32[end + 8], u32[end + 9], over && u32[end + 7] === R.holds ? u32[end + 10] : 0, !over ? 0 : !u32[end + 11] ? 1 : u32[end + 7] === R.holds ? 2 : 3);
    show.go();
    if (end && u32[end] === 34) {                  /* FR_OP_HOLD */
      gl.bindTexture(gl.TEXTURE_2D, R.held);
      gl.copyTexSubImage2D(gl.TEXTURE_2D, 0, 0, 0, 0, 0, w, h);
      R.holds = u32[end + 7];
    }
    if (whole) fade(whole.t, w, h, L + 49);
    else R.lastHeld = false;
    u32[L + 25] = ++drawn;
    return !gl.isContextLost();
  }

  canvas.addEventListener("webglcontextlost", e => { e.preventDefault(); R = null; held.clear(); });
  canvas.addEventListener("webglcontextrestored", () => { try { make(); } catch (e) { R = null; } });
  make();
  return { canvas, draw, forget() { if (R) R.lastHeld = false, R.holds = 0; }, get ready() { return !!R && !gl.isContextLost(); } };
}
