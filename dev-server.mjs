import http from 'node:http';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const __filename = fileURLToPath(import.meta.url);
const __dirname = path.dirname(__filename);
const ROOT = path.resolve(__dirname);
const PORT = Number(process.env.PORT) || 3000;

const ALLOWED_DIRS = ['drydock7', 'shaders', 'engine', 'platform', 'android', 'cmake'];
const ALLOWED_ROOT_FILES = new Set(['CMakeLists.txt', 'AGENTS.md']);
const TEXT_EXTS = new Set([
  '.cpp', '.hpp', '.h', '.c', '.vert', '.frag', '.glsl', '.cmake',
  '.txt', '.md', '.kts', '.xml', '.kt', '.properties', '.json'
]);

function resolveSafePath(relPath) {
  if (typeof relPath !== 'string' || relPath.includes('\0')) return null;
  const cleaned = relPath.replace(/^\/+/, '');
  const full = path.resolve(ROOT, cleaned);
  if (full !== ROOT && !full.startsWith(ROOT + path.sep)) return null;
  const rel = path.relative(ROOT, full).replace(/\\/g, '/');
  if (ALLOWED_ROOT_FILES.has(rel)) return { full, rel };
  const top = rel.split('/')[0];
  if (ALLOWED_DIRS.includes(top)) return { full, rel };
  return null;
}

function collectFiles() {
  const results = [];
  for (const name of ALLOWED_ROOT_FILES) {
    const full = path.join(ROOT, name);
    if (fs.existsSync(full)) {
      const st = fs.statSync(full);
      results.push({ path: name, group: 'root', bytes: st.size });
    }
  }
  function walk(dirRel, group) {
    const abs = path.join(ROOT, dirRel);
    if (!fs.existsSync(abs)) return;
    for (const entry of fs.readdirSync(abs, { withFileTypes: true })) {
      if (entry.name.startsWith('.') || entry.name === 'build' || entry.name === 'gradle') continue;
      const childRel = `${dirRel}/${entry.name}`;
      if (entry.isDirectory()) {
        walk(childRel, group);
      } else if (TEXT_EXTS.has(path.extname(entry.name).toLowerCase())) {
        const st = fs.statSync(path.join(ROOT, childRel));
        results.push({ path: childRel, group, bytes: st.size });
      }
    }
  }
  for (const dir of ALLOWED_DIRS) {
    walk(dir, dir);
  }
  return results.sort((a, b) => a.path.localeCompare(b.path));
}

function listAudioAssets() {
  const dir = path.join(ROOT, 'assets', 'audio');
  if (!fs.existsSync(dir)) return [];
  return fs.readdirSync(dir)
    .filter((f) => f.toLowerCase().endsWith('.wav'))
    .sort()
    .map((name) => {
      const st = fs.statSync(path.join(dir, name));
      return { name, bytes: st.size, url: `/api/audio/${encodeURIComponent(name)}` };
    });
}

function inspectGlbFile(relPath) {
  const glbPath = path.join(ROOT, relPath);
  if (!fs.existsSync(glbPath)) return { path: relPath, exists: false };
  const buf = fs.readFileSync(glbPath);
  if (buf.length < 20 || buf.toString('ascii', 0, 4) !== 'glTF') {
    return { path: relPath, exists: true, valid: false, bytes: buf.length };
  }
  const version = buf.readUInt32LE(4);
  const jsonLen = buf.readUInt32LE(12);
  const jsonType = buf.readUInt32LE(16);
  if (jsonType !== 0x4e4f534a || 20 + jsonLen > buf.length) {
    return { path: relPath, exists: true, valid: false, bytes: buf.length };
  }
  const gltf = JSON.parse(buf.toString('utf8', 20, 20 + jsonLen));
  const materials = (gltf.materials || []).map((m) => ({
    name: m.name || '(unnamed)',
    baseColor: m.pbrMetallicRoughness?.baseColorFactor || [1, 1, 1, 1],
    metallic: m.pbrMetallicRoughness?.metallicFactor ?? 1,
    roughness: m.pbrMetallicRoughness?.roughnessFactor ?? 1,
    hasBaseColorTex: Boolean(m.pbrMetallicRoughness?.baseColorTexture),
    hasMrTex: Boolean(m.pbrMetallicRoughness?.metallicRoughnessTexture),
    hasNormalTex: Boolean(m.normalTexture)
  }));
  const nodes = (gltf.nodes || []).map((n) => n.name).filter(Boolean);
  let triangles = 0;
  for (const mesh of gltf.meshes || []) {
    for (const prim of mesh.primitives || []) {
      if (typeof prim.indices === 'number' && gltf.accessors?.[prim.indices]) {
        triangles += Math.floor((gltf.accessors[prim.indices].count || 0) / 3);
      }
    }
  }
  return {
    path: relPath,
    exists: true,
    valid: true,
    version,
    bytes: buf.length,
    triangles,
    meshCount: (gltf.meshes || []).length,
    nodeCount: (gltf.nodes || []).length,
    textureCount: (gltf.textures || []).length,
    imageCount: (gltf.images || []).length,
    materials,
    nodes
  };
}

function inspectAllGlbs() {
  const primary = inspectGlbFile('assets/weapons/rifle.glb');
  return {
    ...primary,
    assets: [
      primary,
      inspectGlbFile('assets/weapons/smg.glb'),
      inspectGlbFile('assets/weapons/ak_rifle.glb'),
      inspectGlbFile('assets/weapons/shotgun.glb'),
      inspectGlbFile('assets/weapons/pistol.glb'),
      inspectGlbFile('assets/characters/operator.glb')
    ]
  };
}

const HTML = `<!doctype html>
<html lang="en">
<head>
  <meta charset="utf-8" />
  <meta name="viewport" content="width=device-width, initial-scale=1" />
  <title>G68 Vulkan FPS Engine Inspector</title>
  <meta name="description" content="Mobile-first C++20 + Vulkan 1.1 FPS engine workspace inspector for shaders, C++ engine modules, GLB weapon assets, and weapon audio." />
  <meta property="og:title" content="G68 Vulkan FPS Engine Inspector" />
  <meta property="og:description" content="Mobile-first C++20 + Vulkan 1.1 FPS engine workspace inspector for shaders, C++ engine modules, GLB weapon assets, and weapon audio." />
  <style>
    :root {
      --bg: #0c0e11;
      --panel: #12151a;
      --panel-2: #171b22;
      --border: #262c36;
      --text: #e6ebf2;
      --muted: #8b95a5;
      --accent: #e03e2d;
      --amber: #e2a43b;
      --ok: #3fbf7f;
      --mono: ui-monospace, SFMono-Regular, Menlo, Monaco, Consolas, monospace;
      --sans: -apple-system, BlinkMacSystemFont, "Segoe UI", Roboto, sans-serif;
    }
    * { box-sizing: border-box; }
    html, body {
      margin: 0; padding: 0; height: 100%;
      background: var(--bg); color: var(--text);
      font-family: var(--sans); font-size: 13px;
    }
    .app {
      display: grid;
      grid-template-rows: 52px 1fr;
      height: 100vh;
      width: 100%;
      overflow: hidden;
    }
    header {
      display: flex; align-items: center; justify-content: space-between;
      gap: 16px;
      padding: 0 18px;
      background: var(--panel);
      border-bottom: 1px solid var(--border);
      overflow: hidden;
      white-space: nowrap;
    }
    .brand {
      display: flex; align-items: center; gap: 12px; flex-shrink: 0;
      font-family: var(--mono); font-weight: 700; letter-spacing: 0.08em;
      font-size: 13px;
    }
    .reticle {
      width: 10px; height: 10px; border-radius: 50%;
      background: var(--accent);
      box-shadow: 0 0 10px rgba(224, 62, 45, 0.85);
    }
    .nav-tabs {
      display: flex; align-items: center; gap: 6px;
    }
    .nav-tab, .tool-btn {
      background: var(--panel-2); color: var(--muted);
      border: 1px solid var(--border); border-radius: 3px;
      padding: 6px 11px; font-family: var(--mono); font-size: 11px;
      cursor: pointer; white-space: nowrap;
      transition: border-color 120ms ease, color 120ms ease, background 120ms ease;
    }
    .nav-tab:hover, .tool-btn:hover { color: var(--text); border-color: #3d4654; }
    .nav-tab.active {
      background: #202733; color: #fff; border-color: var(--amber);
    }
    .tool-btn.primary {
      background: #2b2416; color: #f7d877; border-color: var(--amber);
      font-weight: 700;
    }
    .tool-btn.primary[aria-pressed="true"] {
      background: var(--amber); color: #12151a;
    }
    .tool-btn:not(.primary)[aria-pressed="true"] {
      background: #1d2d3d; color: #dcf4ff; border-color: #4cc2f0;
    }
    .header-actions {
      display: flex; align-items: center; gap: 6px;
    }
    .studio-view {
      position: relative;
      display: flex;
      flex-direction: column;
      min-height: 0;
      min-width: 0;
      overflow: hidden;
      background: #0b0e12;
    }
    .studio-view[hidden], .workspace[hidden] { display: none !important; }
    .hud-stage {
      position: relative;
      flex: 1;
      min-height: 0;
      width: 100%;
      overflow: hidden;
      user-select: none;
      touch-action: none;
    }
    #hudCanvas {
      display: block;
      width: 100%;
      height: 100%;
      cursor: pointer;
    }
    .hud-stage[data-mode="customizing"] #hudCanvas {
      cursor: move;
    }
    .hud-inspector {
      position: absolute;
      top: 72px;
      left: 50%;
      transform: translateX(-50%);
      width: min(650px, calc(100% - 28px));
      background: rgba(15, 19, 25, 0.92);
      border: 1px solid rgba(226, 164, 59, 0.72);
      border-radius: 6px;
      padding: 12px 14px;
      backdrop-filter: blur(8px);
      box-shadow: 0 14px 36px rgba(0, 0, 0, 0.55);
      z-index: 10;
      display: flex;
      flex-direction: column;
      gap: 10px;
    }
    .hud-inspector[hidden] { display: none !important; }
    .insp-head {
      display: flex; align-items: center; justify-content: space-between; gap: 10px;
      border-bottom: 1px solid var(--border); padding-bottom: 8px;
    }
    .insp-title {
      font-family: var(--mono); font-size: 11px; font-weight: 700;
      letter-spacing: 0.08em; color: #f7d877; text-transform: uppercase;
    }
    .insp-coords {
      font-family: var(--mono); font-size: 11px; color: var(--muted);
    }
    .insp-grid {
      display: grid; grid-template-columns: 1fr 1fr; gap: 10px 14px;
      align-items: center;
    }
    .insp-field {
      display: flex; flex-direction: column; gap: 4px;
      font-family: var(--mono); font-size: 11px; color: var(--muted);
    }
    .insp-field-row {
      display: flex; align-items: center; justify-content: space-between; gap: 8px;
    }
    .insp-field strong { color: var(--text); }
    .insp-select {
      width: 100%; background: var(--bg); color: var(--text);
      border: 1px solid var(--border); border-radius: 3px;
      padding: 5px 8px; font-family: var(--mono); font-size: 11px;
    }
    .insp-range {
      width: 100%; accent-color: var(--amber); cursor: pointer;
    }
    .insp-presets, .insp-actions {
      display: flex; flex-wrap: wrap; align-items: center; gap: 6px;
    }
    .insp-actions {
      justify-content: space-between;
      border-top: 1px solid var(--border);
      padding-top: 8px;
    }
    .insp-btn {
      background: var(--panel-2); color: var(--text);
      border: 1px solid var(--border); border-radius: 3px;
      padding: 5px 10px; font-family: var(--mono); font-size: 11px;
      cursor: pointer;
    }
    .insp-btn:hover:not(:disabled) { border-color: var(--amber); }
    .insp-btn:disabled { opacity: 0.45; cursor: not-allowed; }
    .insp-btn.active { background: #2d2515; border-color: var(--amber); color: #f7d877; font-weight: 700; }
    .insp-btn.save { background: #1e4730; border-color: var(--ok); color: #e8fff1; font-weight: 700; }
    .insp-btn.danger { background: #361918; border-color: var(--accent); color: #ffd9d6; }
    .sr-only {
      position: absolute; width: 1px; height: 1px; padding: 0; margin: -1px;
      overflow: hidden; clip: rect(0, 0, 0, 0); white-space: nowrap; border: 0;
    }
    .meta-strip {
      display: flex; gap: 18px; font-family: var(--mono);
      font-size: 11px; color: var(--muted);
      overflow: hidden; text-overflow: ellipsis;
    }
    .meta-strip strong { color: var(--text); font-weight: 600; }
    .workspace {
      display: grid;
      grid-template-columns: 270px minmax(0, 1fr) 310px;
      min-height: 0;
      min-width: 0;
      overflow: hidden;
    }
    @media (max-width: 1080px) {
      .workspace { grid-template-columns: 220px minmax(0, 1fr); }
      .right-pane { display: none; }
    }
    .pane {
      display: flex; flex-direction: column; min-height: 0; min-width: 0;
      overflow: hidden;
      border-right: 1px solid var(--border);
      background: var(--panel);
    }
    .pane:last-child { border-right: none; }
    .pane-head {
      padding: 10px 12px;
      border-bottom: 1px solid var(--border);
      background: var(--panel-2);
      font-family: var(--mono); font-size: 11px;
      text-transform: uppercase; letter-spacing: 0.08em;
      color: var(--muted);
      display: flex; align-items: center; justify-content: space-between; gap: 8px;
    }
    .search {
      width: 100%; padding: 7px 10px;
      background: var(--bg); color: var(--text);
      border: 1px solid var(--border); border-radius: 3px;
      font-family: var(--mono); font-size: 12px;
      outline: none;
    }
    .search:focus { border-color: var(--amber); }
    .file-list {
      overflow-y: auto; flex: 1; padding: 6px 0;
    }
    .group-label {
      padding: 8px 12px 4px;
      font-family: var(--mono); font-size: 10px;
      text-transform: uppercase; letter-spacing: 0.1em;
      color: var(--amber);
    }
    .file-item {
      width: 100%; text-align: left; border: none; background: transparent;
      color: var(--text); padding: 6px 12px;
      font-family: var(--mono); font-size: 12px; cursor: pointer;
      display: flex; justify-content: space-between; align-items: center; gap: 8px;
    }
    .file-item > span:first-child {
      overflow: hidden; text-overflow: ellipsis; white-space: nowrap; min-width: 0;
    }
    .file-item:hover { background: #1a2029; }
    .file-item.active { background: #202733; color: #fff; border-left: 2px solid var(--accent); padding-left: 10px; }
    .file-size { color: var(--muted); font-size: 10px; flex-shrink: 0; }
    .code-pane { background: var(--bg); }
    .code-scroll {
      flex: 1; overflow: auto; padding: 12px 0;
      font-family: var(--mono); font-size: 12px; line-height: 1.55;
    }
    .code-line {
      display: grid; grid-template-columns: 52px 1fr;
      padding: 0 14px 0 0;
    }
    .code-line:hover { background: rgba(255,255,255,0.025); }
    .ln {
      text-align: right; padding-right: 14px;
      color: #4f5866; user-select: none;
    }
    .lc { white-space: pre; color: #dbe2ec; }
    .right-scroll {
      overflow-y: auto; flex: 1; padding: 12px;
      display: flex; flex-direction: column; gap: 14px;
    }
    .section {
      border: 1px solid var(--border);
      background: var(--bg);
      padding: 10px 12px;
    }
    .section h3 {
      margin: 0 0 8px;
      font-family: var(--mono); font-size: 11px;
      text-transform: uppercase; letter-spacing: 0.08em;
      color: var(--amber);
    }
    .kv {
      display: grid; grid-template-columns: 1fr auto; gap: 4px 8px;
      font-family: var(--mono); font-size: 11px;
    }
    .kv span:nth-child(odd) { color: var(--muted); }
    .mat-row {
      display: flex; align-items: center; justify-content: space-between;
      padding: 5px 0; border-top: 1px solid #1c212a;
      font-family: var(--mono); font-size: 11px;
    }
    .swatch {
      width: 12px; height: 12px; border: 1px solid #444d5b;
      display: inline-block; margin-right: 6px; vertical-align: middle;
    }
    .audio-btn {
      width: 100%; display: flex; justify-content: space-between; align-items: center;
      background: var(--panel-2); color: var(--text);
      border: 1px solid var(--border); padding: 7px 10px; margin-bottom: 6px;
      font-family: var(--mono); font-size: 11px; cursor: pointer;
    }
    .audio-btn:hover { border-color: var(--accent); }
    .cmd-box {
      background: #080a0d; border: 1px solid var(--border);
      padding: 8px; font-family: var(--mono); font-size: 11px;
      color: #c8d2e0; overflow-x: auto; white-space: pre;
    }
    .drydock-view {
      display: grid;
      grid-template-columns: minmax(0, 1fr) 330px;
      min-height: 0;
      min-width: 0;
      overflow: hidden;
      background: #0b1118;
    }
    .drydock-view[hidden] { display: none !important; }
    @media (max-width: 1024px) {
      .drydock-view { grid-template-columns: 1fr; grid-template-rows: minmax(360px, 1fr) 280px; }
    }
    .dd-stage {
      position: relative;
      min-width: 0;
      min-height: 0;
      overflow: hidden;
      background: #0d1a26;
      border-right: 1px solid var(--border);
    }
    #drydockCanvas {
      display: block;
      width: 100%;
      height: 100%;
      cursor: crosshair;
      touch-action: none;
    }
    .dd-sidebar {
      display: flex;
      flex-direction: column;
      min-height: 0;
      background: var(--panel);
      overflow-y: auto;
      padding: 12px;
      gap: 12px;
    }
    .dd-btn-row {
      display: flex;
      flex-wrap: wrap;
      gap: 6px;
    }
    .dd-spawn-list {
      display: flex;
      flex-direction: column;
      gap: 6px;
    }
    .dd-spawn-row {
      background: var(--panel-2);
      border: 1px solid var(--border);
      border-radius: 3px;
      padding: 6px 8px;
      font-family: var(--mono);
    }
    .dd-spawn-row.best {
      border-color: var(--ok);
      background: #13251d;
    }
    .dd-spawn-row.exposed {
      border-color: var(--accent);
      background: #271516;
    }
    .dd-spawn-top {
      display: flex;
      justify-content: space-between;
      align-items: center;
      font-size: 11px;
      color: var(--text);
    }
    .dd-spawn-meta {
      margin-top: 2px;
      font-size: 10px;
      color: var(--muted);
    }
    .dd-code-link {
      width: 100%;
      text-align: left;
      background: var(--panel-2);
      color: #c8dcf0;
      border: 1px solid var(--border);
      border-radius: 3px;
      padding: 6px 8px;
      font-family: var(--mono);
      font-size: 11px;
      cursor: pointer;
    }
    .dd-code-link:hover { border-color: var(--amber); color: #fff; }
  </style>
</head>
<body>
  <div class="app">
    <header>
      <div class="brand">
        <span class="reticle"></span>
        <span>G68 // WARZONE MOBILE HUD STUDIO</span>
      </div>
      <nav class="nav-tabs" aria-label="Workspace views">
        <button id="tabHudStudio" class="nav-tab active" type="button" aria-pressed="true">WZM HUD Studio</button>
        <button id="tabDrydockMap" class="nav-tab" type="button" aria-pressed="false">DRYDOCK-7 Map</button>
        <button id="tabCodeInspector" class="nav-tab" type="button" aria-pressed="false">Engine Code &amp; Assets</button>
      </nav>
      <div class="header-actions" id="studioToolbar">
        <button id="btnToggleExposure" class="tool-btn" type="button" aria-pressed="false">Lighting: Coastal Sun</button>
        <button id="btnToggleTacSprint" class="tool-btn" type="button" aria-pressed="false">Tac Sprint</button>
        <button id="btnCustomizeHud" class="tool-btn primary" type="button" aria-pressed="false">Customize HUD</button>
        <button id="btnToggleTempered" class="tool-btn" type="button" aria-pressed="false">Armor: Standard (3 Cyan)</button>
        <button id="btnExportCfg" class="tool-btn" type="button">Export .cfg</button>
      </div>
    </header>

    <section id="hudStudioView" class="studio-view" aria-label="Warzone Mobile Customizable HUD">
      <div id="hudStudioStage" class="hud-stage" data-mode="playing" data-preset="wzm_default" data-selected-widget="rightFire">
        <canvas id="hudCanvas" data-testid="wzm-hud-canvas" aria-label="Interactive Warzone Mobile HUD Canvas"></canvas>
        <div id="hudLiveStatus" class="sr-only" aria-live="polite"></div>

        <aside id="hudInspector" class="hud-inspector" aria-label="HUD Customizer Inspector" hidden>
          <div class="insp-head">
            <span class="insp-title">HUD Customizer · Drag Any Control On Screen</span>
            <span id="inspCoords" class="insp-coords">X 84% · Y 74%</span>
          </div>

          <div class="insp-grid">
            <label class="insp-field" for="inspWidgetSelect">
              <span>Selected Control (17 Elements)</span>
              <select id="inspWidgetSelect" class="insp-select"></select>
            </label>
            <div class="insp-field">
              <span>Layout Presets</span>
              <div class="insp-presets">
                <button type="button" class="insp-btn active" data-preset-id="wzm_default" aria-pressed="true">WZM 2-FINGER</button>
                <button type="button" class="insp-btn" data-preset-id="four_finger_claw" aria-pressed="false">4-FINGER CLAW</button>
                <button type="button" class="insp-btn" data-preset-id="compact_edge" aria-pressed="false">COMPACT EDGE</button>
              </div>
            </div>

            <label class="insp-field" for="inspScale">
              <span class="insp-field-row"><span>Scale</span><strong id="inspScaleVal">110%</strong></span>
              <input id="inspScale" class="insp-range" type="range" min="55" max="165" step="5" value="110" />
            </label>

            <label class="insp-field" for="inspOpacity">
              <span class="insp-field-row"><span>Opacity</span><strong id="inspOpacityVal">90%</strong></span>
              <input id="inspOpacity" class="insp-range" type="range" min="20" max="100" step="5" value="90" />
            </label>
          </div>

          <div class="insp-actions">
            <div style="display:flex; gap:6px; flex-wrap:wrap;">
              <button id="inspVisibleBtn" type="button" class="insp-btn">Visibility: Shown</button>
              <button id="inspGridBtn" type="button" class="insp-btn" aria-pressed="true">Snap Grid: ON</button>
              <button id="inspResetBtn" type="button" class="insp-btn danger">Reset Default</button>
            </div>
            <div style="display:flex; gap:6px;">
              <button id="inspCancelBtn" type="button" class="insp-btn">Cancel</button>
              <button id="inspSaveBtn" type="button" class="insp-btn save">Save &amp; Exit</button>
            </div>
          </div>
        </aside>
      </div>
    </section>

    <section id="drydockMapView" class="drydock-view" aria-label="DRYDOCK-7 Tactical Map Blueprint" hidden>
      <div id="drydockStage" class="dd-stage" data-team="north">
        <canvas id="drydockCanvas" data-testid="drydock7-map-canvas" aria-label="DRYDOCK-7 54m x 34m Tactical Arena Map"></canvas>
      </div>
      <aside class="dd-sidebar" aria-label="DRYDOCK-7 Tactical Controls">
        <div class="section">
          <h3>DRYDOCK-7 Level Metrics</h3>
          <div id="ddMapSummary" class="kv"></div>
        </div>

        <div class="section">
          <h3>Anti-Spawn-Trap Simulator</h3>
          <div style="font-family: var(--mono); font-size: 11px; color: var(--muted); margin-bottom: 8px;">
            Click or drag on the map to move the hostile operator and inspect live 1.8m eye-height OBB sightlines.
          </div>
          <div style="font-family: var(--mono); font-size: 11px; color: #ffd6d4; margin-bottom: 8px;" id="ddEnemyPos">
            X -12.4m · Y 0.0m · Z -20.6m
          </div>
          <div class="dd-btn-row" style="margin-bottom: 8px;">
            <button id="ddTeamNorth" type="button" class="insp-btn active" aria-pressed="true">Score North Spawns</button>
            <button id="ddTeamSouth" type="button" class="insp-btn" aria-pressed="false">Score South Spawns</button>
          </div>
          <div class="dd-btn-row" style="margin-bottom: 8px;">
            <button id="ddToggleLos" type="button" class="tool-btn" aria-pressed="true">Sightlines</button>
            <button id="ddToggleNav" type="button" class="tool-btn" aria-pressed="true">Nav Graph</button>
            <button id="ddToggleCover" type="button" class="tool-btn" aria-pressed="false">Cover Heights</button>
          </div>
          <div class="dd-btn-row">
            <button type="button" class="insp-btn" data-dd-scenario="west_flank">West Pier Flank</button>
            <button type="button" class="insp-btn" data-dd-scenario="mid_push">Mid Container Push</button>
            <button type="button" class="insp-btn" data-dd-scenario="catwalk_hold">Catwalk Overwatch</button>
            <button type="button" class="insp-btn" data-dd-scenario="east_rush">East Tent Rush</button>
          </div>
        </div>

        <div class="section">
          <h3>Ranked Team Spawn Safety</h3>
          <div id="ddSpawnList" class="dd-spawn-list"></div>
        </div>

        <div class="section">
          <h3>Inspect DRYDOCK-7 C++17 &amp; GLES 3.0 Files</h3>
          <div style="display:flex; flex-direction:column; gap:6px;">
            <button type="button" class="dd-code-link" data-open-file="drydock7/assets/maps/drydock7_map.json">drydock7_map.json (54m × 34m)</button>
            <button type="button" class="dd-code-link" data-open-file="drydock7/shaders/coastal_pbr.frag">coastal_pbr.frag (GLES 3.0 PBR + PCF)</button>
            <button type="button" class="dd-code-link" data-open-file="drydock7/shaders/post_aces.frag">post_aces.frag (ACES + Bloom + ADS)</button>
            <button type="button" class="dd-code-link" data-open-file="drydock7/include/drydock7/MapLoader.hpp">MapLoader.hpp (Zero-Dep JSON + OBB)</button>
            <button type="button" class="dd-code-link" data-open-file="drydock7/include/drydock7/WeaponFeel.hpp">WeaponFeel.hpp (Spring Recoil + ADS)</button>
            <button type="button" class="dd-code-link" data-open-file="drydock7/include/drydock7/CombatVFX.hpp">CombatVFX.hpp (Pools + SpawnScorer)</button>
          </div>
        </div>
      </aside>
    </section>

    <div id="codeWorkspace" class="workspace" hidden>
      <aside class="pane">
        <div class="pane-head"><span>Repository Files</span><span id="fileCount">0</span></div>
        <div style="padding: 8px; border-bottom: 1px solid var(--border);">
          <input id="filterInput" class="search" type="search" placeholder="Filter shaders / C++ / Gradle..." />
        </div>
        <div id="fileList" class="file-list"></div>
      </aside>

      <main class="pane code-pane">
        <div class="pane-head">
          <span id="activeFile">shaders/pbr_forward.frag</span>
          <span id="activeMeta">Loading...</span>
        </div>
        <div id="codeView" class="code-scroll"></div>
      </main>

      <aside class="pane right-pane">
        <div class="pane-head"><span>Live Asset & Build Inspector</span></div>
        <div class="right-scroll">
          <div class="section">
            <h3>3D GLB Weapon & Operator Assets</h3>
            <div id="glbAssetList"></div>
          </div>

          <div class="section">
            <h3>assets/weapons/rifle.glb</h3>
            <div id="glbSummary" class="kv"></div>
            <div id="glbMaterials" style="margin-top: 8px;"></div>
          </div>

          <div class="section">
            <h3>Weapon Audio Assets (.wav)</h3>
            <div id="audioList"></div>
          </div>

          <div class="section">
            <h3>Build & Recompile Shaders</h3>
            <div class="cmd-box"># Android APK (recompiles SPIR-V)
cd android && ./gradlew assembleDebug

# Desktop Vulkan verification
cmake -B build-desktop -G Ninja
cmake --build build-desktop</div>
          </div>
        </div>
      </aside>
    </div>
  </div>

  <script>
    let allFiles = [];
    let currentFile = 'shaders/pbr_forward.frag';
    let currentAudio = null;

    function fmtBytes(n) {
      if (n < 1024) return n + ' B';
      return (n / 1024).toFixed(1) + ' KB';
    }

    function renderFileList(filterText) {
      const q = (filterText || '').trim().toLowerCase();
      const container = document.getElementById('fileList');
      container.textContent = '';
      const filtered = allFiles.filter((f) => !q || f.path.toLowerCase().includes(q));
      document.getElementById('fileCount').textContent = String(filtered.length);

      let lastGroup = '';
      for (const f of filtered) {
        if (f.group !== lastGroup) {
          lastGroup = f.group;
          const gl = document.createElement('div');
          gl.className = 'group-label';
          gl.textContent = lastGroup;
          container.appendChild(gl);
        }
        const btn = document.createElement('button');
        btn.className = 'file-item' + (f.path === currentFile ? ' active' : '');
        const nameSpan = document.createElement('span');
        nameSpan.textContent = f.path.includes('/') ? f.path.slice(f.path.indexOf('/') + 1) : f.path;
        nameSpan.title = f.path;
        const sizeSpan = document.createElement('span');
        sizeSpan.className = 'file-size';
        sizeSpan.textContent = fmtBytes(f.bytes);
        btn.appendChild(nameSpan);
        btn.appendChild(sizeSpan);
        btn.addEventListener('click', () => loadFile(f.path));
        container.appendChild(btn);
      }
    }

    async function loadFile(relPath) {
      currentFile = relPath;
      renderFileList(document.getElementById('filterInput').value);
      document.getElementById('activeFile').textContent = relPath;
      document.getElementById('activeMeta').textContent = 'Loading...';
      const res = await fetch('/api/file?path=' + encodeURIComponent(relPath));
      if (!res.ok) {
        document.getElementById('activeMeta').textContent = 'Error ' + res.status;
        return;
      }
      const text = await res.text();
      const lines = text.split(/\\r?\\n/);
      document.getElementById('activeMeta').textContent = lines.length + ' lines · ' + fmtBytes(text.length);
      const view = document.getElementById('codeView');
      view.textContent = '';
      const frag = document.createDocumentFragment();
      for (let i = 0; i < lines.length; i++) {
        const row = document.createElement('div');
        row.className = 'code-line';
        const ln = document.createElement('span');
        ln.className = 'ln';
        ln.textContent = String(i + 1);
        const lc = document.createElement('span');
        lc.className = 'lc';
        lc.textContent = lines[i] || ' ';
        row.appendChild(ln);
        row.appendChild(lc);
        frag.appendChild(row);
      }
      view.appendChild(frag);
      view.scrollTop = 0;
    }

    async function loadMeta() {
      const [filesRes, glbRes, audioRes] = await Promise.all([
        fetch('/api/files'),
        fetch('/api/glb'),
        fetch('/api/audio')
      ]);
      allFiles = await filesRes.json();
      renderFileList('');
      await loadFile(currentFile);

      const glb = await glbRes.json();
      const assetListWrap = document.getElementById('glbAssetList');
      assetListWrap.textContent = '';
      for (const a of (glb.assets || [glb])) {
        const r = document.createElement('div');
        r.className = 'mat-row';
        const left = document.createElement('span');
        left.textContent = a.path || 'assets/weapons/rifle.glb';
        const right = document.createElement('span');
        right.style.color = a.valid ? 'var(--ok)' : 'var(--accent)';
        right.textContent = a.valid ? (a.triangles + ' tris · ' + fmtBytes(a.bytes)) : 'MISSING';
        r.appendChild(left);
        r.appendChild(right);
        assetListWrap.appendChild(r);
      }

      const glbSum = document.getElementById('glbSummary');
      glbSum.textContent = '';
      if (glb.exists && glb.valid) {
        const rows = [
          ['File size', fmtBytes(glb.bytes)],
          ['Triangles', String(glb.triangles)],
          ['Meshes / Nodes', glb.meshCount + ' / ' + glb.nodeCount],
          ['Embedded Textures', String(glb.textureCount)],
          ['Embedded Images', String(glb.imageCount)]
        ];
        for (const [k, v] of rows) {
          const dk = document.createElement('span'); dk.textContent = k;
          const dv = document.createElement('span'); dv.textContent = v;
          glbSum.appendChild(dk); glbSum.appendChild(dv);
        }
        const matWrap = document.getElementById('glbMaterials');
        matWrap.textContent = '';
        for (const m of glb.materials) {
          const r = document.createElement('div');
          r.className = 'mat-row';
          const left = document.createElement('span');
          const sw = document.createElement('span');
          sw.className = 'swatch';
          const c = m.baseColor.map((x) => Math.round(Math.pow(Math.max(0, Math.min(1, x)), 1 / 2.2) * 255));
          sw.style.background = 'rgb(' + c[0] + ',' + c[1] + ',' + c[2] + ')';
          left.appendChild(sw);
          left.appendChild(document.createTextNode(m.name));
          const right = document.createElement('span');
          right.style.color = 'var(--muted)';
          right.textContent = 'M ' + m.metallic.toFixed(2) + ' · R ' + m.roughness.toFixed(2);
          r.appendChild(left);
          r.appendChild(right);
          matWrap.appendChild(r);
        }
      }

      const audioClips = await audioRes.json();
      const audioWrap = document.getElementById('audioList');
      audioWrap.textContent = '';
      for (const clip of audioClips) {
        const btn = document.createElement('button');
        btn.className = 'audio-btn';
        const left = document.createElement('span');
        left.textContent = '▶ ' + clip.name;
        const right = document.createElement('span');
        right.style.color = 'var(--muted)';
        right.textContent = fmtBytes(clip.bytes);
        btn.appendChild(left);
        btn.appendChild(right);
        btn.addEventListener('click', () => {
          if (currentAudio) { currentAudio.pause(); currentAudio = null; }
          currentAudio = new Audio(clip.url);
          currentAudio.play();
        });
        audioWrap.appendChild(btn);
      }
    }

    document.getElementById('filterInput').addEventListener('input', (e) => {
      renderFileList(e.target.value);
    });

    const tabHud = document.getElementById('tabHudStudio');
    const tabDrydock = document.getElementById('tabDrydockMap');
    const tabCode = document.getElementById('tabCodeInspector');
    const studioView = document.getElementById('hudStudioView');
    const drydockView = document.getElementById('drydockMapView');
    const codeWorkspace = document.getElementById('codeWorkspace');
    const studioToolbar = document.getElementById('studioToolbar');
    let metaLoaded = false;

    function switchTab(tab) {
      const isHud = tab === 'hud';
      const isDrydock = tab === 'drydock';
      const isCode = tab === 'code';
      studioView.hidden = !isHud;
      drydockView.hidden = !isDrydock;
      codeWorkspace.hidden = !isCode;
      studioToolbar.style.display = isHud ? 'flex' : 'none';

      tabHud.classList.toggle('active', isHud);
      tabHud.setAttribute('aria-pressed', isHud ? 'true' : 'false');
      tabDrydock.classList.toggle('active', isDrydock);
      tabDrydock.setAttribute('aria-pressed', isDrydock ? 'true' : 'false');
      tabCode.classList.toggle('active', isCode);
      tabCode.setAttribute('aria-pressed', isCode ? 'true' : 'false');

      if (window.__hudStudio) {
        window.__hudStudio.setActive(isHud);
      }
      if (isDrydock && window.__drydockStudio) {
        window.__drydockStudio.ensureLoaded();
      }
      if (isCode && !metaLoaded) {
        metaLoaded = true;
        loadMeta();
      }
    }

    window.openEngineFile = async function openEngineFile(relPath) {
      currentFile = relPath;
      switchTab('code');
      if (metaLoaded && allFiles.length > 0) {
        await loadFile(relPath);
      }
    };

    tabHud.addEventListener('click', () => switchTab('hud'));
    tabDrydock.addEventListener('click', () => switchTab('drydock'));
    tabCode.addEventListener('click', () => switchTab('code'));
  </script>
  <script type="module">
    import { initHudStudio } from '/api/hud-studio-client.mjs';
    import { initDrydockMapStudio } from '/api/drydock7-studio-client.mjs';
    window.__hudStudio = initHudStudio();
    window.__drydockStudio = initDrydockMapStudio({
      onOpenFile: (path) => window.openEngineFile(path),
    });
  </script>
</body>
</html>`;

const server = http.createServer((req, res) => {
  const url = new URL(req.url || '/', `http://${req.headers.host || 'localhost'}`);

  if (req.method === 'GET' && (url.pathname === '/' || url.pathname === '/index.html')) {
    res.writeHead(200, { 'Content-Type': 'text/html; charset=utf-8' });
    res.end(HTML);
    return;
  }

  if (
    req.method === 'GET' &&
    (url.pathname === '/api/hud-layout-logic.mjs' ||
      url.pathname === '/api/hud-studio-client.mjs' ||
      url.pathname === '/api/coastal-gunplay-logic.mjs' ||
      url.pathname === '/api/drydock7-map-logic.mjs' ||
      url.pathname === '/api/drydock7-studio-client.mjs')
  ) {
    const fileMap = {
      '/api/hud-layout-logic.mjs': 'hud-layout-logic.mjs',
      '/api/hud-studio-client.mjs': 'hud-studio-client.mjs',
      '/api/coastal-gunplay-logic.mjs': 'coastal-gunplay-logic.mjs',
      '/api/drydock7-map-logic.mjs': 'drydock7-map-logic.mjs',
      '/api/drydock7-studio-client.mjs': 'drydock7-studio-client.mjs',
    };
    const fileName = fileMap[url.pathname];
    const jsPath = path.join(ROOT, fileName);
    if (!fs.existsSync(jsPath)) {
      res.writeHead(404); res.end('Not found'); return;
    }
    res.writeHead(200, { 'Content-Type': 'application/javascript; charset=utf-8' });
    fs.createReadStream(jsPath).pipe(res);
    return;
  }

  if (req.method === 'GET' && url.pathname === '/api/drydock7-map.json') {
    const mapPath = path.join(ROOT, 'drydock7', 'assets', 'maps', 'drydock7_map.json');
    if (!fs.existsSync(mapPath)) {
      res.writeHead(404); res.end('Map not found'); return;
    }
    res.writeHead(200, { 'Content-Type': 'application/json; charset=utf-8' });
    fs.createReadStream(mapPath).pipe(res);
    return;
  }

  if (req.method === 'GET' && url.pathname === '/api/files') {
    res.writeHead(200, { 'Content-Type': 'application/json; charset=utf-8' });
    res.end(JSON.stringify(collectFiles()));
    return;
  }

  if (req.method === 'GET' && url.pathname === '/api/glb') {
    res.writeHead(200, { 'Content-Type': 'application/json; charset=utf-8' });
    res.end(JSON.stringify(inspectAllGlbs()));
    return;
  }

  if (req.method === 'GET' && url.pathname === '/api/audio') {
    res.writeHead(200, { 'Content-Type': 'application/json; charset=utf-8' });
    res.end(JSON.stringify(listAudioAssets()));
    return;
  }

  if (req.method === 'GET' && url.pathname.startsWith('/api/audio/')) {
    const rawName = decodeURIComponent(url.pathname.slice('/api/audio/'.length));
    const safeName = path.basename(rawName);
    if (!safeName.toLowerCase().endsWith('.wav')) {
      res.writeHead(400); res.end('Bad audio request'); return;
    }
    const audioPath = path.resolve(ROOT, 'assets', 'audio', safeName);
    if (!audioPath.startsWith(path.resolve(ROOT, 'assets', 'audio') + path.sep) || !fs.existsSync(audioPath)) {
      res.writeHead(404); res.end('Audio not found'); return;
    }
    res.writeHead(200, { 'Content-Type': 'audio/wav' });
    fs.createReadStream(audioPath).pipe(res);
    return;
  }

  if (req.method === 'GET' && url.pathname === '/api/file') {
    const target = resolveSafePath(url.searchParams.get('path') || '');
    if (!target || !fs.existsSync(target.full) || !fs.statSync(target.full).isFile()) {
      res.writeHead(404, { 'Content-Type': 'text/plain; charset=utf-8' });
      res.end('File not found');
      return;
    }
    res.writeHead(200, { 'Content-Type': 'text/plain; charset=utf-8' });
    fs.createReadStream(target.full).pipe(res);
    return;
  }

  res.writeHead(404, { 'Content-Type': 'text/plain; charset=utf-8' });
  res.end('Not found');
});

server.listen(PORT, '0.0.0.0', () => {
  console.log(`G68 Engine Inspector listening on http://0.0.0.0:${PORT}`);
});
