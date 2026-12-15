// web/gpu.js: a listed frame (render/list.h) drawn by WebGL2 as the core's
// own finish would show it, pixel for pixel but for rounding. web/build
// --gpu puts it in the page (shell.html), which lists its frames for it.
//
//   const gpu = flopGpu(X)     X: the module's exports (web/main.c); null without WebGL2
//   gpu.ready                  false while the browser has taken the context
//   gpu.draw()                 the last listed frame, onto gpu.canvas: false if it could not
//
// What the core kept it takes as it is: the corners, the triangles and the
// images are copied to the GPU out of the module's memory with no work per
// corner here. Then, as the software does (draw.c, frame.c):
//
// - The triangles are drawn in order, in one call, into three buffers like
//   the core's: fr_g's word, fr_ic's texel and fr_z. A corner lands on the
//   same 1/256 of a pixel, light and fog go straight across the picture,
//   an image's coordinates in perspective. A depth is FR_ZK / ahead, whole,
//   and only a nearer one draws over another, so the first of two faces in
//   one plane stays.
// - A texel is read by its address from one store of every image's bytes,
//   through the image's own colours; far off, from the image's own smaller
//   copies, the level picked per pixel with draw.c's ordered pattern.
//   Nothing is filtered.
// - The finish is one pass over the picture, in whole numbers: a texel lit
//   by its level, or the ramp's colour at it, the sky's colour over it by
//   its fog, the sky where nothing is drawn, and over that what the game
//   laid (list.h's FR_CLEAR).
//
// An image is copied once and again when its `changed` does.
"use strict";
function flopGpu(X) {
  const mem = X.memory, canvas = document.createElement("canvas");
  const gl = canvas.getContext("webgl2", { alpha: false, antialias: false, depth: false, stencil: false, powerPreference: "high-performance" });
  if (!gl) return null;
  const STORE = 4096;                              /* texels across each store */
  let u8 = null, u32 = null, R = null;             /* the memory's views; what the context holds */

  /* ---- the shaders ---- */
  const QUAD = `#version 300 es
    void main() { gl_Position = vec4(vec2(gl_VertexID & 1, gl_VertexID >> 1) * 4.0 - 1.0, 0, 1); }`;
  const HEAD = `#version 300 es
    precision highp float; precision highp int; precision highp usampler2D; precision highp sampler2D;
    uint at(usampler2D s, uint i) { return texelFetch(s, ivec2(i & ${STORE - 1}u, i / ${STORE}u), 0).r; }
    `;
  const POLY_V = `${HEAD}
    layout(location = 0) in vec3 at3;              /* right, up, ahead */
    layout(location = 1) in uint word;             /* ramp, level and fog as fr_g has them */
    layout(location = 2) in vec2 st;               /* on the image, Q16 of it */
    layout(location = 3) in uint image;            /* list.h's im */
    uniform vec3 view;                             /* the picture's width, its height, VW_F */
    uniform usampler2D images;
    out vec2 lf; out vec2 uv;
    flat out uint ramp; flat out uvec4 img; flat out uint top;
    void main() {
      /* where it lands, 1/256 pixel, cut to whole ones as setup() does; row 0, the picture's top, is the first */
      vec2 p = trunc(at3.xy * view.z * 256.0 / at3.z) * vec2(1, -1);
      gl_Position = vec4(p / (view.xy * 128.0) * at3.z, 0, at3.z);
      /* times ahead, and in the fragment over it again: straight across the picture */
      lf = vec2(word >> 8 & 255u, word >> 16 & 255u) * at3.z;
      ramp = word & 15u;
      uint i = image & 0xffffu;
      img = uvec4(0); top = 0u; uv = vec2(0);
      if (i != 0u) {
        img = texelFetch(images, ivec2(i - 1u, 0), 0);
        top = min(img.w >> 24, image >> 16 & 15u);
        uv = st / 65536.0 * vec2(1u << (img.w & 255u), 1u << (img.w >> 8 & 255u));
      }
    }`;
  const POLY_F = `${HEAD}
    in vec2 lf; in vec2 uv;
    flat in uint ramp; flat in uvec4 img; flat in uint top;   /* img: its texels, its smaller copies, its colours; w: wlog, hlog, cutoff, mips */
    uniform usampler2D bytes, words;
    layout(location = 0) out uint word; layout(location = 1) out uint texel;
    const uint bayer[16] = uint[16](0u, 8u, 2u, 10u, 12u, 4u, 14u, 6u, 3u, 11u, 1u, 9u, 15u, 7u, 13u, 5u);
    void main() {
      uvec2 q = uvec2(clamp(floor(lf * gl_FragCoord.w + 0.5), 0.0, 255.0));
      vec2 dx = dFdx(uv) * 65536.0, dy = dFdy(uv) * 65536.0;
      word = ramp | q.x << 8 | q.y << 16;
      texel = 0u;
      if (img.w != 0u) {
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
        word |= 16u;
      }
      gl_FragDepth = floor(gl_FragCoord.w * 274877906944.0) / 2147483648.0;   /* FR_ZK, of 2^31 */
    }`;
  const FINISH_F = `${HEAD}
    uniform usampler2D words, texels, sky, lut, laid;
    uniform sampler2D depth;
    uniform uint dark; uniform int rows;
    out vec4 o;
    uvec3 rgb(uint c) { return uvec3(c >> 16, c >> 8, c) & 255u; }
    void main() {
      ivec2 p = ivec2(gl_FragCoord.xy);
      p.y = rows - 1 - p.y;                        /* the canvas's first row is its last */
      uvec3 s = rgb(texelFetch(sky, p, 0).r), c = s;
      if (texelFetch(depth, p, 0).r > 0.0) {
        uint w = texelFetch(words, p, 0).r, l = w >> 8 & 255u, f = w >> 16 & 255u;
        c = (w & 16u) != 0u ? rgb(texelFetch(texels, p, 0).r) * (dark + ((256u - dark) * l + 127u) / 255u) >> 8
                            : rgb(texelFetch(lut, ivec2(l, w & 15u), 0).r);
        f += f >> 7;
        c = (c * (256u - f) + s * f) >> 8;
      }
      uint g = texelFetch(laid, p, 0).r, t = g >> 24;
      o = vec4(min((c * (t + (t >> 7)) >> 8) + rgb(g), 255u), 255) / 255.0;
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
  const LIMG = 5;                                  /* struct fr_limg's words: px, pal, mip, {wlog, hlog, cutoff, mips}, changed */
  const held = new Map();                          /* by px, pal, mip and shape: its place in each store, and the change it was copied at */
  const table = new Uint32Array(4 * 1024);
  function fresh(byteRows, wordRows) {
    if (R.bytes) gl.deleteTexture(R.bytes.t), gl.deleteTexture(R.words.t);
    R.bytes = store(true, byteRows), R.words = store(false, wordRows);
    held.clear();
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

  /* ---- what the context holds ---- */
  function make() {
    R = { w: 0, h: 0, poly: program(POLY_V, POLY_F, ["bytes", "words", "images"]),
      finish: program(QUAD, FINISH_F, ["words", "texels", "sky", "lut", "laid", "depth"]),
      table: texture(gl.RGBA32UI, 1024, 1), lut: texture(gl.R32UI, 256, 16), verts: gl.createBuffer(), tris: gl.createBuffer(), vao: gl.createVertexArray(),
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
  function size(w, h) {
    if (R.w === w && R.h === h) return;
    for (const t of R.targets || []) gl.deleteTexture(t);
    if (R.fb) gl.deleteFramebuffer(R.fb);
    canvas.width = R.w = w, canvas.height = R.h = h;
    R.word = texture(gl.R32UI, w, h), R.texel = texture(gl.R32UI, w, h), R.depth = texture(gl.DEPTH_COMPONENT32F, w, h);
    R.sky = texture(gl.R32UI, w, h), R.laid = texture(gl.R32UI, w, h);
    R.targets = [R.word, R.texel, R.depth, R.sky, R.laid];
    R.fb = gl.createFramebuffer();
    gl.bindFramebuffer(gl.FRAMEBUFFER, R.fb);
    gl.framebufferTexture2D(gl.FRAMEBUFFER, gl.COLOR_ATTACHMENT0, gl.TEXTURE_2D, R.word, 0);
    gl.framebufferTexture2D(gl.FRAMEBUFFER, gl.COLOR_ATTACHMENT1, gl.TEXTURE_2D, R.texel, 0);
    gl.framebufferTexture2D(gl.FRAMEBUFFER, gl.DEPTH_ATTACHMENT, gl.TEXTURE_2D, R.depth, 0);
    gl.drawBuffers([gl.COLOR_ATTACHMENT0, gl.COLOR_ATTACHMENT1]);
  }

  function draw() {
    if (!R || gl.isContextLost()) return false;
    if (!u8 || u8.buffer !== mem.buffer) u8 = new Uint8Array(mem.buffer), u32 = new Uint32Array(mem.buffer);
    /* struct fr_list */
    const L = X.web_list() >> 2, [v, tri, img, nv, ntri, nimg, , lut, sky, dark, w, h, f] = u32.subarray(L, L + 13);
    size(w, h);
    if (!images(img, nimg)) return false;
    words(R.lut, 256, 16, lut);
    words(R.sky, w, h, sky);
    words(R.laid, w, h, X.web_pixels());

    gl.bindFramebuffer(gl.FRAMEBUFFER, R.fb);
    gl.viewport(0, 0, w, h);
    gl.enable(gl.DEPTH_TEST);
    gl.depthFunc(gl.GREATER);
    gl.clearBufferfv(gl.DEPTH, 0, [0]);
    use(R.poly, [R.bytes.t, R.words.t, R.table]);
    gl.uniform3f(R.poly.at.view, w, h, f);
    gl.bindVertexArray(R.vao);
    gl.bindBuffer(gl.ARRAY_BUFFER, R.verts);
    gl.bufferData(gl.ARRAY_BUFFER, u8, gl.STREAM_DRAW, v, 28 * nv);
    gl.bufferData(gl.ELEMENT_ARRAY_BUFFER, u8, gl.STREAM_DRAW, tri, 4 * ntri);
    gl.drawElements(gl.TRIANGLES, ntri, gl.UNSIGNED_INT, 0);

    gl.bindFramebuffer(gl.FRAMEBUFFER, null);
    gl.viewport(0, 0, w, h);
    gl.disable(gl.DEPTH_TEST);
    gl.bindVertexArray(R.none);
    use(R.finish, [R.word, R.texel, R.sky, R.lut, R.laid, R.depth]);
    gl.uniform1ui(R.finish.at.dark, dark);
    gl.uniform1i(R.finish.at.rows, h);
    gl.drawArrays(gl.TRIANGLES, 0, 3);
    return !gl.isContextLost();
  }

  canvas.addEventListener("webglcontextlost", e => { e.preventDefault(); R = null; held.clear(); });
  canvas.addEventListener("webglcontextrestored", () => { try { make(); } catch (e) { R = null; } });
  make();
  return { canvas, draw, get ready() { return !!R && !gl.isContextLost(); } };
}
