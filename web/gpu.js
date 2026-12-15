// web/gpu.js: a listed frame (render/list.h) drawn by WebGL2 as the core's
// own finish would show it, pixel for pixel but for rounding. web/build
// --gpu puts it in the page (shell.html), which lists its frames for it.
//
//   const gpu = flopGpu(X)     X: the module's exports (web/main.c); null without WebGL2, or with one
//                              the browser runs on the processor, slower than the core; flopGpu(X, true)
//                              takes that too (a check's)
//   gpu.forget()               the picture fr_hold kept is not the module's: it was put back from another time
//   gpu.ready                  false while the browser has taken the context
//   gpu.draw()                 the last listed frame, onto gpu.canvas: false if it could not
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
// - Then pass.h's calls on the finished picture, its glow gathered and
//   blurred in two small pictures first, and over it what the game laid,
//   each pixel's top byte saying how much shows through (FR_CLEAR: all).
//   Last, the picture kept for the next (fr_hold), or that one over this
//   (fr_held).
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
  const HEAD = `#version 300 es
    precision highp float; precision highp int; precision highp usampler2D; precision highp sampler2D;
    const float ZK = 274877906944.0, ZONE = 2147483648.0;   /* FR_ZK; the depth that is 1 in the buffer */
    uint at(usampler2D s, uint i) { return texelFetch(s, ivec2(i & ${STORE - 1}u, i / ${STORE}u), 0).r; }
    `;
  const POLY_V = `${HEAD}
    layout(location = 0) in vec3 at3;              /* right, up, ahead */
    layout(location = 1) in uint word;             /* ramp, level and fog as fr_g has them */
    layout(location = 2) in vec2 st;               /* on the image, Q16 of it */
    layout(location = 3) in uint image;            /* list.h's im */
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
      float z = at3.z;
      if (slack > 0.0) p += 32.0 - vec2(image & 1u, image >> 1 & 1u) * 64.0, z = ZK / st.x;
      gl_Position = vec4(p / (view.xy * 128.0) * z, 0, z);
      /* times ahead, and in the fragment over it again: straight across the picture */
      lf = vec2(word >> 8 & 255u, word >> 16 & 255u) * z;
      ramp = word & 15u;
      seg = image >> 24;
      lit = word >> 24;
      uint i = slack > 0.0 ? 0u : image & 0xffffu;
      img = uvec4(0); top = 0u; uv = vec2(0); mat = 0u; on = 0u;
      if ((image >> 20 & 15u) != 0u) mat = image, uv = st;
      else if (i != 0u) {
        img = texelFetch(images, ivec2(i - 1u, 0), 0), on = 1u;
        top = min(img.w >> 24, image >> 16 & 15u);
        uv = st / 65536.0 * vec2(1u << (img.w & 255u), 1u << (img.w >> 8 & 255u));
      }
    }`;
  const POLY_F = `${HEAD}
    in vec2 lf; in vec2 uv;
    flat in uint lit; flat in uint ramp; flat in uvec4 img; flat in uint top; flat in uint seg; flat in uint mat; flat in uint on;   /* img: its texels, its smaller copies, its colours; w: wlog, hlog, cutoff, mips */
    uniform usampler2D bytes, words;
    uniform sampler2D under; uniform float slack;  /* the depth these lie on; how near it they must be, beside their slope's share: 0, they do not lie */
    layout(location = 0) out uint word; layout(location = 1) out uint texel; layout(location = 2) out uint share;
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
    void main() {
      uvec2 q = uvec2(clamp(floor(lf * gl_FragCoord.w + 0.5), 0.0, 255.0));
      vec2 dx = dFdx(uv) * 65536.0, dy = dFdy(uv) * 65536.0;
      if (mat != 0u) q.x = uint(moved(int(q.x)));
      word = ramp | q.x << 8 | q.y << 16 | seg << 24;
      texel = 0u, share = lit;
      if (slack > 0.0) {                           /* draw.c's lay_tri */
        float z = gl_FragCoord.w * ZK, down = texelFetch(under, ivec2(gl_FragCoord.xy), 0).r * ZONE;
        if (abs(z - down) > (abs(dFdx(z)) + abs(dFdy(z))) / 4.0 + z / 8192.0 + slack || down == 0.0) discard;
      }
      if (on != 0u) {
        uint wl = img.w & 255u, hl = img.w >> 8 & 255u, l = 0u;
        uvec2 t = uvec2(ivec2(floor(uv))) & uvec2((1u << wl) - 1u, (1u << hl) - 1u);
        if (top > 0u) {                            /* by the larger of a pixel's steps across and down the picture, in texels */
          float r = max(dot(dx, dx), dot(dy, dy)) / 4294967296.0;
          if (r >= 1.0) {
            float e = floor(log2(r));
            e = exp2(e) > r ? e - 1.0 : exp2(e + 1.0) <= r ? e + 1.0 : e;
            uint lq = min((uint(e) * 16u + uint(floor((r / exp2(e) - 1.0) * 16.0))) >> 1, top << 4);
            l = min((lq + bayer[(uint(gl_FragCoord.y) & 3u) * 4u + (uint(gl_FragCoord.x) & 3u)]) >> 4, top);
          }
        }
        if (l == 0u)
          texel = at(words, img.z + at(bytes, img.x + (t.y << wl) + t.x));
        else {                                     /* past the larger ones before it */
          uint n = 0u;
          for (uint i = 1u; i < l; i++) n += (1u << wl >> i) * (1u << hl >> i);
          texel = at(words, img.y + n + ((t.y >> l) * (1u << wl >> l)) + (t.x >> l));
        }
        if (texel >> 24 < (img.w >> 16 & 255u)) discard;
        texel = texel & 0xffffffu | 0x1000000u;    /* its top byte: an image's */
      }
      gl_FragDepth = floor(gl_FragCoord.w * ZK) / ZONE;
    }`;
  /* The shadows, each giving the segment it falls on all before (list.h),
     where it falls on something. What is left out of the light's share, or
     shades itself (254, shadow.h's SH_SELF), they ask of `shares`. */
  const DARK = `uniform usampler2D shares, words; uniform sampler2D depth;
    out uint dusk;
    float deep(ivec2 p) { return texelFetch(depth, p, 0).r * ZONE; }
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
    flat out int i;
    void main() {
      i = last - gl_InstanceID;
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
  const SHADE_F = `${HEAD}${DARK}
    in vec2 lf; in vec2 uv; flat in uint ramp; flat in uint seg;
    void main() {
      ivec2 p = ivec2(gl_FragCoord.xy);
      float z = deep(p);
      if (!lit(p, seg) || abs(floor(gl_FragCoord.w * ZK) - z) >= floor(z / exp2(float(ramp)))) discard;
      dusk = seg;
    }`;
  const CLEAR_F = `#version 300 es
    void main() { gl_FragDepth = 0.0; }`;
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
    out uvec4 o;
    /* sky.c's sky at p, or what it lends the fog of what is drawn there */
    uvec3 heaven(ivec2 p, bool fog) {
      uvec2 r = texelFetch(rows, ivec2(p.y, 0), 0).rg, c = texelFetch(cols, ivec2(p.x, 0), 0).rg;
      int lit = int(r.y * c.x >> 16), l = int(r.x & 255u) + (fog ? lit / 2 : lit);
      uint w = r.x >> 8 & 255u;
      if (!fog && w != 0u) l += (air.w + lit - l) * clamp((int((c.y >> 8u * (r.x >> 16) & 255u) * w >> 8) - 255 + air.z) * 8, 0, 256) >> 8;
      return rgb(texelFetch(lut, ivec2(min(l, 255), 16), 0).r);
    }
    void main() {
      ivec2 p = ivec2(gl_FragCoord.xy);
      uint own = texelFetch(sky, p, 0).r;
      uvec3 c = air.x != 0 ? rgb(own) : heaven(p, false), s;
      float z = texelFetch(depth, p, 0).r * ZONE;
      if (z > 0.0) {
        s = air.y != 0 ? heaven(p, true) : rgb(texelFetch(lut, ivec2(own >> 24, 16), 0).r);
        uint w = texelFetch(drawn, p, 0).r, l = w >> 8 & 255u, f = w >> 16 & 255u, image = texelFetch(texels, p, 0).r, seg = w >> 24;
        uvec3 t = rgb(image);
        if (texelFetch(dusks, p, 0).r != 0u) {     /* shadow.c's sh_dark */
          uint share = texelFetch(shares, p, 0).r;
          l -= min(l, share == 254u ? 64u : share);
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
          } else if (image != 0u) {                /* FR_OP_LAY: pass.c's fr_lay */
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
        c = image != 0u ? t * (dark + ((256u - dark) * l + 127u) / 255u) >> 8 : rgb(texelFetch(lut, ivec2(l, w & 15u), 0).r);
        f += f >> 7;
        c = (c * (256u - f) + s * f) >> 8;
      }
      o = uvec4(c, 255);
    }`;
  /* the glow's cells, warm << 16 | cool (pass.h's fr_glow): gathered, then blurred twice */
  const GATHER_F = `${HEAD}
    uniform usampler2D scene; uniform uvec4 k;     /* over, warm_under, warm, cool */
    out uint o;
    void main() {
      o = 0u;
      for (int i = 0; i < 64; i++) {
        uvec3 c = texelFetch(scene, ivec2(gl_FragCoord.xy) * 8 + ivec2(i & 7, i >> 3), 0).rgb;
        if (c.g > k.x) o += c.b < k.y ? k.z << 16 : k.w;
      }
    }`;
  const BLUR_F = `${HEAD}
    uniform usampler2D cells;
    out uint o;
    void main() {
      ivec2 p = ivec2(gl_FragCoord.xy), m = textureSize(cells, 0) - 1;
      uint n = 0u;
      for (int y = -1; y <= 1; y++) for (int x = -1; x <= 1; x++)
        n += uint((2 - abs(x)) * (2 - abs(y))) * texelFetch(cells, clamp(p + ivec2(x, y), ivec2(0), m), 0).r;
      o = n >> 4 & 0x0fff0fffu;
    }`;
  const SHOW_F = `${HEAD}${OPS}
    uniform usampler2D scene, cells, laid;
    uniform sampler2D depth, held; uniform float f;   /* VW_F */
    uniform ivec4 last;                            /* fr_held's zoom, up and keep; whether it is asked */
    out vec4 o;
    void main() {
      ivec2 p = ivec2(gl_FragCoord.xy);
      p.y = textureSize(scene, 0).y - 1 - p.y;     /* the canvas's first row is its last */
      uvec3 c = texelFetch(scene, p, 0).rgb;
      for (int i = from; i < to; i++) {
        ivec4 a = op(i, 0);
        if (!within(i, a, p)) continue;
        ivec4 b = op(i, 1), v1 = op(i, 2), v5 = op(i, 3);
        if (a.x == 2) {                            /* FR_OP_DIM */
          if (!(c.g >= uint(v1.x) && c.b < uint(v1.z) && c.r < uint(v1.y))) c = c * uint(b.w) >> 8;
        } else if (a.x == 3) {                     /* FR_OP_TOWARD */
          ivec3 by = ivec3(v1.zw, v5.x), way = (ivec3(b.w, v1.xy) - ivec3(c)) * by;
          c = uvec3(ivec3(c) + sign(way) * (abs(way) / v5.y));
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
        } else {                                   /* FR_OP_GLOW: between the cells' middles */
          ivec2 m = textureSize(cells, 0) - 1, q = max(p - 4, ivec2(0)), l = q / 8, h = min(l + 1, m);
          uvec2 f = uvec2(q & 7);
          uint g = (texelFetch(cells, l, 0).r * (8u - f.x) + texelFetch(cells, ivec2(h.x, l.y), 0).r * f.x) * (8u - f.y)
                 + (texelFetch(cells, ivec2(l.x, h.y), 0).r * (8u - f.x) + texelFetch(cells, h, 0).r * f.x) * f.y;
          c = min(c + (g >> 22) / uvec3(v1.w, v5.xy) + (g & 65535u) / 64u / uvec3(v5.zw, op(i, 4).x), 255u);
        }
      }
      uint g = texelFetch(laid, p, 0).r, t = g >> 24;
      c = min((c * (t + (t >> 7)) >> 8) + rgb(g), 255u);
      if (last.w != 0) {                           /* FR_OP_HELD, its rows the canvas's */
        ivec2 m = textureSize(scene, 0), q = m / 2 + ((p - m / 2) * last.x >> 16);
        c = ((c * uint(last.y) >> 8) * uint(256 - last.z) + uvec3(texelFetch(held, ivec2(q.x, m.y - 1 - q.y), 0).rgb * 255.0 + 0.5) * uint(last.z)) >> 8;
      }
      o = vec4(c, 255) / 255.0;
    }`;

  function program(vs, fs, units) {
    const p = gl.createProgram();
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
      gather: program(QUAD, GATHER_F, ["scene"]), blur: program(QUAD, BLUR_F, ["cells"]), show: program(QUAD, SHOW_F, ["scene", "cells", "laid", "ops", "depth", "held"]),
      clear: program(QUAD, CLEAR_F, []), ops: texture(gl.RGBA32I, 6, 256),
      sun: program(QUAD, SUN_F, ["shares", "words", "depth", "grids"]), cast: program(CAST_V, CAST_F, ["shares", "words", "depth", "ops", "cells"]),
      shade: program(POLY_V, SHADE_F, ["shares", "words", "depth", "images"]), cells: null, cellRows: 0, grids: null, made: [0, 0, 0],
      table: texture(gl.RGBA32UI, 1024, 1), lut: texture(gl.R32UI, 256, 17), verts: gl.createBuffer(), tris: gl.createBuffer(), vao: gl.createVertexArray(),
      none: gl.createVertexArray() };
    gl.pixelStorei(gl.UNPACK_ALIGNMENT, 1);
    fresh(1024, 256);
    gl.bindVertexArray(R.vao);
    gl.bindBuffer(gl.ARRAY_BUFFER, R.verts);
    gl.bindBuffer(gl.ELEMENT_ARRAY_BUFFER, R.tris);
    for (let i = 0; i < 4; i++) gl.enableVertexAttribArray(i);
    gl.vertexAttribPointer(0, 3, gl.INT, false, 28, 0);   /* struct fr_lv */
    gl.vertexAttribIPointer(1, 1, gl.UNSIGNED_INT, 28, 12);
    gl.vertexAttribPointer(2, 2, gl.INT, false, 28, 16);
    gl.vertexAttribIPointer(3, 1, gl.UNSIGNED_INT, 28, 24);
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
    const cw = w >> 3, ch = h >> 3;
    const t = R.pictures = [[gl.R32UI, w, h], [gl.R32UI, w, h], [gl.DEPTH32F_STENCIL8, w, h], [gl.R32UI, w, h], [gl.R32UI, w, h],
      [gl.RGBA8UI, w, h], [gl.R32UI, cw, ch], [gl.R32UI, cw, ch], [gl.RG32UI, h, 1], [gl.RG32UI, w, 1], [gl.DEPTH32F_STENCIL8, w, h],
      [gl.R8UI, w, h], [gl.R8UI, w, h], [gl.RGB8, w, h]].map(a => texture(...a));
    [R.drawn, R.texel, R.depth, R.sky, R.laid, R.scene, R.warm, R.warm2, R.rows, R.cols, R.under, R.share, R.dusk, R.held] = t;
    R.holds = 0;                                   /* the number of the picture in held (pass.c's fr_hold), or none */
    R.frames = [frameOf(R.drawn, R.texel, R.share), frameOf(R.scene), frameOf(R.warm), frameOf(R.warm2), frameOf(), frameOf(R.dusk)];
    for (const [f, t] of [[R.frames[4], R.under], [R.frames[0], R.depth]]) {
      gl.bindFramebuffer(gl.FRAMEBUFFER, f);
      gl.framebufferTexture2D(gl.FRAMEBUFFER, gl.DEPTH_STENCIL_ATTACHMENT, gl.TEXTURE_2D, t, 0);
    }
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
  const ALL = [gl.COLOR_ATTACHMENT0, gl.COLOR_ATTACHMENT1, gl.COLOR_ATTACHMENT2], shades = [];
  const some = (a, b) => b > a && gl.drawElements(gl.TRIANGLES, b - a, gl.UNSIGNED_INT, 4 * a);
  function triangles(ntri, cut, ncut) {
    shades.length = 0;
    let at = 0, shade = false;
    for (let i = 0; i < ncut; i++) {
      const to = u32[cut + 2 * i], kind = u32[cut + 2 * i + 1];
      if (shade) shades.push(at, to);              /* for after */
      else some(at, to);
      at = to, shade = kind === 5;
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
      } else if (kind === 3) {                     /* FR_CUT_LAY: on the depth as it is now, their word alone */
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
    if (shade) shades.push(at, ntri);
    gl.disable(gl.STENCIL_TEST), gl.colorMask(true, true, true, true), gl.depthMask(true);
  }

  /* the shadows, the last that falls on a pixel first: sun is 0 or the place in u32 of nsun struct fr_suns, of the same levels, casts where in the ops they are and how many */
  function shadows(sun, nsun, casts, ncast, cells, ncells, w, h, f) {
    const on = [R.share, R.drawn, R.depth];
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
    if (shades.length) {
      pass(R.frames[5], w, h, R.shade, [...on, R.table]);
      gl.uniform3f(R.shade.at.view, w, h, f);
      gl.bindVertexArray(R.vao);
      for (let i = 0; i < shades.length; i += 2) some(shades[i], shades[i + 1]);
    }
    if (ncast) {
      const rows = Math.ceil(ncells / STORE);
      if (rows > R.cellRows) gl.deleteTexture(R.cells), R.cells = texture(gl.R8UI, STORE, R.cellRows = rows + 16);
      gl.bindTexture(gl.TEXTURE_2D, R.cells);
      gl.texSubImage2D(gl.TEXTURE_2D, 0, 0, 0, STORE, rows, gl.RED_INTEGER, gl.UNSIGNED_BYTE, u8, cells);
      pass(R.frames[5], w, h, R.cast, [...on, R.ops, R.cells]);
      gl.uniform1i(R.cast.at.last, casts + ncast - 1);
      gl.uniform2f(R.cast.at.size, w, h);
      gl.uniform1f(R.cast.at.f, f);
      gl.drawArraysInstanced(gl.TRIANGLES, 0, 6, ncast);
    }
  }

  /* the passes, the casts' after the finish's others, each laid image's pixels in the store, as they are this frame */
  const opTable = new Int32Array(24 * 256);
  let glow = null;
  let casts = 0;                                   /* where they start */
  function passes(op, n, finished) {
    let at = 0, c = casts = finished;
    for (let i = 0; i < finished; i++) casts -= u32[(op >> 2) + 24 * i] === 5;
    c = casts, glow = null;
    for (let i = 0; i < n; i++) {
      const o = (op >> 2) + 24 * i, t = 24 * (i >= finished ? i : u32[o] === 5 ? c++ : at++);
      opTable.set(u32.subarray(o, o + 24), t);
      if (opTable[t] === 4) glow = opTable.subarray(t + 7, t + 11);   /* over, warm_under, warm, cool */
      if (opTable[t] !== 0) continue;
      const side = opTable[t + 7 + 14], k = "laid:" + u32[o + 6] + ":" + side;
      let a = held.get(k);
      if (!a) {
        a = { words: R.words.take(side * side) };
        if (a.words < 0) return false;
        held.set(k, a);
      }
      R.words.put(a.words, u32[o + 6], side * side);
      opTable[t + 6] = a.words;
    }
    if (n) {
      gl.bindTexture(gl.TEXTURE_2D, R.ops);
      gl.texSubImage2D(gl.TEXTURE_2D, 0, 0, 0, 6, n, gl.RGBA_INTEGER, gl.INT, opTable);
    }
    return true;
  }

  let drawn = 0;                                   /* the list's `kept`, as it was left: a draw's number */
  function draw() {
    if (!R || gl.isContextLost()) return false;
    if (!u8 || u8.buffer !== mem.buffer) u8 = new Uint8Array(mem.buffer), u32 = new Uint32Array(mem.buffer), i16 = new Int16Array(mem.buffer);
    /* struct fr_list */
    const L = X.web_list() >> 2, [v, tri, img, nv, ntri, nimg, , lut, sky, dark, w, h, f, op, nop, finished, cut, ncut, , , row, col, tone, clouds, cloud, , cells, ncells, sun, tile, mats, made, nsun] = u32.subarray(L, L + 33);
    size(w, h);
    if (u32[L + 25] !== drawn) fresh(R.bytes.rows, R.words.rows), R.holds = 0;   /* the memory is another time's: every image again */
    let at;                                        /* the tiles' */
    for (;;) {
      if (!images(img, nimg)) return false;
      if ((at = tiles(tile, made)) < 0) {
        if (R.bytes.rows >= most) return false;
        fresh(Math.min(most, 2 * R.bytes.rows), R.words.rows);
        continue;
      }
      if (passes(op, nop, finished)) break;
      if (R.words.rows >= most) return false;
      fresh(R.bytes.rows, Math.min(most, 2 * R.words.rows));
    }
    words(R.lut, 256, 16, lut);
    if (sky) words(R.sky, w, h, sky);
    if (row) {                                     /* sky_draw's rows and columns */
      for (const [t, n, p] of [[R.rows, h, row], [R.cols, w, col]]) {
        gl.bindTexture(gl.TEXTURE_2D, t);
        gl.texSubImage2D(gl.TEXTURE_2D, 0, 0, 0, n, 1, gl.RG_INTEGER, gl.UNSIGNED_INT, u32, p >> 2);
      }
    }
    gl.bindTexture(gl.TEXTURE_2D, R.lut);          /* the sky's tones under the ramps' */
    gl.texSubImage2D(gl.TEXTURE_2D, 0, 0, 16, 256, 1, gl.RED_INTEGER, gl.UNSIGNED_INT, u32, tone >> 2);
    words(R.laid, w, h, X.web_pixels());

    gl.bindFramebuffer(gl.FRAMEBUFFER, R.frames[0]);
    gl.viewport(0, 0, w, h);
    gl.enable(gl.DEPTH_TEST);
    gl.depthFunc(gl.GREATER);
    gl.clearBufferfi(gl.DEPTH_STENCIL, 0, 0, 0);
    use(R.poly, [R.bytes.t, R.words.t, R.table, R.under]);
    gl.uniform3f(R.poly.at.view, w, h, f);
    if (tile) {
      gl.uniform1ui(R.poly.at.tiles, at);
      gl.uniform1uiv(R.poly.at["mats[0]"], Uint32Array.from({ length: 9 }, (_, i) => u8[mats + 2 * i + 1]));
    }
    gl.bindVertexArray(R.vao);
    gl.bindBuffer(gl.ARRAY_BUFFER, R.verts);
    gl.bufferData(gl.ARRAY_BUFFER, u8, gl.STREAM_DRAW, v, 28 * nv);
    gl.bufferData(gl.ELEMENT_ARRAY_BUFFER, u8, gl.STREAM_DRAW, tri, 4 * ntri);
    triangles(ntri, cut >> 2, ncut);
    gl.disable(gl.DEPTH_TEST);

    gl.bindFramebuffer(gl.FRAMEBUFFER, R.frames[5]);
    gl.clearBufferuiv(gl.COLOR, 0, [0, 0, 0, 0]);
    shadows(sun >> 2, nsun, casts, finished - casts, cells, ncells, w, h, f);

    const finish = pass(R.frames[1], w, h, R.finish, [R.drawn, R.texel, R.sky, R.lut, R.words.t, R.depth, R.ops, R.rows, R.cols, R.share, R.dusk]);
    gl.uniform4i(R.finish.at.air, sky ? 1 : 0, row ? 1 : 0, clouds, cloud);
    gl.uniform1ui(R.finish.at.dark, dark);
    gl.uniform3i(R.finish.at.view, w, h, f);
    gl.uniform1i(R.finish.at.from, 0), gl.uniform1i(R.finish.at.to, casts);
    finish.go();
    if (glow) {
      const gather = pass(R.frames[2], w >> 3, h >> 3, R.gather, [R.scene]);
      gl.uniform4ui(R.gather.at.k, ...glow);
      gather.go();
      pass(R.frames[3], w >> 3, h >> 3, R.blur, [R.warm]).go();
      pass(R.frames[2], w >> 3, h >> 3, R.blur, [R.warm2]).go();
    }
    const show = pass(null, w, h, R.show, [R.scene, R.warm, R.laid, R.ops, R.depth, R.held]);
    gl.uniform1i(R.show.at.from, finished), gl.uniform1i(R.show.at.to, nop), gl.uniform1f(R.show.at.f, f);
    const end = nop > finished ? (op >> 2) + 24 * (nop - 1) : 0, held = u32[end] === 35 && end;
    gl.uniform4i(R.show.at.last, u32[end + 8], u32[end + 9], held && u32[end + 7] === R.holds ? u32[end + 10] : 0, held ? 1 : 0);
    show.go();
    if (end && u32[end] === 34) {                  /* FR_OP_HOLD */
      gl.bindTexture(gl.TEXTURE_2D, R.held);
      gl.copyTexSubImage2D(gl.TEXTURE_2D, 0, 0, 0, 0, 0, w, h);
      R.holds = u32[end + 7];
    }
    u32[L + 25] = ++drawn;
    return !gl.isContextLost();
  }

  canvas.addEventListener("webglcontextlost", e => { e.preventDefault(); R = null; held.clear(); });
  canvas.addEventListener("webglcontextrestored", () => { try { make(); } catch (e) { R = null; } });
  make();
  return { canvas, draw, forget() { if (R) R.holds = 0; }, get ready() { return !!R && !gl.isContextLost(); } };
}
