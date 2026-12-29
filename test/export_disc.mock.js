// Runs plugin/skydome.js end to end against a mocked Photoshop (no UI):
// node test/skydome.mock.js
const fs = require("fs"), path = require("path"), vm = require("vm");
const SL = require("../plugin/skylayout.js");

function run(depth, W, H, half, settings, btnId = "skyDomeBtn", docName = "INTER_test_v001.psb") {
  const C = 4;
  const docs = [];
  const src = { id: 1, name: docName, width: W, height: H, mode: "RGB", bitsPerChannel: depth, colorProfileName: "sRGB IEC61966-2.1" };
  docs.push(src);
  const written = {};
  const max = depth === 8 ? 255 : depth === 16 ? 32768 : 1;
  const ps = {
    constants: { BitsPerChannelType: { EIGHT: 8, SIXTEEN: 16, THIRTYTWO: 32 }, DocumentMode: { RGB: "RGB" } },
    app: {
      documents: { get length() { return docs.length; }, add: async (o) => { const d = { id: docs.length + 1, ...o, layers: [{ id: 99, name: "Layer 1", bounds: { top: 0, left: 0, right: o.width, bottom: o.height } }], closeWithoutSaving: async () => {} }; docs.push(d); written.doc = d; return d; } },
      activeDocument: src,
      showAlert: async (t) => { throw new Error("alert: " + t); }
    },
    imaging: {
      getPixels: async (o) => {
        const b = o.sourceBounds, w = b.right - b.left, h = b.bottom - b.top;
        if (o.componentSize !== depth) throw new Error("depth mismatch");
        const Arr = depth === 8 ? Uint8Array : depth === 16 ? Uint16Array : Float32Array;
        const a = new Arr(w * h * C);
        for (let y = 0; y < h; y++) for (let x = 0; x < w; x++) {
          const i = (y * w + x) * C, yy = y + b.top;
          a[i] = Math.round(max * ((x >> 4) & 1)) || (depth === 32 ? 0 : 0);
          a[i + 1] = depth === 32 ? 0.5 + yy / H * 3 : Math.round(max * yy / H);
          a[i + 2] = depth === 32 ? 0.25 : Math.round(max / 4);
          a[i + 3] = max;
        }
        return { imageData: { width: w, height: h, components: C, getData: async () => a, dispose() {} } };
      },
      createImageDataFromBuffer: async (buf, o) => ({ buf, ...o, dispose() {} }),
      putPixels: async (o) => { (written.puts = written.puts || []).push(o); }
    },
    core: { executeAsModal: async (fn) => fn({ isCancelled: false, reportProgress: (p) => { written.lastProgress = p; } }) },
    action: { batchPlay: async () => [] }
  };
  const logs = [];
  const store = settings ? { file: JSON.stringify(settings) } : {};
  let clickHandler = null;
  const ctx = {
    require: (m) => { if (m === "photoshop") return ps; if (m === "uxp") return { storage: { localFileSystem: { getDataFolder: async () => ({ getEntry: async () => { if (!store.file) throw new Error("none"); return { read: async () => store.file }; }, createFile: async () => ({ write: async (t) => { store.file = t; } }) }) } } }; throw new Error(m); },
    log: (m, e) => logs.push((e ? "ERR " : "") + m),
    describeError: (e) => (e && e.message) || String(e),
    showToast: (m) => logs.push("toast: " + m),
    equirectLatSpan: (w, h) => (half ? Math.PI / 2 : Math.min(Math.PI, Math.PI * 2 * h / w)),
    halfEquirect: half,
    localStorage: { getItem: (k) => store[k] ?? null, setItem: (k, v) => { store[k] = v; } },
    document: {
      getElementById: (id) => (id === btnId ? { addEventListener: (ev, fn) => { clickHandler = fn; } } : null),
      querySelectorAll: () => [], querySelector: () => null
    },
    console, Math, Date, JSON, Float32Array, Float64Array, Uint8Array, Uint16Array, Error, Number, String, parseInt, parseFloat
  };
  ctx.globalThis = ctx;
  vm.createContext(ctx);
  vm.runInContext(fs.readFileSync(path.join(__dirname, "../plugin/skylayout.js"), "utf8"), ctx);
  vm.runInContext(fs.readFileSync(path.join(__dirname, "../plugin/skydome.js"), "utf8"), ctx);
  return { ctx, logs, written };
}
(async () => {
  const { ctx, logs, written } = run(32, 1440, 720, false, { centre: "zenith", skirtDeg: 5, yawDeg: 10 });
  console.log("defaults:", JSON.stringify(await ctx.MooncloudSkyDome.discDefaults()), "note:", await ctx.MooncloudSkyDome.sourceNote(ctx.require("photoshop").app.activeDocument));
  const doc = await ctx.MooncloudSkyDome.renderDiscForExport(ctx.require("photoshop").app.activeDocument, { size: 2048, centre: "both", corners: "black", skirtDeg: 0, yawDeg: 5 }, { isCancelled: false, reportProgress() {} });
  const puts = written.puts;
  console.log(`doc ${doc.width}x${doc.height} depth ${doc.depth}, ${puts.length} puts, ${puts[0].imageData.components}ch`);
  logs.forEach((l) => console.log("   " + l));
  const b = puts[0].imageData.buf; // row 0, pixel 0 is a corner
  console.log("corner pixel", b[0], b[1], b[2], "top-centre", b[1024 * 3], b[1024 * 3 + 1], "right half top-centre", b[3072 * 3 + 1]);
})();
