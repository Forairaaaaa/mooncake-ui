import createGallery from "./gallery_wasm.js";

const root = document.documentElement;
const frame = document.getElementById("frame");
const screen = document.getElementById("screen");
const status = document.getElementById("status");
const handles = [...frame.querySelectorAll("[data-handle]")];
const context = screen.getContext("2d", { alpha: true });
const clamp = (value, low, high) => Math.min(high, Math.max(low, value));
const dpr = () => Math.min(window.devicePixelRatio || 1, 2);
const minPixels = 160;
const maxWidth = 1200;
const maxHeight = 900;
const cornerInset = 0.293;
const littleEndian = new Uint8Array(new Uint32Array([1]).buffer)[0] === 1;
const expandedPaper = littleEndian ? 0xfff7f3f7 : 0xf7f3f7ff;
const studioPaper = littleEndian ? 0xfff0f0f0 : 0xf0f0f0ff;
const keys = { ArrowUp: 1, ArrowDown: 2, ArrowLeft: 3, ArrowRight: 4, Enter: 5, " ": 5 };
const arrows = { ArrowUp: [0, -1], ArrowDown: [0, 1], ArrowLeft: [-1, 0], ArrowRight: [1, 0] };

function screenLimits() {
  const minSize = Math.ceil(minPixels / Math.min(1, dpr()));
  return {
    minSize,
    maxW: Math.max(minSize, root.clientWidth - 48),
    maxH: Math.max(minSize, root.clientHeight - 48),
  };
}

function fitShape(shape) {
  const { minSize, maxW, maxH } = screenLimits();
  const scale = Math.min(1, maxW / shape.width, maxH / shape.height);
  const width = Math.max(minSize, shape.width * scale);
  const height = Math.max(minSize, shape.height * scale);
  return { width, height, radius: shape.radius * scale };
}

function toRenderShape(width, height, radius) {
  const scale = Math.min(dpr(), maxWidth / width, maxHeight / height);
  const w = Math.round(width * scale);
  const h = Math.round(height * scale);
  return {
    width: w,
    height: h,
    radius: Math.min(Math.round(radius * scale), Math.floor(Math.min(w, h) / 2)),
  };
}

function copyRect(heap, pointer, image, paperWords, x, y, width, height) {
  const stride = image.width;
  const end = (y + height) * stride + x;
  // Full-width rows are contiguous and can be copied as one span.
  const pixelsPerSpan = width === stride ? width * height : width;
  const step = width === stride ? pixelsPerSpan : stride;
  for (let start = y * stride + x; start < end; start += step) {
    const stop = start + pixelsPerSpan;
    image.data.set(heap.subarray(pointer + 4 * start, pointer + 4 * stop), 4 * start);
    if (paperWords !== null) {
      for (let i = start; i < stop; ++i) {
        if (paperWords[i] === expandedPaper) {
          paperWords[i] = studioPaper;
        }
      }
    }
  }
  context.putImageData(image, 0, 0, x, y, width, height);
}

function readFrame(wasm, image, imageWords, info) {
  const pointer = wasm._mcui_fb_ptr() >>> 0;
  if (pointer === 0 || wasm._mcui_fb_bytes() !== image.data.length) {
    return;
  }
  const heap = wasm.HEAPU8;
  const paperWords = info.dark_theme ? null : imageWords;
  if (info.full_frame || info.dirty_rects.length === 0) {
    copyRect(heap, pointer, image, paperWords, 0, 0, image.width, image.height);
    return;
  }
  for (const { x, y, width, height } of info.dirty_rects) {
    copyRect(heap, pointer, image, paperWords, x, y, width, height);
  }
}

async function start() {
  const wasm = await createGallery();
  let shape = fitShape({ width: 520, height: 364, radius: 22 });
  let pixels = toRenderShape(shape.width, shape.height, shape.radius);
  let image;
  let imageWords;
  let animationFrame = null;
  let pendingShape = null;
  let lastTick = null;
  let drag = null;
  let canvasPointer = null;
  let pageIndex = 0;

  if (!wasm._mcui_init(pixels.width, pixels.height, pixels.radius)) {
    throw new Error("Gallery initialization failed.");
  }

  function frameStats() {
    return JSON.parse(wasm.UTF8ToString(wasm._mcui_stats_json()));
  }

  function stats() {
    return Object.assign(frameStats(), {
      css_width: shape.width, css_height: shape.height, css_radius: shape.radius,
    });
  }

  function syncShape() {
    frame.style.setProperty("--screen-w", `${shape.width}px`);
    frame.style.setProperty("--screen-h", `${shape.height}px`);
    frame.style.setProperty("--screen-r", `${shape.radius}px`);
    frame.style.setProperty("--radius-grip", `${20 + cornerInset * shape.radius}px`);
    if (!image || screen.width !== pixels.width || screen.height !== pixels.height) {
      screen.width = pixels.width;
      screen.height = pixels.height;
      image = context.createImageData(pixels.width, pixels.height);
      imageWords = new Uint32Array(image.data.buffer, image.data.byteOffset, image.data.length / 4);
    }
  }

  function requestTick() {
    if (animationFrame === null) {
      animationFrame = requestAnimationFrame(tick);
    }
  }

  function resize(width, height, radius, schedule = true) {
    if (!Number.isFinite(width) || !Number.isFinite(height) || !Number.isFinite(radius) ||
        width <= 0 || height <= 0) {
      return false;
    }
    const corner = clamp(radius, 0, Math.min(width, height) / 2);
    const target = toRenderShape(width, height, corner);
    if (target.width < minPixels || target.height < minPixels) {
      return false;
    }
    if (target.width !== pixels.width || target.height !== pixels.height ||
        target.radius !== pixels.radius) {
      if (!wasm._mcui_resize(target.width, target.height, target.radius)) {
        return false;
      }
      pixels = target;
    }
    if (shape.width !== width || shape.height !== height || shape.radius !== corner ||
        screen.width !== pixels.width || screen.height !== pixels.height) {
      shape = { width, height, radius: corner };
      syncShape();
    }
    if (schedule) {
      requestTick();
    }
    return true;
  }

  function tick(now) {
    animationFrame = null;
    if (pendingShape) {
      const { width, height, radius } = pendingShape;
      pendingShape = null;
      resize(width, height, radius, false);
    }

    const time = Math.round(now);
    const step = lastTick === null ? 16 : clamp(time - lastTick, 1, 64);
    const painted = wasm._mcui_tick(step);
    const info = frameStats();
    if (painted) {
      readFrame(wasm, image, imageWords, info);
    }
    const theme = info.dark_theme ? "dark" : "light";
    if (root.dataset.theme !== theme) {
      root.dataset.theme = theme;
    }
    pageIndex = info.page_index;
    const error = info.status > 1 ? "The display could not render this frame." : "";
    if (status.textContent !== error) {
      status.textContent = error;
    }
    lastTick = info.animating ? time : null;
    if (info.animating) {
      requestTick();
    }
  }

  function setPage(index) {
    wasm._mcui_set_page(index);
    requestTick();
  }

  function setTheme(dark) {
    wasm._mcui_set_theme(Number(Boolean(dark)));
    requestTick();
  }

  function startDrag(event) {
    if (drag || canvasPointer !== null || event.button !== 0) {
      return;
    }
    event.preventDefault();
    const target = event.currentTarget;
    target.setPointerCapture(event.pointerId);
    frame.dataset.resizing = "";
    target.dataset.dragging = "";
    drag = { ...shape, target, pointer: event.pointerId, handle: target.dataset.handle,
             x: event.clientX, y: event.clientY };
  }

  function resizedShape(origin, handle, dx, dy) {
    const { minSize, maxW, maxH } = screenLimits();
    let { width, height, radius } = origin;
    if (handle === "r") {
      radius += (dx + dy) / (2 * cornerInset);
    } else {
      const x = handle.includes("e") - handle.includes("w");
      const y = handle.includes("s") - handle.includes("n");
      width = clamp(origin.width + 2 * x * dx, minSize, maxW);
      height = clamp(origin.height + 2 * y * dy, minSize, maxH);
      // Keep the aspect ratio inside the renderable range when the backing scale is capped.
      if (x) {
        width = Math.min(width, height * maxWidth / minPixels);
      }
      if (y) {
        height = Math.min(height, width * maxHeight / minPixels);
      }
    }
    return { width, height, radius };
  }

  function moveDrag(event) {
    if (event.pointerId === drag?.pointer) {
      pendingShape = resizedShape(drag, drag.handle, event.clientX - drag.x, event.clientY - drag.y);
      requestTick();
    }
  }

  function endDrag(event) {
    if (event.pointerId !== drag?.pointer) {
      return;
    }
    if (event.type === "pointerup") {
      moveDrag(event);
    }
    delete drag.target.dataset.dragging;
    delete frame.dataset.resizing;
    drag = null;
  }

  function handleKey(event) {
    const delta = arrows[event.key];
    if (!delta) {
      return;
    }
    event.preventDefault();
    const step = event.shiftKey ? 8 : 2;
    const { width, height, radius } = resizedShape(
      shape, event.currentTarget.dataset.handle, delta[0] * step, delta[1] * step,
    );
    resize(width, height, radius);
  }

  function sendPointer(type, event) {
    const rect = screen.getBoundingClientRect();
    const x = Math.floor((event.clientX - rect.left) * pixels.width / rect.width);
    const y = Math.floor((event.clientY - rect.top) * pixels.height / rect.height);
    wasm._mcui_pointer(type, x, y, event.timeStamp >>> 0);
    requestTick();
  }

  screen.addEventListener("pointerdown", (event) => {
    if (canvasPointer !== null || drag || event.button !== 0) {
      return;
    }
    event.preventDefault();
    if (frame.contains(document.activeElement)) {
      document.activeElement.blur();
    }
    canvasPointer = event.pointerId;
    screen.setPointerCapture(event.pointerId);
    sendPointer(0, event);
  });
  screen.addEventListener("pointermove", (event) => {
    if (canvasPointer === event.pointerId) {
      sendPointer(1, event);
    }
  });
  for (const type of ["pointerup", "pointercancel", "lostpointercapture"]) {
    screen.addEventListener(type, (event) => {
      if (canvasPointer === event.pointerId) {
        sendPointer(2, event);
        canvasPointer = null;
      }
    });
  }

  for (const type of ["keydown", "keyup"]) {
    window.addEventListener(type, (event) => {
      const code = keys[event.key];
      if (code && !event.defaultPrevented && !event.target.closest?.("[data-handle]")) {
        event.preventDefault();
        if (!event.repeat || code < 5) {
          wasm._mcui_key(code, Number(type === "keydown"), event.timeStamp >>> 0);
          requestTick();
        }
      }
    });
  }

  screen.addEventListener("wheel", (event) => {
    if ((pageIndex === 5 || pageIndex === 6) && event.deltaY !== 0) {
      event.preventDefault();
      wasm._mcui_wheel(Math.sign(event.deltaY), event.timeStamp >>> 0);
      requestTick();
    }
  }, { passive: false });

  for (const handle of handles) {
    handle.disabled = false;
    handle.addEventListener("pointerdown", startDrag);
    handle.addEventListener("pointermove", moveDrag);
    handle.addEventListener("pointerup", endDrag);
    handle.addEventListener("pointercancel", endDrag);
    handle.addEventListener("lostpointercapture", endDrag);
    handle.addEventListener("keydown", handleKey);
  }

  function followViewport() {
    const { width, height, radius } = fitShape(shape);
    resize(width, height, radius);
  }

  function observeDpr() {
    const resolution = window.devicePixelRatio || 1;
    window.matchMedia(`(resolution: ${resolution}dppx)`).addEventListener("change", () => {
      followViewport();
      observeDpr();
    }, { once: true });
  }

  syncShape();
  window.__mcui = { resize: (w, h, r) => resize(w, h, r), setPage, setTheme, stats };
  window.addEventListener("resize", followViewport);
  observeDpr();
  requestTick();
}

start().catch((error) => {
  status.textContent = "Could not start the gallery. Reload to retry.";
  console.error(error);
});
