// ---------- Sky dome layout conversion (pure maths, no Photoshop) ----------
// Equirect sky (full 2:1, upper-half 4:1, or any top-anchored elevation
// range) -> square sky-dome texture, following
// SKYDOME_LAYOUT_CONVERSION_SPEC_v2.md:
//
//   'frame' (default) 4 horizon strips (el 0..bandDeg) pinwheeled around the
//                     edge + a stereographic cap (el bandDeg..90) in the middle,
//                     8 px gutters at 4096. 40.6 texels/deg across 0-10 deg.
//   'disc'            one stereographic disc, zenith centred, horizon on the edge
//                     (or skirtDeg below it). centre: 'nadir' flips it to the
//                     ground: nadir centred, the horizon (or skirtDeg above it)
//                     on the edge, seen from above, so East is on the RIGHT.
//
// Both: North at the top, East on the LEFT (the sky seen from inside the dome).
// The maths (frameGeometry / frameInverse / frameForward and the sampling) is
// the spec's reference equirectToSkyLayout.js; the converter below is the same
// algorithm restructured so Photoshop can run it band by band (progress,
// cancel) and so it takes 3 or 4 channels without padding the source to RGBA.
// equirectToSkyLayout() keeps the reference signature for tests.
//
// Loaded by plugin/index.html as a plain script (sets globalThis.SkyLayout)
// and by Node for the offline tests (module.exports).
(function (root) {
  const D2R = Math.PI / 180;

  /** Frame layout geometry for a given output size (constants are defined at 4096 and scale). */
  function frameGeometry(size = 4096, bandDeg = 10) {
    const k = size / 4096;
    const H = Math.round(424 * k), G = Math.max(1, Math.round(8 * k));
    const L = size - H - 2 * G, T = H - 2 * G, S = size - 2 * H, RC = S / 2 - G;
    const RT = Math.tan((90 - bandDeg) * D2R / 2);
    return { N: size, E: bandDeg, H, G, L, T, S, RC, RT };
  }

  /** Frame: pixel (x, y, y down) -> {az, el, reg, rho}. reg 0 top, 1 right, 2 bottom, 3 left, 4 cap. */
  function frameInverse(px, py, g) {
    const { N, E, H, G, L, T, RC, RT } = g;
    if (py < H && px < N - H) return { az: 45 - 90 * (px - G) / L, el: E * (py - G) / T, reg: 0, rho: 0 };
    if (px >= N - H && py < N - H) return { az: -45 - 90 * (py - G) / L, el: E * ((N - G) - px) / T, reg: 1, rho: 0 };
    if (py >= N - H && px >= H) return { az: 225 - 90 * ((N - G) - px) / L, el: E * ((N - G) - py) / T, reg: 2, rho: 0 };
    if (px < H && py >= H) return { az: 135 - 90 * ((N - G) - py) / L, el: E * (px - G) / T, reg: 3, rho: 0 };
    const dx = (px - N / 2) / RC * RT, dy = (py - N / 2) / RC * RT, r = Math.hypot(dx, dy);
    return { az: Math.atan2(-dx, -dy) / D2R, el: 90 - 2 * Math.atan(r) / D2R, reg: 4, rho: r };
  }

  /** Frame: direction -> pixel [x, y] (y down). region optional (0..4), otherwise chosen from the direction. */
  function frameForward(azDeg, elDeg, g, region) {
    const { N, E, G, L, T, RC, RT } = g;
    const a = ((azDeg + 180) % 360 + 360) % 360 - 180, a2 = ((azDeg % 360) + 360) % 360;
    if (region === undefined) {
      if (elDeg > E) region = 4;
      else { const q = (a2 + 45) % 360; region = q < 90 ? 0 : q < 180 ? 3 : q < 270 ? 2 : 1; }
    }
    const t = G + elDeg / E * T;
    if (region === 0) return [G + (45 - a) / 90 * L, t];
    if (region === 1) return [N - t, G + (-45 - a) / 90 * L];
    if (region === 2) return [(N - G) - (225 - a2) / 90 * L, N - t];
    if (region === 3) return [t, (N - G) - (135 - a2) / 90 * L];
    const r = Math.tan((90 - elDeg) * D2R / 2) / RT * RC;
    return [N / 2 - r * Math.sin(azDeg * D2R), N / 2 - r * Math.cos(azDeg * D2R)];
  }

  /** Disc: direction -> pixel [x, y] (y down). centre 'zenith' (default) or 'nadir'. */
  function discForward(azDeg, elDeg, size = 4096, skirtDeg = 0, centre = "zenith") {
    const nadir = centre === "nadir", e = nadir ? -elDeg : elDeg, sx = nadir ? 1 : -1;
    const rEdge = Math.tan((90 + skirtDeg) * D2R / 2);
    const r = Math.tan((90 - e) * D2R / 2) / rEdge;
    return [size * (0.5 + sx * r * Math.sin(azDeg * D2R) / 2), size * (0.5 - r * Math.cos(azDeg * D2R) / 2)];
  }

  /** Disc: pixel (x, y, y down) -> {az, el, rho}. centre 'zenith' (default) or 'nadir'. */
  function discInverse(px, py, size = 4096, skirtDeg = 0, centre = "zenith") {
    const nadir = centre === "nadir";
    const rEdge = Math.tan((90 + skirtDeg) * D2R / 2);
    const dx = (px / size * 2 - 1) * rEdge, dy = (py / size * 2 - 1) * rEdge, r = Math.hypot(dx, dy);
    const el = 90 - 2 * Math.atan(r) / D2R;
    return { az: Math.atan2(nadir ? dx : -dx, -dy) / D2R, el: nadir ? -el : el, rho: r };
  }

  /** Elevation range (deg) of a source from its aspect, as the spec infers it. null if it can't. */
  function elevationRangeFromAspect(width, height) {
    const a = width / height;
    if (Math.abs(a - 2) < 0.02) return { elTop: 90, elBottom: -90 };
    if (Math.abs(a - 4) < 0.04) return { elTop: 90, elBottom: 0 };
    return null;
  }

  function outputSuffix(layout, size, centre) {
    if (layout === "disc" && centre === "nadir") return `_nadirdisc${size}`;
    if (layout === "disc" && centre === "both") return `_fulldisc${size}`;
    return `_sky${layout === "disc" ? "disc" : "frame"}${size}`;
  }

  /**
   * Prepares a conversion. Builds the x-only rip-map of the source (about 1x
   * the source again in memory), then renderRows() fills output rows on demand.
   *
   * @param {Float32Array} src  interleaved, row 0 = top, `components` channels (3 RGB or 4 RGBA)
   * @param {number} width
   * @param {number} height
   * @param {number} components
   * @param {object} [o]  same options as the spec's equirectToSkyLayout
   *   (layout, size, elTop, elBottom, yawDeg, bandDeg, skirtDeg, minSamples, corners)
   */
  function createConverter(src, width, height, components, o = {}) {
    const layout = o.layout === "disc" ? "disc" : "frame";
    const N = o.size ?? 4096;
    let elTop = o.elTop, elBottom = o.elBottom;
    if (elTop === undefined || elBottom === undefined) {
      const r = elevationRangeFromAspect(width, height);
      if (!r) throw new Error(`Can't infer elevation range from ${width}x${height}; pass elTop/elBottom`);
      elTop = r.elTop;
      elBottom = r.elBottom;
    }
    const C = components;
    if (C !== 3 && C !== 4) throw new Error(`Expected 3 or 4 channels, got ${C}`);
    const yaw = o.yawDeg ?? 0, nsMin = Math.max(1, o.minSamples ?? 3);
    const corners = layout === "disc" ? (o.corners ?? "extend") : "extend";
    const skirt = o.skirtDeg ?? 0;
    const nadir = layout === "disc" && o.centre === "nadir";
    if (!(skirt >= 0 && skirt < 90)) throw new Error(`skirtDeg must be 0 to <90, got ${skirt}`);
    const g = layout === "frame" ? frameGeometry(N, o.bandDeg ?? 10) : null;
    // RGBA when the source has alpha or the disc corners are cut out to transparent
    // o.ignoreAlpha: treat a 4-channel source as opaque (its alpha is skipped)
    const useAlpha = C === 4 && !o.ignoreAlpha;
    const outComponents = useAlpha || corners === "transparent" ? 4 : 3;

    // ---- x-only rip-map (each level halves the width, wrapping)
    // o.sharedLevels: reuse another converter's rip-map of the same source
    const levels = o.sharedLevels || [{ w: width, d: src }];
    while (levels[levels.length - 1].w > 1) {
      const p = levels[levels.length - 1], pw = p.w, w = (pw + 1) >> 1, pd = p.d;
      const d = new Float32Array(w * height * C);
      for (let y = 0; y < height; y++) {
        const ro = y * pw * C, wo = y * w * C;
        for (let x = 0; x < w; x++) {
          const a = ro + 2 * x * C, b = ro + ((2 * x + 1) % pw) * C, q = wo + x * C;
          for (let c = 0; c < C; c++) d[q + c] = 0.5 * (pd[a + c] + pd[b + c]);
        }
      }
      levels.push({ w, d });
    }
    const maxLvl = levels.length - 1, acc = new Float64Array(4);

    function bilinear(lvl, u, y, wgt) {
      const Lv = levels[lvl], w = Lv.w, d = Lv.d;
      const fx = (((u % 1) + 1) % 1) * w - 0.5, fy = Math.min(Math.max(y - 0.5, 0), height - 1);
      const x0f = Math.floor(fx), y0 = Math.floor(fy), y1 = Math.min(y0 + 1, height - 1);
      const tx = fx - x0f, ty = fy - y0, x0 = ((x0f % w) + w) % w, x1 = (x0 + 1) % w;
      const r0 = y0 * w * C, r1 = y1 * w * C;
      const a0 = r0 + x0 * C, a1 = r0 + x1 * C, b0 = r1 + x0 * C, b1 = r1 + x1 * C;
      for (let c = 0; c < C; c++) {
        const a = d[a0 + c] * (1 - tx) + d[a1 + c] * tx;
        const b = d[b0 + c] * (1 - tx) + d[b1 + c] * tx;
        acc[c] += wgt * (a * (1 - ty) + b * ty);
      }
    }
    function sample(u, y, footX, wgt) {
      const lod = Math.min(Math.log2(Math.max(footX, 1)), maxLvl), l0 = Math.floor(lod), t = lod - l0;
      if (t < 1e-6 || l0 >= maxLvl) bilinear(l0, u, y, wgt);
      else { bilinear(l0, u, y, wgt * (1 - t)); bilinear(l0 + 1, u, y, wgt * t); }
    }

    const yPerDeg = height / (elTop - elBottom), xPerDeg = width / 360;
    const rEdge = Math.tan((90 + skirt) * D2R / 2), pxDisc = 2 * rEdge / N; // disc only

    // pixel -> direction, written into a reused object (no allocation in the hot loop)
    const loc = { az: 0, el: 0, rho: 0, inside: true, fAz: 0, fEl: 0 };
    function locate(px, py) {
      if (g) {
        const { N: n, E, H, G, L, T, RC, RT } = g;
        let reg = 4;
        if (py < H && px < n - H) { loc.az = 45 - 90 * (px - G) / L; loc.el = E * (py - G) / T; reg = 0; }
        else if (px >= n - H && py < n - H) { loc.az = -45 - 90 * (py - G) / L; loc.el = E * ((n - G) - px) / T; reg = 1; }
        else if (py >= n - H && px >= H) { loc.az = 225 - 90 * ((n - G) - px) / L; loc.el = E * ((n - G) - py) / T; reg = 2; }
        else if (px < H && py >= H) { loc.az = 135 - 90 * ((n - G) - py) / L; loc.el = E * (px - G) / T; reg = 3; }
        if (reg < 4) {
          loc.rho = 0;
          loc.fAz = 90 / L;
          loc.fEl = E / T;
        } else {
          const dx = (px - n / 2) / RC * RT, dy = (py - n / 2) / RC * RT, r = Math.hypot(dx, dy);
          loc.az = Math.atan2(-dx, -dy) / D2R;
          loc.el = 90 - 2 * Math.atan(r) / D2R;
          loc.rho = r;
          const ps = RT / RC, rc = Math.max(r, ps * 0.5);
          loc.fAz = ps / rc / D2R;
          loc.fEl = ps * 2 / (1 + rc * rc) / D2R;
        }
        loc.inside = true;
        return loc;
      }
      const dx = (px / N * 2 - 1) * rEdge, dy = (py / N * 2 - 1) * rEdge, r = Math.hypot(dx, dy);
      const rc = Math.max(r, pxDisc * 0.5);
      loc.az = Math.atan2(nadir ? dx : -dx, -dy) / D2R;
      loc.el = 90 - 2 * Math.atan(r) / D2R;
      if (nadir) loc.el = -loc.el;
      loc.rho = r;
      loc.inside = r <= rEdge;
      loc.fAz = pxDisc / rc / D2R;
      loc.fEl = pxDisc * 2 / (1 + rc * rc) / D2R;
      return loc;
    }

    /**
     * Renders output rows [row0, row1) into `out` (interleaved, outComponents
     * channels, row row0 at offset 0). Values are never clamped.
     */
    function renderRows(row0, row1, out) {
      const OC = outComponents;
      for (let row = row0; row < row1; row++) {
        for (let col = 0; col < N; col++) {
          locate(col + 0.5, row + 0.5);
          const fxTotal = loc.fAz * xPerDeg, fyTotal = loc.fEl * yPerDeg;
          const nsx = nsMin, nsy = Math.min(16, Math.max(nsMin, Math.ceil(fyTotal)));
          const fxSub = fxTotal / nsx, wgt = 1 / (nsx * nsy);
          acc[0] = acc[1] = acc[2] = acc[3] = 0;
          let cover = 0;
          for (let sy = 0; sy < nsy; sy++) {
            for (let sx = 0; sx < nsx; sx++) {
              locate(col + (sx + 0.5) / nsx, row + (sy + 0.5) / nsy);
              if (!loc.inside && corners !== "extend") continue;
              cover += wgt;
              sample((loc.az - yaw) / 360 + 0.5, (elTop - loc.el) * yPerDeg, fxSub, wgt);
            }
          }
          // a source without alpha counts as alpha 1 wherever it was sampled
          const alpha = useAlpha ? acc[3] : cover;
          const q = ((row - row0) * N + col) * OC;
          if (corners === "extend") {
            out[q] = acc[0]; out[q + 1] = acc[1]; out[q + 2] = acc[2];
            if (OC === 4) out[q + 3] = alpha;
          } else if (corners === "black") {
            out[q] = acc[0]; out[q + 1] = acc[1]; out[q + 2] = acc[2];
            if (OC === 4) out[q + 3] = alpha + (1 - cover);
          } else {
            if (cover > 0) { out[q] = acc[0] / cover; out[q + 1] = acc[1] / cover; out[q + 2] = acc[2] / cover; }
            else { out[q] = out[q + 1] = out[q + 2] = 0; }
            out[q + 3] = alpha;
          }
        }
      }
    }

    return { size: N, layout, centre: nadir ? "nadir" : "zenith", outComponents, levels, elTop, elBottom, geometry: g, renderRows };
  }

  /**
   * The way back: a stereographic disc (as made by layout 'disc') -> equirect.
   * renderRows() fills output rows on demand, like createConverter.
   *
   * @param {Float32Array} src  interleaved square disc, row 0 = top, `components` channels (3 or 4)
   * @param {number} size       the disc's width = height
   * @param {number} components
   * @param {object} [o]
   *   centre 'zenith'|'nadir', skirtDeg, yawDeg: as used for the disc
   *   width, height: equirect size (default 2*size x size)
   *   elTop, elBottom: elevation range of the equirect rows (default 90..-90)
   *   maxSamples: per axis cap on the supersampling (default 8)
   * Pixels the disc doesn't cover (beyond its edge) get alpha 0; the output has
   * 4 channels whenever some do, or the source has alpha.
   */
  function createDiscToEquirect(src, size, components, o = {}) {
    const C = components;
    if (C !== 3 && C !== 4) throw new Error(`Expected 3 or 4 channels, got ${C}`);
    const N = size, nadir = o.centre === "nadir", skirt = o.skirtDeg ?? 0, yaw = o.yawDeg ?? 0;
    if (!(skirt >= 0 && skirt < 90)) throw new Error(`skirtDeg must be 0 to <90, got ${skirt}`);
    const W = o.width ?? 2 * N, H = o.height ?? N;
    const elTop = o.elTop ?? 90, elBottom = o.elBottom ?? -90, maxS = Math.max(1, o.maxSamples ?? 8);
    const useAlpha = C === 4 && !o.ignoreAlpha;
    // the disc covers el >= -skirt (zenith) or el <= +skirt (nadir)
    const covered = (el) => (nadir ? el <= skirt + 1e-9 : el >= -skirt - 1e-9);
    const partial = !(covered(elTop) && covered(elBottom));
    const outComponents = useAlpha || partial ? 4 : 3;
    const rEdge = Math.tan((90 + skirt) * D2R / 2), half = N / 2, sx = nadir ? 1 : -1;
    const acc = new Float64Array(4);
    // direction -> disc pixel, written into pt (no allocation)
    const pt = [0, 0];
    function project(az, el) {
      const e = nadir ? -el : el;
      const r = Math.tan((90 - e) * D2R / 2) / rEdge * half, a = az * D2R;
      pt[0] = half + sx * r * Math.sin(a);
      pt[1] = half - r * Math.cos(a);
    }
    function bilinear(x, y, wgt) {
      const fx = Math.min(Math.max(x - 0.5, 0), N - 1), fy = Math.min(Math.max(y - 0.5, 0), N - 1);
      const x0 = Math.floor(fx), y0 = Math.floor(fy), x1 = Math.min(x0 + 1, N - 1), y1 = Math.min(y0 + 1, N - 1);
      const tx = fx - x0, ty = fy - y0;
      const a0 = (y0 * N + x0) * C, a1 = (y0 * N + x1) * C, b0 = (y1 * N + x0) * C, b1 = (y1 * N + x1) * C;
      for (let c = 0; c < C; c++) {
        const a = src[a0 + c] * (1 - tx) + src[a1 + c] * tx;
        const b = src[b0 + c] * (1 - tx) + src[b1 + c] * tx;
        acc[c] += wgt * (a * (1 - ty) + b * ty);
      }
    }
    const dAz = 360 / W, dEl = (elTop - elBottom) / H;

    function renderRows(row0, row1, out) {
      const OC = outComponents;
      for (let row = row0; row < row1; row++) {
        const elC = elTop - (row + 0.5) * dEl;
        for (let col = 0; col < W; col++) {
          const azC = (col + 0.5) * dAz - 180 + yaw;
          // footprint of this output pixel in disc pixels, per axis
          project(azC, elC); const px = pt[0], py = pt[1];
          project(azC + dAz, elC); const fx = Math.hypot(pt[0] - px, pt[1] - py);
          project(azC, Math.max(elC - dEl, -90)); const fy = Math.hypot(pt[0] - px, pt[1] - py);
          const nsx = Math.min(maxS, Math.max(1, Math.ceil(fx))), nsy = Math.min(maxS, Math.max(1, Math.ceil(fy)));
          const wgt = 1 / (nsx * nsy);
          acc[0] = acc[1] = acc[2] = acc[3] = 0;
          let cover = 0;
          for (let j = 0; j < nsy; j++) {
            const el = elTop - (row + (j + 0.5) / nsy) * dEl;
            if (!covered(el)) continue;
            for (let i = 0; i < nsx; i++) {
              project((col + (i + 0.5) / nsx) * dAz - 180 + yaw, el);
              bilinear(pt[0], pt[1], wgt);
              cover += wgt;
            }
          }
          const q = ((row - row0) * W + col) * OC;
          if (cover > 0) { out[q] = acc[0] / cover; out[q + 1] = acc[1] / cover; out[q + 2] = acc[2] / cover; }
          else { out[q] = out[q + 1] = out[q + 2] = 0; }
          if (OC === 4) out[q + 3] = useAlpha ? acc[3] : cover;
        }
      }
    }
    return { width: W, height: H, outComponents, centre: nadir ? "nadir" : "zenith", renderRows };
  }

  /**
   * Full stereographic: the zenith disc (left) and the nadir disc (right) side
   * by side in one (2*size) x size image. Same options as createConverter's
   * disc layout (skirtDeg applies to both). Needs a full equirect.
   */
  function createDualDiscConverter(src, width, height, components, o = {}) {
    const z = createConverter(src, width, height, components, { ...o, layout: "disc", centre: "zenith" });
    const n = createConverter(src, width, height, components, { ...o, layout: "disc", centre: "nadir", sharedLevels: z.levels });
    const N = z.size, OC = z.outComponents;
    let tz = null, tn = null;
    function renderRows(row0, row1, out) {
      const rows = row1 - row0, len = rows * N * OC;
      if (!tz || tz.length < len) { tz = new Float32Array(len); tn = new Float32Array(len); }
      z.renderRows(row0, row1, tz);
      n.renderRows(row0, row1, tn);
      for (let r = 0; r < rows; r++) {
        out.set(tz.subarray(r * N * OC, (r + 1) * N * OC), r * 2 * N * OC);
        out.set(tn.subarray(r * N * OC, (r + 1) * N * OC), (r * 2 + 1) * N * OC);
      }
    }
    return { width: 2 * N, height: N, size: N, layout: "disc", centre: "both", outComponents: OC, elTop: z.elTop, elBottom: z.elBottom, renderRows };
  }

  /**
   * The way back from a side-by-side image (zenith disc left, nadir disc
   * right, each size x size): el >= 0 rows come from the zenith disc, the rest
   * from the nadir disc. Options as createDiscToEquirect (without centre).
   * Always 3 channels when the source is RGB: every direction is covered.
   */
  function createDualDiscToEquirect(src, size, components, o = {}) {
    const C = components, N = size;
    const left = new Float32Array(N * N * C), right = new Float32Array(N * N * C);
    for (let y = 0; y < N; y++) {
      left.set(src.subarray((y * 2 * N) * C, (y * 2 * N + N) * C), y * N * C);
      right.set(src.subarray((y * 2 * N + N) * C, (y * 2 + 2) * N * C), y * N * C);
    }
    const z = createDiscToEquirect(left, N, C, { ...o, centre: "zenith" });
    const n = createDiscToEquirect(right, N, C, { ...o, centre: "nadir" });
    const W = z.width, H = z.height, elTop = o.elTop ?? 90, elBottom = o.elBottom ?? -90;
    const useAlpha = C === 4 && !o.ignoreAlpha, OC = useAlpha ? 4 : 3, ZC = z.outComponents, NC = n.outComponents;
    const rowZ = new Float32Array(W * ZC), rowN = new Float32Array(W * NC);
    function renderRows(row0, row1, out) {
      for (let row = row0; row < row1; row++) {
        const el = elTop - (row + 0.5) * (elTop - elBottom) / H;
        const fromZ = el >= 0, buf = fromZ ? rowZ : rowN, BC = fromZ ? ZC : NC;
        (fromZ ? z : n).renderRows(row, row + 1, buf);
        const base = (row - row0) * W * OC;
        for (let x = 0; x < W; x++) {
          for (let c = 0; c < OC; c++) out[base + x * OC + c] = buf[x * BC + c];
        }
      }
    }
    return { width: W, height: H, outComponents: OC, centre: "both", renderRows };
  }

  /** Reference-compatible one-shot call: RGBA Float32Array in, RGBA size*size*4 out. */
  function equirectToSkyLayout(src, width, height, o = {}) {
    const conv = createConverter(src, width, height, 4, o);
    const N = conv.size, out = new Float32Array(N * N * 4);
    const rowBuf = new Float32Array(N * 4);
    for (let row = 0; row < N; row++) {
      conv.renderRows(row, row + 1, rowBuf);
      out.set(rowBuf, row * N * 4);
      if (o.onRow) o.onRow(row + 1, N);
    }
    return out;
  }

  const api = {
    frameGeometry, frameInverse, frameForward, discForward, discInverse,
    elevationRangeFromAspect, outputSuffix, createConverter, createDiscToEquirect, createDualDiscConverter, createDualDiscToEquirect, equirectToSkyLayout
  };
  root.SkyLayout = api;
  if (typeof module !== "undefined" && module.exports) module.exports = api;
})(typeof globalThis !== "undefined" ? globalThis : this);
