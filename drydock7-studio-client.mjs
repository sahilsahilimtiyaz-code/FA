import {
  buildColliders,
  classifyCoverRole,
  scoreTeamSpawns,
} from '/api/drydock7-map-logic.mjs';

const MATERIAL_COLORS = {
  concrete_weathered: '#a9a59b',
  concrete_trench: '#5c666a',
  brick_coastal_pier: '#a45b47',
  steel_painted_industrial: '#3b7488',
  steel_gantry_grating: '#647684',
  corrugated_galvanized: '#9aa7b0',
  corrugated_container_teal: '#247f8c',
  corrugated_container_rust: '#a24a34',
  canvas_olive_drab: '#606d44',
  wood_crate: '#9c7442',
  sandbag_burlap: '#b39d76',
  forklift_yellow: '#e3b22c',
  ocean_coastal_water: '#1e6e9b',
};

const SCENARIOS = {
  west_flank: { label: 'West Pier Flank', team: 0, enemy: [-12.4, 0.0, -20.6] },
  mid_push: { label: 'Mid Container Push', team: 0, enemy: [-2.8, 0.0, -6.0] },
  catwalk_hold: { label: 'South Catwalk Overwatch', team: 0, enemy: [0.0, 3.4, 15.6] },
  east_rush: { label: 'East Supply Yard Rush', team: 1, enemy: [11.8, 0.0, 14.5] },
};

export function initDrydockMapStudio({ onOpenFile }) {
  const canvas = document.getElementById('drydockCanvas');
  const stage = document.getElementById('drydockStage');
  if (!canvas || !stage) return null;
  const ctx = canvas.getContext('2d');

  const btnTeamNorth = document.getElementById('ddTeamNorth');
  const btnTeamSouth = document.getElementById('ddTeamSouth');
  const btnToggleNav = document.getElementById('ddToggleNav');
  const btnToggleCover = document.getElementById('ddToggleCover');
  const btnToggleLos = document.getElementById('ddToggleLos');
  const spawnListEl = document.getElementById('ddSpawnList');
  const enemyPosLabel = document.getElementById('ddEnemyPos');
  const summaryEl = document.getElementById('ddMapSummary');

  const state = {
    mapData: null,
    colliders: [],
    team: 0,
    enemy: [-12.4, 0.0, -20.6],
    showNav: true,
    showCoverBands: false,
    showSightlines: true,
    dragging: false,
    hoverWorld: null,
    transform: { scale: 12, ox: 0, oy: 0 },
  };

  function worldToScreen(wx, wz) {
    const { scale, ox, oy } = state.transform;
    return [ox + wx * scale, oy + wz * scale];
  }

  function screenToWorld(sx, sy) {
    const { scale, ox, oy } = state.transform;
    const wx = Math.max(-16.2, Math.min(16.2, (sx - ox) / scale));
    const wz = Math.max(-26.2, Math.min(26.2, (sy - oy) / scale));
    return [Math.round(wx * 10) / 10, 0.0, Math.round(wz * 10) / 10];
  }

  function drawRotatedRect(cx, cz, w, d, rotYDeg, fill, stroke, lineWidth = 1) {
    const [sx, sy] = worldToScreen(cx, cz);
    const { scale } = state.transform;
    ctx.save();
    ctx.translate(sx, sy);
    ctx.rotate(-(rotYDeg || 0) * (Math.PI / 180));
    ctx.fillStyle = fill;
    ctx.fillRect((-w * 0.5) * scale, (-d * 0.5) * scale, w * scale, d * scale);
    if (stroke) {
      ctx.strokeStyle = stroke;
      ctx.lineWidth = lineWidth;
      ctx.strokeRect((-w * 0.5) * scale, (-d * 0.5) * scale, w * scale, d * scale);
    }
    ctx.restore();
  }

  function updateSidebar(scores) {
    if (!state.mapData) return;
    enemyPosLabel.textContent =
      `X ${state.enemy[0].toFixed(1)}m · Y ${state.enemy[1].toFixed(1)}m · Z ${state.enemy[2].toFixed(1)}m`;

    stage.dataset.team = state.team === 0 ? 'north' : 'south';
    stage.dataset.enemy = `${state.enemy[0].toFixed(1)},${state.enemy[2].toFixed(1)}`;
    stage.dataset.bestSpawn = scores[0]?.spawn.id || '';

    spawnListEl.textContent = '';
    for (let i = 0; i < scores.length; i++) {
      const s = scores[i];
      const row = document.createElement('div');
      row.className = 'dd-spawn-row' + (i === 0 ? ' best' : s.enemiesWithLOS > 0 ? ' exposed' : '');
      const top = document.createElement('div');
      top.className = 'dd-spawn-top';
      const idSpan = document.createElement('span');
      idSpan.textContent = (i === 0 ? '★ ' : '') + s.spawn.id;
      const scoreSpan = document.createElement('strong');
      scoreSpan.textContent = `${s.score.toFixed(0)} pts`;
      top.appendChild(idSpan);
      top.appendChild(scoreSpan);

      const meta = document.createElement('div');
      meta.className = 'dd-spawn-meta';
      const losText = s.enemiesWithLOS > 0 ? 'EXPOSED LOS' : 'COVERED';
      meta.textContent = `${losText} · ${s.nearestEnemyMeters.toFixed(1)}m away · ${s.protectedExitsClear}/${s.spawn.exits.length} exits safe`;
      row.appendChild(top);
      row.appendChild(meta);
      spawnListEl.appendChild(row);
    }
  }

  function render() {
    if (!state.mapData) return;
    const rect = canvas.getBoundingClientRect();
    if (rect.width < 10 || rect.height < 10) return;

    const dpr = Math.min(window.devicePixelRatio || 1, 2);
    const cw = Math.round(rect.width * dpr);
    const ch = Math.round(rect.height * dpr);
    if (canvas.width !== cw || canvas.height !== ch) {
      canvas.width = cw;
      canvas.height = ch;
    }

    ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
    const w = rect.width;
    const h = rect.height;

    // Fit 46m X (including coastal ocean margin) x 62m Z nicely in viewport
    const pad = 28;
    const scale = Math.min((w - pad * 2) / 46, (h - pad * 2) / 60);
    const ox = w * 0.54;
    const oy = h * 0.5;
    state.transform = { scale, ox, oy };

    // 1. Coastal ocean backdrop
    const bgGrad = ctx.createLinearGradient(0, 0, w, 0);
    bgGrad.addColorStop(0, '#0f4c70');
    bgGrad.addColorStop(0.28, '#17668f');
    bgGrad.addColorStop(0.38, '#132533');
    bgGrad.addColorStop(1, '#10161e');
    ctx.fillStyle = bgGrad;
    ctx.fillRect(0, 0, w, h);

    // Subtle ocean wave contour lines on the west vista
    const [pierLeftX] = worldToScreen(-17, 0);
    ctx.strokeStyle = 'rgba(130, 212, 245, 0.14)';
    ctx.lineWidth = 1.5;
    for (let i = 1; i <= 7; i++) {
      const wx = pierLeftX - i * 18;
      if (wx < 0) break;
      ctx.beginPath();
      ctx.moveTo(wx, 12);
      ctx.bezierCurveTo(wx - 7, h * 0.33, wx + 7, h * 0.66, wx - 4, h - 12);
      ctx.stroke();
    }

    // Distant vista callout (West ocean)
    ctx.fillStyle = 'rgba(176, 229, 250, 0.72)';
    ctx.font = '600 10px ui-monospace, monospace';
    ctx.textAlign = 'right';
    ctx.fillText('COASTAL BAY · OCEAN VISTA', Math.max(120, pierLeftX - 16), 24);
    ctx.fillText('HARBOR CRANES & LIGHTHOUSE', Math.max(120, pierLeftX - 16), 38);

    // 2. Arena footprint & subtle 2m tactical grid
    const [ax0, az0] = worldToScreen(-17, -27);
    const arenaW = 34 * scale;
    const arenaH = 54 * scale;
    ctx.fillStyle = '#262d36';
    ctx.fillRect(ax0, az0, arenaW, arenaH);

    ctx.strokeStyle = 'rgba(255,255,255,0.045)';
    ctx.lineWidth = 1;
    ctx.beginPath();
    for (let x = -16; x <= 16; x += 2) {
      const [sx] = worldToScreen(x, 0);
      ctx.moveTo(sx, az0);
      ctx.lineTo(sx, az0 + arenaH);
    }
    for (let z = -26; z <= 26; z += 2) {
      const [, sy] = worldToScreen(0, z);
      ctx.moveTo(ax0, sy);
      ctx.lineTo(ax0 + arenaW, sy);
    }
    ctx.stroke();

    // 3. Draw static geometry in elevation order (decks -> trench -> cover -> high ground)
    const layerRank = {
      deck: 0,
      trench_wall: 1,
      ramp: 2,
      crouch_cover: 3,
      full_cover: 4,
      ladder: 5,
      high_ground: 6,
    };

    const drawList = [...(state.mapData.staticGeometry || []), ...(state.mapData.instancedProps || [])]
      .map((item) => ({ item, role: classifyCoverRole(item) }))
      .sort((a, b) => (layerRank[a.role] ?? 3) - (layerRank[b.role] ?? 3));

    for (const { item, role } of drawList) {
      let fill = MATERIAL_COLORS[item.materialId] || '#888';
      let stroke = 'rgba(12, 16, 22, 0.65)';
      let lw = 1;

      if (role === 'deck') {
        fill = item.id === 'trench_floor_main'
          ? '#2c3d46'
          : item.materialId === 'brick_coastal_pier'
            ? '#6c4036'
            : '#3d444d';
        stroke = item.id === 'trench_floor_main' ? '#49a6c8' : 'rgba(255,255,255,0.07)';
        lw = item.id === 'trench_floor_main' ? 1.5 : 1;
      } else if (state.showCoverBands) {
        if (role === 'crouch_cover') {
          fill = 'rgba(244, 196, 68, 0.86)';
          stroke = '#fff2c2';
        } else if (role === 'full_cover') {
          fill = 'rgba(232, 96, 70, 0.88)';
          stroke = '#ffd4c9';
        } else if (role === 'high_ground') {
          fill = 'rgba(84, 196, 240, 0.86)';
          stroke = '#d6f5ff';
        } else if (role === 'ramp') {
          fill = 'rgba(92, 206, 146, 0.82)';
          stroke = '#d8ffea';
        }
      } else if (role === 'high_ground') {
        fill = 'rgba(92, 148, 174, 0.82)';
        stroke = '#bce8fb';
        lw = 1.4;
      } else if (role === 'ramp') {
        fill = '#6b7d85';
        stroke = '#a4d9c4';
      }

      if (item.id === 'east_tent_north_canopy' || item.id === 'east_tent_south_canopy') {
        fill = state.showCoverBands ? 'rgba(120, 176, 98, 0.55)' : 'rgba(96, 109, 68, 0.62)';
        stroke = '#a9bd7e';
      }

      drawRotatedRect(
        item.position[0],
        item.position[2],
        item.size[0],
        item.size[2],
        item.rotationDeg?.[1] || 0,
        fill,
        stroke,
        lw
      );
    }

    // Highlight pass-through container interior arrow
    const [pcx, pcz] = worldToScreen(-3.35, -6.09);
    ctx.save();
    ctx.translate(pcx, pcz);
    ctx.rotate(-24 * (Math.PI / 180));
    ctx.strokeStyle = '#7bf5e8';
    ctx.lineWidth = 1.5;
    ctx.setLineDash([4, 3]);
    ctx.beginPath();
    ctx.moveTo(0, -2.5 * scale);
    ctx.lineTo(0, 2.5 * scale);
    ctx.stroke();
    ctx.restore();

    // 4. Nav Graph overlay
    if (state.showNav) {
      const navMap = new Map(state.mapData.navNodes.map((n) => [n.id, n]));
      ctx.strokeStyle = 'rgba(116, 212, 255, 0.34)';
      ctx.lineWidth = 1.2;
      ctx.beginPath();
      for (const n of state.mapData.navNodes) {
        const [x1, y1] = worldToScreen(n.position[0], n.position[2]);
        for (const lid of n.links) {
          const target = navMap.get(lid);
          if (!target || n.id > target.id) continue;
          const [x2, y2] = worldToScreen(target.position[0], target.position[2]);
          ctx.moveTo(x1, y1);
          ctx.lineTo(x2, y2);
        }
      }
      ctx.stroke();

      for (const n of state.mapData.navNodes) {
        const [nx, ny] = worldToScreen(n.position[0], n.position[2]);
        const isExit = n.id.startsWith('exit_');
        ctx.fillStyle = isExit ? '#50e3a4' : '#74d4ff';
        ctx.beginPath();
        ctx.arc(nx, ny, isExit ? 3.5 : 2.6, 0, Math.PI * 2);
        ctx.fill();
      }
    }

    // 5. Score team spawns & draw live eye-height LOS sightlines
    const scores = scoreTeamSpawns(state.mapData, state.colliders, state.team, [state.enemy], []);
    updateSidebar(scores);

    if (state.showSightlines) {
      const [ex, ey] = worldToScreen(state.enemy[0], state.enemy[2]);
      for (const entry of scores) {
        const sl = entry.sightlines[0];
        if (!sl) continue;
        const [tx, ty] = worldToScreen(sl.hitPoint[0], sl.hitPoint[2]);
        ctx.save();
        if (sl.blocked) {
          ctx.strokeStyle = 'rgba(72, 214, 146, 0.55)';
          ctx.lineWidth = 1.3;
          ctx.setLineDash([5, 4]);
        } else {
          ctx.strokeStyle = 'rgba(255, 76, 68, 0.92)';
          ctx.lineWidth = 2.2;
        }
        ctx.beginPath();
        ctx.moveTo(ex, ey);
        ctx.lineTo(tx, ty);
        ctx.stroke();
        ctx.restore();

        if (sl.blocked) {
          ctx.strokeStyle = '#ffd166';
          ctx.lineWidth = 1.6;
          ctx.beginPath();
          ctx.moveTo(tx - 3.5, ty - 3.5);
          ctx.lineTo(tx + 3.5, ty + 3.5);
          ctx.moveTo(tx + 3.5, ty - 3.5);
          ctx.lineTo(tx - 3.5, ty + 3.5);
          ctx.stroke();
        }
      }
    }

    // 6. Draw all 12 spawn markers
    const bestId = scores[0]?.spawn.id;
    const scoreById = new Map(scores.map((s) => [s.spawn.id, s]));
    for (const sp of state.mapData.spawns) {
      const [sx, sy] = worldToScreen(sp.position[0], sp.position[2]);
      const isActiveTeam = sp.team === state.team;
      const sc = scoreById.get(sp.id);
      const isBest = sp.id === bestId;
      const exposed = sc && sc.enemiesWithLOS > 0;

      ctx.save();
      ctx.beginPath();
      ctx.arc(sx, sy, isBest ? 7.5 : isActiveTeam ? 5.5 : 4, 0, Math.PI * 2);
      ctx.fillStyle = isBest
        ? '#35d07f'
        : exposed
          ? '#ef4444'
          : isActiveTeam
            ? '#38bdf8'
            : 'rgba(148, 163, 184, 0.45)';
      ctx.fill();
      ctx.lineWidth = isBest ? 2.2 : 1.2;
      ctx.strokeStyle = '#ffffff';
      ctx.stroke();

      if (isActiveTeam && sc) {
        ctx.fillStyle = '#f8fafc';
        ctx.font = '700 10px ui-monospace, monospace';
        ctx.textAlign = 'center';
        ctx.fillText(Math.round(sc.score), sx, sy - 10);
      }
      ctx.restore();
    }

    // 7. Hostile operator marker (draggable)
    const [ex, ey] = worldToScreen(state.enemy[0], state.enemy[2]);
    ctx.save();
    ctx.beginPath();
    ctx.arc(ex, ey, 11, 0, Math.PI * 2);
    ctx.fillStyle = 'rgba(239, 68, 68, 0.24)';
    ctx.fill();
    ctx.beginPath();
    ctx.arc(ex, ey, 6, 0, Math.PI * 2);
    ctx.fillStyle = '#ff3b30';
    ctx.fill();
    ctx.lineWidth = 2;
    ctx.strokeStyle = '#fff';
    ctx.stroke();
    ctx.fillStyle = '#ffd6d4';
    ctx.font = '700 10px ui-monospace, monospace';
    ctx.textAlign = 'left';
    ctx.fillText('HOSTILE (DRAG/CLICK)', ex + 11, ey + 3);
    ctx.restore();

    // 8. Zone & structural callout labels
    const labels = [
      { x: 0, z: -23.4, text: 'NORTH RADAR OFFICE', color: '#f8fafc' },
      { x: 0, z: -15.6, text: 'NORTH GANTRY CATWALK (+3.4m)', color: '#c8f1ff' },
      { x: 0, z: 0.0, text: 'SUNKEN CROSS-LANE TRENCH (-1.6m)', color: '#9ee8ff' },
      { x: -13.2, z: -1.8, text: 'WEST BRICK PIER', color: '#f6d1c6' },
      { x: 12.6, z: -11.4, text: 'EAST SUPPLY YARD', color: '#dce8c5' },
      { x: 0, z: 15.6, text: 'SOUTH GANTRY CATWALK (+3.4m)', color: '#c8f1ff' },
      { x: 0, z: 23.4, text: 'SOUTH CUSTOMS SHED', color: '#f8fafc' },
    ];
    ctx.font = '700 10px ui-monospace, monospace';
    ctx.textAlign = 'center';
    for (const lb of labels) {
      const [lx, ly] = worldToScreen(lb.x, lb.z);
      ctx.fillStyle = 'rgba(10, 14, 20, 0.72)';
      const tw = ctx.measureText(lb.text).width + 10;
      ctx.fillRect(lx - tw * 0.5, ly - 8, tw, 15);
      ctx.fillStyle = lb.color;
      ctx.fillText(lb.text, lx, ly + 3);
    }

    // Arena boundary outline + scale ruler
    ctx.strokeStyle = 'rgba(226, 164, 59, 0.7)';
    ctx.lineWidth = 1.6;
    ctx.strokeRect(ax0, az0, arenaW, arenaH);

    ctx.fillStyle = '#e2a43b';
    ctx.font = '700 11px ui-monospace, monospace';
    ctx.textAlign = 'center';
    ctx.fillText('DRYDOCK-7 · 34m (W-E) × 54m (N-S) · RIGHT-HANDED Y-UP', ax0 + arenaW * 0.5, az0 - 10);
  }

  function updateButtons() {
    btnTeamNorth.setAttribute('aria-pressed', state.team === 0 ? 'true' : 'false');
    btnTeamNorth.classList.toggle('active', state.team === 0);
    btnTeamSouth.setAttribute('aria-pressed', state.team === 1 ? 'true' : 'false');
    btnTeamSouth.classList.toggle('active', state.team === 1);
    btnToggleNav.setAttribute('aria-pressed', state.showNav ? 'true' : 'false');
    btnToggleCover.setAttribute('aria-pressed', state.showCoverBands ? 'true' : 'false');
    btnToggleLos.setAttribute('aria-pressed', state.showSightlines ? 'true' : 'false');
  }

  function setEnemyFromEvent(e) {
    const rect = canvas.getBoundingClientRect();
    state.enemy = screenToWorld(e.clientX - rect.left, e.clientY - rect.top);
    render();
  }

  canvas.addEventListener('pointerdown', (e) => {
    state.dragging = true;
    canvas.setPointerCapture(e.pointerId);
    setEnemyFromEvent(e);
  });
  canvas.addEventListener('pointermove', (e) => {
    if (!state.dragging) return;
    setEnemyFromEvent(e);
  });
  canvas.addEventListener('pointerup', () => {
    state.dragging = false;
  });

  btnTeamNorth.addEventListener('click', () => {
    state.team = 0;
    updateButtons();
    render();
  });
  btnTeamSouth.addEventListener('click', () => {
    state.team = 1;
    updateButtons();
    render();
  });
  btnToggleNav.addEventListener('click', () => {
    state.showNav = !state.showNav;
    updateButtons();
    render();
  });
  btnToggleCover.addEventListener('click', () => {
    state.showCoverBands = !state.showCoverBands;
    updateButtons();
    render();
  });
  btnToggleLos.addEventListener('click', () => {
    state.showSightlines = !state.showSightlines;
    updateButtons();
    render();
  });

  for (const btn of document.querySelectorAll('[data-dd-scenario]')) {
    btn.addEventListener('click', () => {
      const sc = SCENARIOS[btn.getAttribute('data-dd-scenario')];
      if (!sc) return;
      state.team = sc.team;
      state.enemy = [...sc.enemy];
      updateButtons();
      render();
    });
  }

  for (const btn of document.querySelectorAll('[data-open-file]')) {
    btn.addEventListener('click', () => {
      const filePath = btn.getAttribute('data-open-file');
      if (filePath && onOpenFile) onOpenFile(filePath);
    });
  }

  window.addEventListener('resize', render);

  let loaded = false;
  async function ensureLoaded() {
    if (!loaded) {
      loaded = true;
      const res = await fetch('/api/drydock7-map.json');
      state.mapData = await res.json();
      state.colliders = buildColliders(state.mapData);
      if (summaryEl) {
        const m = state.mapData.metrics;
        summaryEl.textContent = '';
        const pairs = [
          ['Dimensions', `${state.mapData.bounds.widthMeters}m × ${state.mapData.bounds.lengthMeters}m`],
          ['Eye / Crouch / Full', `${m.playerEyeHeight}m / ${m.crouchCoverHeight}m / ${m.fullCoverHeight}m+`],
          ['Catwalk / Trench', `+${m.catwalkDeckHeight}m / ${m.trenchFloorDepth}m`],
          ['Static / Instanced', `${state.mapData.staticGeometry.length} / ${state.mapData.instancedProps.length} props`],
          ['Spawns / Nav Nodes', `${state.mapData.spawns.length} / ${state.mapData.navNodes.length}`],
        ];
        for (const [k, v] of pairs) {
          const dk = document.createElement('span');
          dk.textContent = k;
          const dv = document.createElement('span');
          dv.textContent = v;
          summaryEl.appendChild(dk);
          summaryEl.appendChild(dv);
        }
      }
      updateButtons();
    }
    requestAnimationFrame(render);
  }

  return { ensureLoaded, render };
}
