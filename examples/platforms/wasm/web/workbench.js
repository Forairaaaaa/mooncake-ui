import createMcuiWasm from "./mcui_example.js";

const appShell = document.getElementById("app");
const stage = document.getElementById("stage");
const frame = document.getElementById("frame");
const display = document.getElementById("display");
const canvasGl = document.getElementById("canvas-gl");
const canvas2d = document.getElementById("canvas-2d");
const canvasDirty = document.getElementById("canvas-dirty");
const statusEl = document.getElementById("status");
const hudEl = document.getElementById("hud");
const appListEl = document.getElementById("app-list");
const examplesSection = document.getElementById("examples-section");
const btnWebgl = document.getElementById("btn-webgl");
const btnCpu = document.getElementById("btn-cpu");
const btnThemeAuto = document.getElementById("btn-theme-auto");
const btnThemeLight = document.getElementById("btn-theme-light");
const btnThemeDark = document.getElementById("btn-theme-dark");
const presetsEl = document.getElementById("presets");
const presetButtons = [...document.querySelectorAll("[data-preset]")];
const [phoneWidth, phoneHeight, phoneRadius] =
  document.getElementById("phone-preset").dataset.preset.split(",").map(Number);
const toggleLock = document.getElementById("toggle-lock");
const dirtyRow = document.getElementById("dirty-row");
const toggleDirty = document.getElementById("toggle-dirty");
const stSize = document.getElementById("st-size");
const stFps = document.getElementById("st-fps");
const stBackend = document.getElementById("st-backend");
const handles = [...frame.querySelectorAll("[data-handle]")];
const systemDarkQuery = window.matchMedia("(prefers-color-scheme: dark)");

const ctx2d = canvas2d.getContext("2d", { alpha: false });
const ctxDirty = canvasDirty.getContext("2d", { alpha: true });

const clamp = (v, lo, hi) => Math.min(hi, Math.max(lo, v));
const minPixels = 160;
const maxWidth = 1200;
const maxHeight = 1280;
const cornerInset = 0.293;
const keys = {
  ArrowUp: 1,
  ArrowDown: 2,
  ArrowLeft: 3,
  ArrowRight: 4,
  Enter: 5,
  " ": 5,
  Escape: 6,
  Backspace: 6,
};
const arrows = {
  ArrowUp: [0, -1],
  ArrowDown: [0, 1],
  ArrowLeft: [-1, 0],
  ArrowRight: [1, 0],
};

function stageLimits() {
  const rect = stage.getBoundingClientRect();
  return {
    maxW: Math.max(minPixels, Math.min(maxWidth, Math.floor(rect.width - 56))),
    maxH: Math.max(minPixels, Math.min(maxHeight, Math.floor(rect.height - 64))),
  };
}

function maxCornerRadius(width, height) {
  const shortSide = Math.min(width, height);
  const longSide = Math.max(width, height);
  if (shortSide <= 0) return 0;
  const aspect = longSide / shortSide;
  const t = clamp((aspect - 1.0) / 0.2, 0, 1);
  const ratio = 0.5 - 0.25 * t;
  return Math.floor(shortSide * ratio);
}

function isPhoneSize({ width, height }) {
  return width === phoneWidth && height === phoneHeight;
}

function previewScale({ width, height }) {
  const { maxW, maxH } = stageLimits();
  return Math.min(1, maxW / width, maxH / height);
}

function fitToStage(shape) {
  const scale = isPhoneSize(shape) ? 1 : previewScale(shape);
  const width = Math.max(minPixels, Math.round(shape.width * scale));
  const height = Math.max(minPixels, Math.round(shape.height * scale));
  const radius = clamp(Math.round(shape.radius * scale), 0, maxCornerRadius(width, height));
  return { width, height, radius };
}

async function start() {
  const params = new URLSearchParams(window.location.search);
  const requestedTheme = params.get("theme");
  let themeMode =
    requestedTheme === "light" || requestedTheme === "dark" || requestedTheme === "auto"
      ? requestedTheme
      : "auto";
  let viewportLocked = params.get("lock") === "1" || params.get("lock") === "true";

  function syncThemeUi() {
    btnThemeAuto.setAttribute("aria-pressed", String(themeMode === "auto"));
    btnThemeLight.setAttribute("aria-pressed", String(themeMode === "light"));
    btnThemeDark.setAttribute("aria-pressed", String(themeMode === "dark"));
    const resolved = themeMode === "auto" ? (systemDarkQuery.matches ? "dark" : "light") : themeMode;
    if (document.documentElement.dataset.theme !== resolved) {
      document.documentElement.dataset.theme = resolved;
    }
  }

  function setTheme(mode) {
    if (mode !== "auto" && mode !== "light" && mode !== "dark") return;
    themeMode = mode;
    syncThemeUi();
  }

  syncThemeUi();
  systemDarkQuery.addEventListener("change", syncThemeUi);

  const wasm = await createMcuiWasm();
  const apps = JSON.parse(wasm.UTF8ToString(wasm._mcui_app_info_json()));
  const requestedId = params.get("app") || window.location.hash.replace(/^#/, "");
  let currentApp = Math.max(0, apps.findIndex((a) => a.id === requestedId));
  const preferWebgl = params.get("renderer") !== "cpu";

  const initialRaw = {
    width: Number(params.get("w")) || apps[currentApp].width,
    height: Number(params.get("h")) || apps[currentApp].height,
    radius: params.has("r") ? Number(params.get("r")) : apps[currentApp].radius,
  };
  let shape = fitToStage(initialRaw);
  let image = null;
  let pendingShape = null;
  let drag = null;
  let canvasPointer = null;
  let lastNow = performance.now();
  let fpsCount = 0;
  let fpsWindowStart = lastNow;
  let measuredFps = 0;
  let lastStatsUpdate = 0;

  function fitPreview() {
    const scale = previewScale(shape);
    frame.style.setProperty("--screen-w", `${shape.width * scale}px`);
    frame.style.setProperty("--screen-h", `${shape.height * scale}px`);
    frame.style.setProperty("--screen-r", `${shape.radius * scale}px`);
    frame.style.setProperty("--radius-grip", `${20 + cornerInset * shape.radius * scale}px`);
    frame.classList.toggle("phone", isPhoneSize(shape) && shape.radius === phoneRadius);
  }

  function applyCanvasSizes() {
    fitPreview();
    for (const c of [canvasGl, canvas2d, canvasDirty]) {
      if (c.width !== shape.width || c.height !== shape.height) {
        c.width = shape.width;
        c.height = shape.height;
      }
    }
    image = ctx2d.createImageData(shape.width, shape.height);
    hudEl.textContent = `${shape.width} × ${shape.height} · r${shape.radius}`;
  }

  applyCanvasSizes();
  if (!wasm._mcui_init(shape.width, shape.height, shape.radius, currentApp, preferWebgl ? 1 : 0)) {
    throw new Error("WASM host initialization failed.");
  }
  statusEl.textContent = "";

  const reducedMotion = window.matchMedia("(prefers-reduced-motion: reduce)");
  const isAppOpening = () => apps[currentApp].id === "l1_app_opening";
  function syncMotion() {
    if (isAppOpening()) {
      wasm._mcui_key(100, reducedMotion.matches ? 1 : 0);
    }
  }
  syncMotion();
  reducedMotion.addEventListener("change", syncMotion);

  function syncLockUi() {
    toggleLock.checked = viewportLocked;
    frame.dataset.locked = String(viewportLocked);
    presetsEl.dataset.disabled = String(viewportLocked);
    for (const btn of presetButtons) {
      btn.disabled = viewportLocked;
    }
    for (const handle of handles) {
      handle.disabled = viewportLocked;
    }
    if (viewportLocked && drag) {
      delete drag.target.dataset.dragging;
      delete frame.dataset.resizing;
      drag = null;
      pendingShape = null;
    }
  }

  function setLocked(locked) {
    viewportLocked = Boolean(locked);
    syncLockUi();
  }

  function syncRendererUi() {
    const mode = wasm._mcui_renderer_mode();
    const glAvail = wasm._mcui_webgl_available() !== 0;
    const isGl = mode === 1;
    display.dataset.renderer = isGl ? "webgl2" : "cpu";
    btnWebgl.setAttribute("aria-pressed", String(isGl));
    btnCpu.setAttribute("aria-pressed", String(!isGl));
    btnWebgl.disabled = !glAvail;
    btnWebgl.title = glAvail ? "Replay DisplayList on WebGL 2.0 GPU" : "WebGL 2.0 unavailable";
    dirtyRow.dataset.disabled = String(isGl);
    display.dataset.showDirty = String(!isGl && toggleDirty.checked);
  }

  function renderSidebar() {
    if (apps.length <= 1) {
      examplesSection.style.display = "none";
      return;
    }
    appListEl.innerHTML = "";
    apps.forEach((app, idx) => {
      const btn = document.createElement("button");
      btn.type = "button";
      btn.className = "app-item";
      btn.setAttribute("aria-current", String(idx === currentApp));
      btn.innerHTML = `
        <div class="app-row">
          <span class="app-name">${app.title}</span>
          <span class="layer-pill">${app.layer}</span>
        </div>
        <div class="app-sub">${app.subtitle}</div>
      `;
      btn.addEventListener("click", () => selectApp(idx));
      appListEl.appendChild(btn);
    });
  }

  function selectApp(index) {
    if (index < 0 || index >= apps.length) return;
    currentApp = index;
    const meta = apps[index];
    if (!viewportLocked) {
      shape = fitToStage({ width: meta.width, height: meta.height, radius: meta.radius });
      applyCanvasSizes();
    }
    wasm._mcui_select_app(index, shape.width, shape.height, shape.radius);
    syncMotion();
    if (apps.length > 1) {
      history.replaceState(null, "", `#${meta.id}`);
    }
    renderSidebar();
    syncRendererUi();
  }

  function resize(width, height, radius, force = false) {
    if (viewportLocked && !force) {
      return;
    }
    const w = clamp(Math.round(width), minPixels, maxWidth);
    const h = clamp(Math.round(height), minPixels, maxHeight);
    const r = clamp(Math.round(radius), 0, maxCornerRadius(w, h));
    if (w === shape.width && h === shape.height && r === shape.radius) return;
    shape = { width: w, height: h, radius: r };
    applyCanvasSizes();
    wasm._mcui_resize(w, h, r);
  }

  function presentCpu() {
    const ptr = wasm._mcui_rgba_ptr() >>> 0;
    const len = wasm._mcui_rgba_len() >>> 0;
    if (ptr === 0 || len !== image.data.length) return;
    image.data.set(wasm.HEAPU8.subarray(ptr, ptr + len));

    const dirtyCount = wasm._mcui_dirty_count() >>> 0;
    const rects = [];
    const stack = wasm.stackSave();
    try {
      const out = wasm.stackAlloc(16);
      const view = new Int32Array(wasm.HEAPU8.buffer, out, 4);
      for (let i = 0; i < dirtyCount; ++i) {
        if (wasm._mcui_dirty_rect(i, out)) {
          rects.push({ x: view[0], y: view[1], w: view[2], h: view[3] });
        }
      }
    } finally {
      wasm.stackRestore(stack);
    }

    if (rects.length === 0) {
      ctx2d.putImageData(image, 0, 0);
    } else {
      for (const r of rects) {
        ctx2d.putImageData(image, 0, 0, r.x, r.y, r.w, r.h);
      }
    }

    if (toggleDirty.checked) {
      ctxDirty.clearRect(0, 0, canvasDirty.width, canvasDirty.height);
      ctxDirty.strokeStyle = "#ff3b30";
      ctxDirty.lineWidth = 1;
      for (const r of rects) {
        ctxDirty.strokeRect(r.x + 0.5, r.y + 0.5, Math.max(0, r.w - 1), Math.max(0, r.h - 1));
      }
    }
  }

  function updateStats(now) {
    if (now - lastStatsUpdate < 250) return;
    lastStatsUpdate = now;
    const s = JSON.parse(wasm.UTF8ToString(wasm._mcui_stats_json()));
    stSize.textContent = `${s.width}×${s.height} · r${s.radius}`;
    stFps.textContent = `${measuredFps} fps · ${(s.frame_us / 1000).toFixed(1)} ms`;
    if (s.renderer === "webgl2") {
      stBackend.textContent = `WebGL2 (${s.native_draws} draws)`;
    } else {
      stBackend.textContent = `CPU (${s.dirty_pct.toFixed(0)}% · ${s.dirty_rects}r)`;
    }
  }

  function tick(now) {
    const dt = clamp(Math.round(now - lastNow), 0, 50);
    lastNow = now;
    if (pendingShape) {
      const next = pendingShape;
      pendingShape = null;
      resize(next.width, next.height, next.radius);
    }
    const presented = wasm._mcui_step(dt) !== 0;
    if (presented) {
      ++fpsCount;
      if (wasm._mcui_renderer_mode() === 0) {
        presentCpu();
      }
    }
    if (now - fpsWindowStart >= 500) {
      measuredFps = Math.round((fpsCount * 1000) / (now - fpsWindowStart));
      fpsCount = 0;
      fpsWindowStart = now;
    }
    updateStats(now);
    requestAnimationFrame(tick);
  }

  function resizedShape(origin, handle, dx, dy) {
    let { width, height, radius } = origin;
    dx /= origin.scale ?? 1;
    dy /= origin.scale ?? 1;
    if (handle === "r") {
      radius += (dx + dy) / (2 * cornerInset);
    } else {
      const x = (handle.includes("e") ? 1 : 0) - (handle.includes("w") ? 1 : 0);
      const y = (handle.includes("s") ? 1 : 0) - (handle.includes("n") ? 1 : 0);
      width = origin.width + 2 * x * dx;
      height = origin.height + 2 * y * dy;
    }
    return { width, height, radius };
  }

  for (const handle of handles) {
    handle.addEventListener("pointerdown", (e) => {
      if (viewportLocked || drag || canvasPointer !== null || e.button !== 0) return;
      e.preventDefault();
      handle.setPointerCapture(e.pointerId);
      frame.dataset.resizing = "";
      handle.dataset.dragging = "";
      drag = {
        ...shape,
        scale: previewScale(shape),
        target: handle,
        pointer: e.pointerId,
        handle: handle.dataset.handle,
        x: e.clientX,
        y: e.clientY,
      };
    });
    handle.addEventListener("pointermove", (e) => {
      if (e.pointerId === drag?.pointer) {
        pendingShape = resizedShape(drag, drag.handle, e.clientX - drag.x, e.clientY - drag.y);
      }
    });
    for (const ev of ["pointerup", "pointercancel", "lostpointercapture"]) {
      handle.addEventListener(ev, (e) => {
        if (e.pointerId !== drag?.pointer) return;
        if (ev === "pointerup") {
          pendingShape = resizedShape(drag, drag.handle, e.clientX - drag.x, e.clientY - drag.y);
        }
        delete drag.target.dataset.dragging;
        delete frame.dataset.resizing;
        drag = null;
      });
    }
    handle.addEventListener("keydown", (e) => {
      if (viewportLocked) return;
      const delta = arrows[e.key];
      if (!delta) return;
      e.preventDefault();
      const step = e.shiftKey ? 10 : 2;
      const next = resizedShape(shape, handle.dataset.handle, delta[0] * step, delta[1] * step);
      resize(next.width, next.height, next.radius);
    });
  }

  function sendPointer(type, e) {
    const rect = display.getBoundingClientRect();
    const x = Math.floor(((e.clientX - rect.left) * shape.width) / rect.width);
    const y = Math.floor(((e.clientY - rect.top) * shape.height) / rect.height);
    wasm._mcui_pointer(type, x, y);
  }

  display.addEventListener("pointerdown", (e) => {
    if (canvasPointer !== null || drag || e.button !== 0) return;
    e.preventDefault();
    canvasPointer = e.pointerId;
    display.setPointerCapture(e.pointerId);
    sendPointer(0, e);
  });
  display.addEventListener("pointermove", (e) => {
    if (canvasPointer === e.pointerId) sendPointer(1, e);
  });
  function cancelCardPress() {
    if (canvasPointer !== null && isAppOpening()) {
      canvasPointer = null;
      wasm._mcui_key(101, 1);
    }
  }
  window.addEventListener("blur", cancelCardPress);
  for (const ev of ["pointerup", "pointercancel", "lostpointercapture"]) {
    display.addEventListener(ev, (e) => {
      if (canvasPointer !== e.pointerId) return;
      if (ev !== "pointerup" && isAppOpening()) return cancelCardPress();
      sendPointer(2, e);
      canvasPointer = null;
    });
  }
  display.addEventListener("wheel", (e) => {
    if (e.deltaY !== 0) {
      e.preventDefault();
      wasm._mcui_wheel(Math.sign(e.deltaY));
    }
  }, { passive: false });

  for (const ev of ["keydown", "keyup"]) {
    window.addEventListener(ev, (e) => {
      const code = keys[e.key];
      if (code && !e.defaultPrevented && !e.target.closest?.("[data-handle]")) {
        e.preventDefault();
        if (!e.repeat || code <= 4) {
          wasm._mcui_key(code, ev === "keydown" ? 1 : 0);
        }
      }
    });
  }

  btnWebgl.addEventListener("click", () => {
    wasm._mcui_set_renderer(1);
    syncRendererUi();
  });
  btnCpu.addEventListener("click", () => {
    wasm._mcui_set_renderer(0);
    syncRendererUi();
  });
  btnThemeAuto.addEventListener("click", () => setTheme("auto"));
  btnThemeLight.addEventListener("click", () => setTheme("light"));
  btnThemeDark.addEventListener("click", () => setTheme("dark"));
  toggleLock.addEventListener("change", () => setLocked(toggleLock.checked));
  toggleDirty.addEventListener("change", () => {
    syncRendererUi();
    if (!toggleDirty.checked) {
      ctxDirty.clearRect(0, 0, canvasDirty.width, canvasDirty.height);
    }
  });

  document.getElementById("collapse-sb").addEventListener("click", () => {
    appShell.dataset.sidebar = "collapsed";
  });
  document.getElementById("open-sb").addEventListener("click", () => {
    delete appShell.dataset.sidebar;
  });

  for (const btn of presetButtons) {
    btn.addEventListener("click", () => {
      if (viewportLocked) return;
      const [w, h, r] = btn.dataset.preset.split(",").map(Number);
      const fitted = fitToStage({ width: w, height: h, radius: r });
      resize(fitted.width, fitted.height, fitted.radius);
    });
  }

  window.addEventListener("resize", () => {
    if (viewportLocked || isPhoneSize(shape)) return;
    const fitted = fitToStage(shape);
    resize(fitted.width, fitted.height, fitted.radius);
  });
  new ResizeObserver(fitPreview).observe(stage);

  renderSidebar();
  syncRendererUi();
  syncLockUi();
  syncThemeUi();
  window.__mcui = {
    selectApp,
    resize,
    setTheme,
    setLocked,
    setRenderer: (mode) => {
      wasm._mcui_set_renderer(mode === "webgl2" || mode === 1 ? 1 : 0);
      syncRendererUi();
    },
    stats: () => JSON.parse(wasm.UTF8ToString(wasm._mcui_stats_json())),
  };
  requestAnimationFrame(tick);
}

start().catch((err) => {
  statusEl.textContent = "Failed to initialize MooncakeUI WASM workbench.";
  console.error(err);
});
