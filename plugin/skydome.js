// ---------- Convert to Sky Dome ----------
// DOME > CONVERT in the tool row. Converts the active equirect document
// (visible layers composite, never modified) into a new square document in
// the Frame (default) or Disc sky-dome layout, using plugin/skylayout.js,
// per SKYDOME_LAYOUT_CONVERSION_SPEC_v2.md.
//
// Loaded after index.js and skylayout.js; reuses index.js globals (log,
// describeError, showToast, equirectLatSpan, halfEquirect).
// Wrapped in a function so its consts don't collide with index.js's.
(function () {
  const { app, imaging, core, action, constants } = require("photoshop");
  const SL = globalThis.SkyLayout;

  const SKYDOME_BUILD = "2026-12-29 skydome-v2.9 full disc (zenith + nadir side by side)";
  const SETTINGS_KEY = "mooncloud.skyDome.v1";
  const DEFAULTS = { layout: "frame", size: 4096, yawDeg: 0, bandDeg: 10, minSamples: 3, skirtDeg: 0, corners: "extend", centre: "zenith" };
  const SIZES = [2048, 4096, 8192];
  // disc centre: "zenith", "nadir" or "both" (full: zenith | nadir side by side, 2:1)
  const centreOf = (v) => (v === "nadir" || v === "both" ? v : "zenith");
  const needsGround = (centre) => centre === "nadir" || centre === "both";
  const READ_BAND_BYTES = 64 * 1024 * 1024; // source rows read per getPixels
  const WRITE_BAND_ROWS = 64; // output rows rendered per putPixels
  const U16_ONE = 32768; // Photoshop's 16-bit white

  // ---- remembered settings (plugin-wide, last used). Stored in the
  // plugin's data folder (localStorage isn't reliable in UXP), with
  // localStorage as a fallback.
  const SETTINGS_FILE = "skydome-settings.json";
  async function loadSettings() {
    let s = null;
    try {
      const folder = await require("uxp").storage.localFileSystem.getDataFolder();
      const entry = await folder.getEntry(SETTINGS_FILE);
      s = JSON.parse(await entry.read());
    } catch (err) {
      try {
        s = JSON.parse(localStorage.getItem(SETTINGS_KEY) || "null");
      } catch (e) {
        s = null;
      }
    }
    return { ...DEFAULTS, ...(s && typeof s === "object" ? s : {}) };
  }
  async function saveSettings(s) {
    try {
      const folder = await require("uxp").storage.localFileSystem.getDataFolder();
      const file = await folder.createFile(SETTINGS_FILE, { overwrite: true });
      await file.write(JSON.stringify(s));
      return;
    } catch (err) {
      log("sky dome: couldn't save settings to the data folder: " + describeError(err), true);
    }
    try {
      localStorage.setItem(SETTINGS_KEY, JSON.stringify(s));
    } catch (err) {
      // nothing else to try
    }
  }

  // ---- sRGB transfer for 8/16-bit documents (32-bit is linear already)
  function srgbToLinear(v) {
    return v <= 0.04045 ? v / 12.92 : Math.pow((v + 0.055) / 1.055, 2.4);
  }
  function linearToSrgb(v) {
    return v <= 0.0031308 ? v * 12.92 : 1.055 * Math.pow(v, 1 / 2.4) - 0.055;
  }
  // linear 0..1 -> encoded integer, through a 4096-step table plus lerp
  const ENC_STEPS = 4096;
  let encTable = null;
  function encodeTable() {
    if (!encTable) {
      encTable = new Float64Array(ENC_STEPS + 1);
      for (let i = 0; i <= ENC_STEPS; i++) encTable[i] = linearToSrgb(i / ENC_STEPS);
    }
    return encTable;
  }

  // ---- what the source is and how it maps to elevation
  function describeSource(doc) {
    const W = Math.round(doc.width), H = Math.round(doc.height);
    const depth = doc.bitsPerChannel === constants.BitsPerChannelType.THIRTYTWO ? 32
      : doc.bitsPerChannel === constants.BitsPerChannelType.SIXTEEN ? 16 : 8;
    const half = typeof halfEquirect !== "undefined" && !!halfEquirect;
    const latSpanDeg = equirectLatSpan(W, H) * 180 / Math.PI;
    // like the EXR export and the preview, a taller than 2:1 document uses its top 2:1
    const rows = half ? H : Math.min(H, Math.round(W / 2));
    const problems = [];
    if (doc.mode !== constants.DocumentMode.RGB) problems.push("The document must be in RGB mode.");
    if (!half && W / H > 4.04) problems.push(`${W}x${H} is wider than 4:1; it doesn't look like an equirect.`);
    const range = SL.elevationRangeFromAspect(W, rows);
    const note = half ? "half equirect (viewer Half toggle)"
      : range ? (range.elBottom === 0 ? "half equirect (4:1)" : "full equirect (2:1)")
      : `non-standard ${(W / H).toFixed(2)}:1, top-anchored`;
    return {
      width: W, height: H, rows, depth, half,
      elTop: 90, elBottom: 90 - latSpanDeg,
      note, problems,
      baseName: String(doc.name || doc.title || "sky").replace(/\.[^.]+$/, "")
    };
  }

  function fmtDeg(v) {
    return `${v > 0 ? "+" : ""}${Math.round(v * 10) / 10}°`;
  }

  // ---- dialog
  function setToggle(groupId, value) {
    const group = document.getElementById(groupId);
    if (!group) return;
    for (const el of group.querySelectorAll(".sdopt")) {
      if (el.getAttribute("data-value") === String(value)) el.classList.add("on");
      else el.classList.remove("on");
    }
  }
  function readToggle(groupId) {
    const on = document.querySelector(`#${groupId} .sdopt.on`);
    return on ? on.getAttribute("data-value") : null;
  }
  function numberField(id, fallback, min, max) {
    const el = document.getElementById(id);
    const v = parseFloat(el && el.value);
    if (!Number.isFinite(v)) return fallback;
    return Math.min(max, Math.max(min, v));
  }

  async function showSkyDomeDialog(src) {
    const dlg = document.getElementById("skyDomeDialog");
    const s = await loadSettings();
    if (!dlg || typeof dlg.uxpShowModal !== "function") return s;

    document.getElementById("sdSource").textContent =
      `${src.baseName}: ${src.width}x${src.height}, ${src.depth}-bit, ${src.note}, el ${fmtDeg(src.elTop)} to ${fmtDeg(src.elBottom)}` +
      (src.rows < src.height ? ` (top ${src.rows} rows)` : "");
    setToggle("sdLayout", s.layout);
    setToggle("sdSize", s.size);
    setToggle("sdCorners", s.corners);
    setToggle("sdCentre", centreOf(s.centre));
    document.getElementById("sdYaw").value = String(s.yawDeg);
    document.getElementById("sdBand").value = String(s.bandDeg);
    document.getElementById("sdSamples").value = String(s.minSamples);
    document.getElementById("sdSkirt").value = String(s.skirtDeg);

    const refresh = () => {
      const layout = readToggle("sdLayout") || "frame";
      const size = parseInt(readToggle("sdSize"), 10) || 4096;
      document.getElementById("sdFrameOpts").hidden = layout !== "frame";
      document.getElementById("sdDiscOpts").hidden = layout !== "disc";
      document.getElementById("sdCentreOpts").hidden = layout !== "disc";
      const hint = document.getElementById("sdLayoutHint");
      if (hint) hint.textContent = layout === "disc"
        ? "Disc: stereographic, zenith or nadir in the centre, or both side by side"
        : "Frame: 4 horizon strips + cap, most detail at the horizon";
      const centre = readToggle("sdCentre") || "zenith";
      document.getElementById("sdOutName").textContent = src.baseName + SL.outputSuffix(layout, size, centre) +
        (layout === "disc" && centre === "both" ? `  (${2 * size}x${size})` : "") +
        (layout === "disc" && needsGround(centre) && src.elBottom > -1 ? "  (needs a full equirect: this source has no ground)" : "");
    };
    for (const groupId of ["sdLayout", "sdSize", "sdCorners", "sdCentre"]) {
      for (const el of document.querySelectorAll(`#${groupId} .sdopt`)) {
        el.onclick = () => {
          setToggle(groupId, el.getAttribute("data-value"));
          refresh();
        };
      }
    }
    const adv = document.getElementById("sdAdvanced");
    const advLink = document.getElementById("sdAdvancedToggle");
    adv.hidden = true;
    advLink.textContent = "show advanced";
    advLink.onclick = () => {
      adv.hidden = !adv.hidden;
      advLink.textContent = adv.hidden ? "show advanced" : "hide advanced";
    };
    document.getElementById("sdReset").onclick = () => {
      setToggle("sdLayout", DEFAULTS.layout);
      setToggle("sdSize", DEFAULTS.size);
      setToggle("sdCorners", DEFAULTS.corners);
      setToggle("sdCentre", DEFAULTS.centre);
      document.getElementById("sdYaw").value = String(DEFAULTS.yawDeg);
      document.getElementById("sdBand").value = String(DEFAULTS.bandDeg);
      document.getElementById("sdSamples").value = String(DEFAULTS.minSamples);
      document.getElementById("sdSkirt").value = String(DEFAULTS.skirtDeg);
      refresh();
    };
    refresh();

    const result = await dlg.uxpShowModal({ title: "Convert to Sky Dome", resize: "none" });
    if (result !== "convert") return null;
    const out = {
      layout: readToggle("sdLayout") === "disc" ? "disc" : "frame",
      size: parseInt(readToggle("sdSize"), 10) || DEFAULTS.size,
      yawDeg: numberField("sdYaw", DEFAULTS.yawDeg, -360, 360),
      bandDeg: numberField("sdBand", DEFAULTS.bandDeg, 1, 45),
      minSamples: Math.round(numberField("sdSamples", DEFAULTS.minSamples, 1, 8)),
      skirtDeg: numberField("sdSkirt", DEFAULTS.skirtDeg, 0, 85),
      corners: ["extend", "black", "transparent"].includes(readToggle("sdCorners")) ? readToggle("sdCorners") : "extend",
      centre: centreOf(readToggle("sdCentre"))
    };
    if (!SIZES.includes(out.size)) out.size = DEFAULTS.size;
    await saveSettings(out);
    return out;
  }

  // ---- new output document, same depth and profile as the source.
  // app.documents.add() can resolve to null instead of throwing (seen on Mac
  // when the profile isn't installed), so retry without the profile, then
  // fall back to batchPlay "make" (same approach as createExportDoc).
  async function createDomeDoc(name, size, depth, profile, height) {
    const width = size;
    height = height || size;
    const base = { name, width, height, resolution: 72, mode: "RGBColorMode", fill: "transparent", depth };
    const attempts = profile ? [{ ...base, profile }, base] : [base];
    for (const opts of attempts) {
      try {
        const doc = await app.documents.add(opts);
        if (doc) return doc;
        log(`sky dome: documents.add returned null (profile: ${opts.profile || "default"})`, true);
      } catch (err) {
        log(`sky dome: documents.add failed (profile: ${opts.profile || "default"}): ${describeError(err)}`, true);
      }
    }
    const countBefore = app.documents.length;
    await action.batchPlay(
      [{
        _obj: "make",
        new: {
          _obj: "document",
          name,
          mode: { _class: "RGBColorMode" },
          width: { _unit: "pixelsUnit", _value: width },
          height: { _unit: "pixelsUnit", _value: height },
          resolution: { _unit: "densityUnit", _value: 72 },
          depth,
          fill: { _enum: "fill", _value: "transparent" }
        }
      }],
      { synchronousExecution: true, dialogOptions: "dontDisplay" }
    );
    const doc = app.activeDocument;
    if (!doc || app.documents.length <= countBefore || doc.width !== width || doc.height !== height) {
      throw new Error("Photoshop couldn't create the new document");
    }
    return doc;
  }

  // Reads the visible composite rows [0, rows) as linear float, 3 or 4
  // channels. 8/16-bit values are decoded from sRGB; 32-bit are taken as is.
  async function readSource(doc, src, executionContext, progress) {
    const W = src.width, rows = src.rows, depth = src.depth;
    const bandRows = Math.max(1, Math.floor(READ_BAND_BYTES / (W * 4 * 4)));
    let data = null, comps = 0, lut = null;
    if (depth === 8) {
      lut = new Float32Array(256);
      for (let i = 0; i < 256; i++) lut[i] = srgbToLinear(i / 255);
    } else if (depth === 16) {
      lut = new Float32Array(U16_ONE + 1);
      for (let i = 0; i <= U16_ONE; i++) lut[i] = srgbToLinear(i / U16_ONE);
    }
    const alphaScale = depth === 8 ? 1 / 255 : depth === 16 ? 1 / U16_ONE : 1;
    for (let top = 0; top < rows; top += bandRows) {
      if (executionContext.isCancelled) throw new Error("cancelled");
      const bottom = Math.min(rows, top + bandRows);
      const result = await imaging.getPixels({
        documentID: doc.id,
        sourceBounds: { left: 0, top, right: W, bottom },
        componentSize: depth,
        colorSpace: "RGB"
      });
      const img = result.imageData;
      const band = await img.getData();
      const c = img.components;
      if (img.width !== W || img.height !== bottom - top) {
        if (typeof img.dispose === "function") img.dispose();
        throw new Error(`getPixels returned ${img.width}x${img.height} for rows ${top}-${bottom}, expected ${W}x${bottom - top}`);
      }
      if (typeof img.dispose === "function") img.dispose();
      if (!data) {
        comps = c;
        if (comps !== 3 && comps !== 4) throw new Error(`unexpected ${comps} channels from Photoshop`);
        try {
          data = new Float32Array(W * rows * comps);
        } catch (err) {
          throw new Error(`not enough memory for a ${W}x${rows} float copy of the source (${Math.round(W * rows * comps * 4 / 1048576)} MB)`);
        }
      } else if (c !== comps) {
        throw new Error(`Photoshop returned ${c} channels for rows ${top}-${bottom}, ${comps} before`);
      }
      const off = top * W * comps, n = (bottom - top) * W * comps;
      if (!lut) {
        data.set(band.subarray ? band.subarray(0, n) : band, off);
      } else {
        for (let i = 0; i < n; i++) {
          data[off + i] = comps === 4 && i % 4 === 3 ? band[i] * alphaScale : lut[band[i]];
        }
      }
      progress(bottom / rows);
    }
    return { data, components: comps };
  }

  // min / mean / max per channel over a strided sample, for the log
  function channelStats(data, comps) {
    const n = data.length / comps, step = Math.max(1, Math.floor(n / 200000));
    const lo = [], hi = [], sum = [];
    for (let c = 0; c < comps; c++) { lo[c] = Infinity; hi[c] = -Infinity; sum[c] = 0; }
    let count = 0, bad = 0;
    for (let i = 0; i < n; i += step) {
      for (let c = 0; c < comps; c++) {
        const v = data[i * comps + c];
        if (!Number.isFinite(v)) { bad++; continue; }
        if (v < lo[c]) lo[c] = v;
        if (v > hi[c]) hi[c] = v;
        sum[c] += v;
      }
      count++;
    }
    const f = (v) => (Math.abs(v) >= 100 ? v.toFixed(0) : v.toPrecision(3));
    return "RGBA".slice(0, comps).split("").map((ch, c) => `${ch} ${f(lo[c])}/${f(sum[c] / count)}/${f(hi[c])}`).join(", ") + (bad ? `, ${bad} non-finite` : "");
  }

  // Converts rendered linear floats to the output document's depth.
  function encodeBand(floats, depth, comps) {
    if (depth === 32) return floats;
    const max = depth === 8 ? 255 : U16_ONE;
    const out = depth === 8 ? new Uint8Array(floats.length) : new Uint16Array(floats.length);
    const t = encodeTable();
    for (let i = 0; i < floats.length; i++) {
      let v = floats[i];
      if (!(v > 0)) v = 0; // also NaN
      else if (v >= 1) v = 1;
      else if (!(comps === 4 && i % 4 === 3)) {
        const f = v * ENC_STEPS, k = Math.floor(f);
        v = t[k] + (t[k + 1] - t[k]) * (f - k);
      }
      out[i] = Math.round(v * max);
    }
    return out;
  }

  // Renders rows with renderRows(r0, r1, floats) and writes them band by band
  // into outLayer (W x H, OC channels, at `depth`). Returns ms spent writing.
  // The whole result is also kept (in the output's own type) so it can be
  // written in one go if Photoshop drops the earlier bands: putPixels
  // replaces the layer's whole content by default, which left only the last
  // band in Nic's first test. replace: false is the band fix.
  async function writeResult(outDoc, outLayer, W, H, OC, depth, renderRows, executionContext, progress) {
    const floats = new Float32Array(WRITE_BAND_ROWS * W * OC);
    let full = null;
    try {
      full = depth === 32 ? new Float32Array(W * H * OC)
        : depth === 16 ? new Uint16Array(W * H * OC) : new Uint8Array(W * H * OC);
    } catch (err) {
      log(`sky dome: no memory for a full-size copy (${W}x${H}), writing bands only`, true);
    }
    const putBuffer = async (buf, top, rows, replace) => {
      const imgData = await imaging.createImageDataFromBuffer(buf, {
        width: W, height: rows, components: OC, componentSize: depth, colorSpace: "RGB"
      });
      try {
        await imaging.putPixels({
          documentID: outDoc.id, layerID: outLayer.id, imageData: imgData,
          targetBounds: { left: 0, top }, replace
        });
      } finally {
        if (typeof imgData.dispose === "function") imgData.dispose();
      }
    };
    let putMs = 0, firstRow = OC === 3 ? 0 : -1, lastRow = OC === 3 ? H - 1 : -1;
    for (let r0 = 0; r0 < H; r0 += WRITE_BAND_ROWS) {
      if (executionContext.isCancelled) throw new Error("cancelled");
      const r1 = Math.min(H, r0 + WRITE_BAND_ROWS);
      const view = floats.subarray(0, (r1 - r0) * W * OC);
      renderRows(r0, r1, view);
      if (OC === 4) {
        // rows with any visible pixel, to know which layer bounds to expect
        for (let r = r0; r < r1; r++) {
          const base = (r - r0) * W * 4;
          for (let x = 3; x < W * 4; x += 4) {
            if (view[base + x] > 0.002) { if (firstRow < 0) firstRow = r; lastRow = r; break; }
          }
        }
      }
      if (r0 === 0 || r1 === H) log(`sky dome: rows ${r0}-${r1} rendered, stats ${channelStats(view, OC)}`);
      const tp = Date.now();
      const buf = encodeBand(view, depth, OC);
      if (full) full.set(buf, r0 * W * OC);
      await putBuffer(buf, r0, r1 - r0, false);
      putMs += Date.now() - tp;
      progress(r1 / H);
    }
    // Check the bands all landed: the layer must span every row that has
    // visible pixels (all of them for RGB).
    let bounds = null;
    try {
      const lb = outLayer.bounds;
      bounds = { top: Math.round(lb.top), bottom: Math.round(lb.bottom), left: Math.round(lb.left), right: Math.round(lb.right) };
    } catch (err) {
      bounds = null;
    }
    log(`sky dome: layer bounds after band writes ${bounds ? JSON.stringify(bounds) : "unknown"}, visible rows ${firstRow}-${lastRow + 1}`);
    if (bounds && firstRow >= 0 && (bounds.top > firstRow + 1 || bounds.bottom < lastRow)) {
      if (!full) throw new Error(`only rows ${bounds.top}-${bounds.bottom} of ${H} were written and there's no memory to retry`);
      log("sky dome: Photoshop kept only part of the bands, writing the whole image in one go", true);
      const tp = Date.now();
      await putBuffer(full, 0, H, true);
      putMs += Date.now() - tp;
    }
    full = null;
    // read back the middle row of the result, to show in the log what landed
    try {
      const rb = await imaging.getPixels({
        documentID: outDoc.id, layerID: outLayer.id,
        sourceBounds: { left: 0, top: H >> 1, right: W, bottom: (H >> 1) + 1 }, componentSize: 32
      });
      const rd = await rb.imageData.getData();
      log(`sky dome: read back middle row: ${rb.imageData.components} channels, stats ${channelStats(rd, rb.imageData.components)}`);
      if (typeof rb.imageData.dispose === "function") rb.imageData.dispose();
    } catch (err) {
      log("sky dome: couldn't read back the result: " + describeError(err), true);
    }
    return putMs;
  }

  async function convertToSkyDome() {
    if (!SL) throw new Error("skylayout.js didn't load");
    if (app.documents.length === 0) throw new Error("No active document open");
    const srcDoc = app.activeDocument;
    const src = describeSource(srcDoc);
    if (src.problems.length) {
      src.problems.forEach((p) => log("sky dome check: " + p, true));
      await app.showAlert("Can't convert this document:\n\n• " + src.problems.join("\n• "));
      return;
    }
    const opts = await showSkyDomeDialog(src);
    if (!opts) {
      log("sky dome: cancelled");
      return;
    }
    if (opts.layout === "disc" && needsGround(opts.centre) && src.elBottom > -1) {
      const msg = `A ${opts.centre === "both" ? "full (zenith + nadir)" : "nadir"} disc needs the ground: this source only goes down to ${fmtDeg(src.elBottom)} (${src.note}). Use a full 2:1 equirect, or Zenith.`;
      log("sky dome check: " + msg, true);
      await app.showAlert(msg);
      return;
    }
    const outName = src.baseName + SL.outputSuffix(opts.layout, opts.size, opts.centre);
    log(`sky dome: ${src.baseName} ${src.width}x${src.rows} (${src.depth}-bit, el ${src.elTop}..${src.elBottom.toFixed(1)}) -> ` +
      `${outName} (${opts.layout}, yaw ${opts.yawDeg}, ` +
      (opts.layout === "frame" ? `band ${opts.bandDeg}` : `${opts.centre} centre, skirt ${opts.skirtDeg}, corners ${opts.corners}`) +
      `, minSamples ${opts.minSamples})`);

    let outDoc = null, outW = opts.size;
    const t0 = Date.now();
    const times = {};
    await core.executeAsModal(async (executionContext) => {
      const report = (value, phase) => executionContext.reportProgress({ value, commandName: `Convert to Sky Dome: ${phase}` });
      try {
        // 1. read (0-10%)
        report(0, "reading source");
        let t = Date.now();
        const source = await readSource(srcDoc, src, executionContext, (f) => report(0.1 * f, "reading source"));
        times.read = Date.now() - t;

        // 2. rip-map (10-15%)
        report(0.1, "preparing");
        t = Date.now();
        const dual = opts.layout === "disc" && opts.centre === "both";
        const conv = (dual ? SL.createDualDiscConverter : SL.createConverter)(source.data, src.width, src.rows, source.components, {
          layout: opts.layout, size: opts.size, elTop: src.elTop, elBottom: src.elBottom,
          yawDeg: opts.yawDeg, bandDeg: opts.bandDeg, skirtDeg: opts.skirtDeg, centre: opts.centre,
          minSamples: opts.minSamples, corners: opts.corners,
          // Sky only: write RGB like the EXR export does. A composite's alpha
          // isn't needed and a 4-channel write is one more thing that can go
          // transparent; the disc's transparent corners still get alpha.
          ignoreAlpha: true
        });
        log(`sky dome: source ${src.width}x${src.rows}, ${source.components} channels read, stats ${channelStats(source.data, source.components)}; writing ${conv.outComponents} channels`);
        times.prepare = Date.now() - t;

        // 3. new document, then render band by band (15-100%)
        let profile;
        try {
          profile = srcDoc.colorProfileName;
        } catch (err) {
          profile = undefined;
        }
        outW = dual ? 2 * opts.size : opts.size;
        outDoc = await createDomeDoc(outName, outW, src.depth, profile, opts.size);
        const outLayer = outDoc.layers[0];
        try {
          outLayer.name = outName;
        } catch (err) {
          // cosmetic
        }
        t = Date.now();
        const putMs = await writeResult(outDoc, outLayer, outW, opts.size, conv.outComponents, src.depth,
          conv.renderRows, executionContext, (f) => report(0.15 + 0.85 * f, `${opts.layout} ${opts.size}`));
        times.render = Date.now() - t - putMs;
        times.write = putMs;
      } catch (err) {
        if (outDoc) {
          try {
            await outDoc.closeWithoutSaving();
          } catch (e) {
            log(`sky dome: couldn't close the unfinished document: ${describeError(e)}`, true);
          }
          outDoc = null;
        }
        try {
          app.activeDocument = srcDoc;
        } catch (e) {
          // source may have been closed
        }
        throw err;
      }
    }, { commandName: "Convert to Sky Dome" });

    const secs = ((Date.now() - t0) / 1000).toFixed(1);
    log(`sky dome: done in ${secs}s (read ${times.read} ms, prepare ${times.prepare} ms, render ${times.render} ms, write ${times.write} ms)`);
    showToast(`Created ${outName} (${outW}x${opts.size}) in ${secs}s. Source untouched.`, null);
  }

  // ---- DOME > FROM DISC: a stereographic disc back to an equirect
  const BACK_WIDTHS = [4096, 8192, 16384];
  const BACK_RANGES = {
    full: { label: "full 2:1", elBottom: -90, aspect: 2 },
    half2: { label: "half 2:1 (sky stretched, like the HALF toggle)", elBottom: 0, aspect: 2 },
    half4: { label: "half 4:1", elBottom: 0, aspect: 4 }
  };
  const DISC_SUFFIX = /_(sky|nadir|full)disc\d*$/i;

  function describeDisc(doc) {
    const W = Math.round(doc.width), H = Math.round(doc.height);
    const depth = doc.bitsPerChannel === constants.BitsPerChannelType.THIRTYTWO ? 32
      : doc.bitsPerChannel === constants.BitsPerChannelType.SIXTEEN ? 16 : 8;
    const problems = [];
    if (doc.mode !== constants.DocumentMode.RGB) problems.push("The document must be in RGB mode.");
    const dual = W === 2 * H;
    if (W !== H && !dual) problems.push(`${W}x${H} is neither square (one disc) nor 2:1 (zenith | nadir side by side).`);
    const name = String(doc.name || doc.title || "sky").replace(/\.[^.]+$/, "");
    const m = name.match(DISC_SUFFIX);
    return {
      width: W, height: H, rows: H, depth, problems,
      dual, discSize: H,
      nameCentre: dual ? "both" : m ? (m[1].toLowerCase() === "nadir" ? "nadir" : "zenith") : null,
      baseName: name.replace(DISC_SUFFIX, "")
    };
  }

  async function showDiscBackDialog(src) {
    const dlg = document.getElementById("discBackDialog");
    const s = await loadSettings();
    const init = {
      centre: src.nameCentre || (s.centre === "nadir" ? "nadir" : "zenith"),
      dual: src.dual,
      skirtDeg: s.skirtDeg, yawDeg: s.yawDeg,
      range: BACK_RANGES[s.backRange] ? s.backRange : "full",
      width: BACK_WIDTHS.includes(s.backWidth) ? s.backWidth : Math.min(16384, Math.max(4096, 2 * src.discSize))
    };
    if (!dlg || typeof dlg.uxpShowModal !== "function") return init;
    document.getElementById("dbSource").textContent = `${src.baseName}: ${src.width}x${src.height}, ${src.depth}-bit` +
      (src.dual ? ", zenith | nadir side by side (2:1)" : src.nameCentre ? `, ${src.nameCentre} disc (from its name)` : ", disc type not in the name");
    setToggle("dbCentre", init.centre);
    setToggle("dbRange", init.range);
    setToggle("dbWidth", init.width);
    document.getElementById("dbSkirt").value = String(init.skirtDeg);
    document.getElementById("dbYaw").value = String(init.yawDeg);
    const refresh = () => {
      const r = BACK_RANGES[readToggle("dbRange")] || BACK_RANGES.full;
      const w = parseInt(readToggle("dbWidth"), 10) || 8192;
      const centre = readToggle("dbCentre") || "zenith";
      document.getElementById("dbOutName").textContent = `${src.baseName}_fromdisc  (${w}x${w / r.aspect})` +
        (centre === "nadir" && r.elBottom === 0 ? "  (a nadir disc has no sky: use full 2:1)" : "");
    };
    for (const groupId of ["dbCentre", "dbRange", "dbWidth"]) {
      for (const el of document.querySelectorAll(`#${groupId} .sdopt`)) {
        el.onclick = () => {
          // a 2:1 image is always "both"; a square one never is
          if (groupId === "dbCentre" && (src.dual !== (el.getAttribute("data-value") === "both"))) return;
          setToggle(groupId, el.getAttribute("data-value"));
          refresh();
        };
      }
    }
    refresh();
    const result = await dlg.uxpShowModal({ title: "Disc to Equirect", resize: "none" });
    if (result !== "convert") return null;
    const out = {
      centre: src.dual ? "both" : readToggle("dbCentre") === "nadir" ? "nadir" : "zenith",
      skirtDeg: numberField("dbSkirt", 0, 0, 85),
      yawDeg: numberField("dbYaw", 0, -360, 360),
      range: BACK_RANGES[readToggle("dbRange")] ? readToggle("dbRange") : "full",
      width: parseInt(readToggle("dbWidth"), 10) || 8192
    };
    if (!BACK_WIDTHS.includes(out.width)) out.width = 8192;
    await saveSettings({ ...s, backRange: out.range, backWidth: out.width, skirtDeg: out.skirtDeg, yawDeg: out.yawDeg, centre: out.centre });
    return out;
  }

  async function convertDiscToEquirect() {
    if (!SL) throw new Error("skylayout.js didn't load");
    if (app.documents.length === 0) throw new Error("No active document open");
    const srcDoc = app.activeDocument;
    const src = describeDisc(srcDoc);
    if (src.problems.length) {
      src.problems.forEach((p) => log("disc to equirect check: " + p, true));
      await app.showAlert("Can't convert this document:\n\n• " + src.problems.join("\n• "));
      return;
    }
    const opts = await showDiscBackDialog(src);
    if (!opts) {
      log("disc to equirect: cancelled");
      return;
    }
    const range = BACK_RANGES[opts.range];
    if (opts.centre !== "both" && opts.centre === "nadir" && range.elBottom === 0) {
      await app.showAlert("A nadir disc holds the ground, not the sky. Choose full 2:1.");
      return;
    }
    const W = opts.width, H = W / range.aspect;
    const outName = `${src.baseName}_fromdisc`;
    log(`disc to equirect: ${src.baseName} ${src.width}x${src.height} (${src.depth}-bit, ${opts.centre} centre, skirt ${opts.skirtDeg}, yaw ${opts.yawDeg}) -> ` +
      `${outName} ${W}x${H} (${range.label}, el 90..${range.elBottom})`);

    let outDoc = null;
    const t0 = Date.now();
    await core.executeAsModal(async (executionContext) => {
      const report = (value, phase) => executionContext.reportProgress({ value, commandName: `Disc to Equirect: ${phase}` });
      try {
        report(0, "reading disc");
        const source = await readSource(srcDoc, src, executionContext, (f) => report(0.1 * f, "reading disc"));
        const conv = (src.dual ? SL.createDualDiscToEquirect : SL.createDiscToEquirect)(source.data, src.discSize, source.components, {
          centre: opts.centre, skirtDeg: opts.skirtDeg, yawDeg: opts.yawDeg,
          width: W, height: H, elTop: 90, elBottom: range.elBottom, ignoreAlpha: true
        });
        log(`disc to equirect: ${source.components} channels read, stats ${channelStats(source.data, source.components)}; writing ${conv.outComponents} channels`);
        let profile;
        try {
          profile = srcDoc.colorProfileName;
        } catch (err) {
          profile = undefined;
        }
        outDoc = await createDomeDoc(outName, W, src.depth, profile, H);
        const outLayer = outDoc.layers[0];
        try {
          outLayer.name = outName;
        } catch (err) {
          // cosmetic
        }
        await writeResult(outDoc, outLayer, W, H, conv.outComponents, src.depth, conv.renderRows, executionContext,
          (f) => report(0.1 + 0.9 * f, `equirect ${W}x${H}`));
      } catch (err) {
        if (outDoc) {
          try {
            await outDoc.closeWithoutSaving();
          } catch (e) {
            log(`disc to equirect: couldn't close the unfinished document: ${describeError(e)}`, true);
          }
          outDoc = null;
        }
        try {
          app.activeDocument = srcDoc;
        } catch (e) {
          // source may have been closed
        }
        throw err;
      }
    }, { commandName: "Disc to Equirect" });
    const secs = ((Date.now() - t0) / 1000).toFixed(1);
    log(`disc to equirect: done in ${secs}s`);
    showToast(`Created ${outName} (${W}x${H}) in ${secs}s. Disc untouched.`, null);
  }

  // ---- for Export EXR's "Stereographic disc" format (index.js): the same
  // Disc conversion as DOME > CONVERT, with the settings chosen in the export
  // dialog, rendered into a temp 32-bit document that index.js flattens,
  // saves as EXR and closes.
  async function discDefaults() {
    const s = await loadSettings();
    return { size: SIZES.includes(s.size) ? s.size : 4096, centre: centreOf(s.centre), corners: s.corners === "black" ? "black" : "extend", skirtDeg: s.skirtDeg, yawDeg: s.yawDeg };
  }
  async function sourceNote(doc) {
    return describeSource(doc).note;
  }
  async function renderDiscForExport(srcDoc, disc, executionContext) {
    const s = await loadSettings();
    const src = describeSource(srcDoc);
    if (src.problems.length) throw new Error(src.problems.join(" "));
    const size = SIZES.includes(disc.size) ? disc.size : 4096;
    const centre = centreOf(disc.centre);
    const skirtDeg = Math.min(85, Math.max(0, Number(disc.skirtDeg) || 0)), yawDeg = Number(disc.yawDeg) || 0;
    if (needsGround(centre) && src.elBottom > -1) throw new Error(`a ${centre === "both" ? "full (zenith + nadir)" : "nadir"} disc needs a full equirect; this one only goes down to ${fmtDeg(src.elBottom)}`);
    const report = (value, phase) => executionContext.reportProgress({ value, commandName: `Exporting disc EXR: ${phase}` });
    log(`export disc: ${src.width}x${src.rows} (el ${src.elTop}..${src.elBottom.toFixed(1)}) -> ${centre === "both" ? 2 * size : size}x${size}, ${centre} centre, skirt ${skirtDeg}, yaw ${yawDeg}, corners ${disc.corners === "black" ? "black" : "extend"}`);
    const source = await readSource(srcDoc, src, executionContext, (f) => report(0.1 * f, "reading"));
    const conv = (centre === "both" ? SL.createDualDiscConverter : SL.createConverter)(source.data, src.width, src.rows, source.components, {
      layout: "disc", size, elTop: src.elTop, elBottom: src.elBottom, centre,
      yawDeg, skirtDeg, minSamples: s.minSamples, ignoreAlpha: true,
      // the EXR has no alpha, so no transparent corners: extend the edge, or black (3 channels either way)
      corners: disc.corners === "black" ? "black" : "extend"
    });
    let profile;
    try {
      profile = srcDoc.colorProfileName;
    } catch (err) {
      profile = undefined;
    }
    const outW = centre === "both" ? 2 * size : size;
    const outDoc = await createDomeDoc("Mooncloud disc EXR export", outW, 32, profile, size);
    try {
      await writeResult(outDoc, outDoc.layers[0], outW, size, conv.outComponents, 32, conv.renderRows, executionContext,
        (f) => report(0.1 + 0.85 * f, `disc ${size}`));
    } catch (err) {
      try {
        await outDoc.closeWithoutSaving();
      } catch (e) {
        log(`export disc: couldn't close the unfinished document: ${describeError(e)}`, true);
      }
      throw err;
    }
    return outDoc;
  }
  globalThis.MooncloudSkyDome = { discDefaults, sourceNote, renderDiscForExport };

  // ---- wiring
  const btn = document.getElementById("skyDomeBtn");
  if (btn) {
    btn.addEventListener("click", () => {
      convertToSkyDome().catch((err) => {
        const msg = describeError(err);
        if (msg === "cancelled" || /cancel/i.test(msg)) {
          log("sky dome: cancelled, nothing created");
          return;
        }
        log("ERROR sky dome: " + msg, true);
        showToast("Sky dome conversion failed: " + msg, null);
      });
    });
  }
  const backBtn = document.getElementById("discToEquiBtn");
  if (backBtn) {
    backBtn.addEventListener("click", () => {
      convertDiscToEquirect().catch((err) => {
        const msg = describeError(err);
        if (msg === "cancelled" || /cancel/i.test(msg)) {
          log("disc to equirect: cancelled, nothing created");
          return;
        }
        log("ERROR disc to equirect: " + msg, true);
        showToast("Disc to equirect failed: " + msg, null);
      });
    });
  }
  const backDlg = document.getElementById("discBackDialog");
  if (backDlg) {
    document.getElementById("dbCancelBtn").addEventListener("click", () => backDlg.close("cancel"));
    document.getElementById("dbOkBtn").addEventListener("click", () => backDlg.close("convert"));
  }
  const dlg = document.getElementById("skyDomeDialog");
  if (dlg) {
    document.getElementById("sdCancelBtn").addEventListener("click", () => dlg.close("cancel"));
    document.getElementById("sdOkBtn").addEventListener("click", () => dlg.close("convert"));
  }
  log(`sky dome ready (${SKYDOME_BUILD})`);
})();
