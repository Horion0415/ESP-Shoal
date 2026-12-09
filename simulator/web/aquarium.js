const byId = (id) => document.getElementById(id);
const canvas = byId("tank");
const context = canvas.getContext("2d", { alpha: false });
const dirtyCanvas = byId("dirty-overlay");
const dirtyCtx = dirtyCanvas.getContext("2d");
const detail = byId("detail");
const detailContext = detail.getContext("2d", { alpha: false });

const image = context.createImageData(canvas.width, canvas.height);
const colors = new Uint32Array(65536);
const buffer = new Uint32Array(image.data.buffer);
for (let n = 0; n < 65536; n++) {
  const r = n >>> 11;
  const g = (n >>> 5) & 63;
  const b = n & 31;
  colors[n] =
    (0xff000000 |
      (((b << 3) | (b >>> 2)) << 16) |
      (((g << 2) | (g >>> 4)) << 8) |
      ((r << 3) | (r >>> 2))) >>>
    0;
}

const SPECIES_THUMB = {
  "neon-tetra": "tetra.png",
  "bronze-cory": "cory.png",
  "cherry-barb": "cherry-barb.png",
  harlequin: "harlequin.png",
  "honey-gourami": "honey-gourami.png",
  "panda-cory": "panda-cory.png",
  discus: "discus.png",
  angelfish: "angelfish.png",
  betta: "betta.png",
  pleco: "pleco.png",
  clownfish: "clownfish.png",
  "blue-tang": "blue-tang.png",
  "yellow-tang": "yellow-tang.png",
  anthias: "anthias.png",
  "electric-ram": "electric-ram.png",
  koi: "koi.png",
  "moorish-idol": "moorish-idol.png",
  mandarin: "mandarin.png",
};

const SPECIES_CN = {
  "neon-tetra": "红绿灯鱼",
  "bronze-cory": "青铜鼠鱼",
  "cherry-barb": "樱桃灯",
  harlequin: "三角灯",
  "honey-gourami": "蜜丽丽",
  "panda-cory": "熊猫鼠鱼",
  discus: "七彩神仙",
  angelfish: "埃及神仙",
  betta: "半月斗鱼",
  pleco: "黄金胡子",
  clownfish: "公子小丑",
  "blue-tang": "蓝吊",
  "yellow-tang": "黄金吊",
  anthias: "海金鱼",
  "electric-ram": "荷兰凤凰",
  koi: "红白锦鲤",
  "moorish-idol": "角镰鱼",
  mandarin: "青蛙鱼",
};

const HABITAT_CN = {
  wood: "沉木草缸",
  river: "溪石浅滩",
  blackwater: "琥珀黑水",
  reef: "热带珊瑚礁",
};

const NEST_CN = ["平静", "求偶中", "已产卵", "仔鱼", "幼鱼"];

let socket;
let started = 0;
let firstFrame = false;
let requestId = 1;
let rateStart = 0;
let received = 0;
let detailAt = [520, 240];
let lensZoom = 3;
let trackedFish = -1;
let showDirty = false;
let manifest = null;
let latestState = null;
let fileSequence = 0;
let pointerDown = false;

async function sendCmd(cmd) {
  try {
    await fetch("/api/cmd", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ cmd }),
    });
  } catch {
    // Ignored when disconnected
  }
}

function setStatus(label, ready) {
  byId("connection").textContent = label;
  if (!ready) byId("frame-rate").textContent = "";
  byId("connection").parentElement.classList.toggle("ready", ready);
  byId("feed").disabled = !ready;
  byId("btn-visitor").disabled = !ready;
  byId("btn-breed").disabled = !ready;
  document.querySelectorAll("[data-control]").forEach((el) => (el.disabled = !ready));
}

function drawDetail() {
  const [x, y] = detailAt;
  const sw = Math.round(detail.width / lensZoom);
  const sh = Math.round(detail.height / lensZoom);
  const left = Math.max(0, Math.min(canvas.width - sw, Math.round(x - sw / 2)));
  const top = Math.max(0, Math.min(canvas.height - sh, Math.round(y - sh / 2)));
  detailContext.imageSmoothingEnabled = false;
  detailContext.drawImage(canvas, left, top, sw, sh, 0, 0, detail.width, detail.height);
  detail.dataset.side = x > 640 && y < 250 ? "left" : "right";
}

function readFrame(data) {
  const view = new DataView(data);
  const bytes = new Uint8Array(data);
  if (data.byteLength < 36 || view.getUint32(0, false) !== 0x47535046 || bytes[4] !== 1) return;
  const format = bytes[5];
  const count = view.getUint32(28, true);
  if (
    format > 3 ||
    view.getUint32(16, true) !== 1024 ||
    view.getUint32(20, true) !== 600 ||
    count > 4096 ||
    36 + 16 * count + view.getUint32(32, true) !== data.byteLength
  )
    return;

  if (showDirty) {
    dirtyCtx.clearRect(0, 0, 1024, 600);
    dirtyCtx.fillStyle = "rgba(255, 196, 70, 0.16)";
    dirtyCtx.strokeStyle = "rgba(255, 196, 70, 0.85)";
    dirtyCtx.lineWidth = 1.5;
  }

  let offset = 36 + 16 * count;
  for (let i = 0; i < count; i++) {
    const k = 36 + 16 * i;
    const l = view.getInt32(k, true);
    const t = view.getInt32(k + 4, true);
    const r = view.getInt32(k + 8, true);
    const b = view.getInt32(k + 12, true);
    const bpp = [2, 3, 4, 4][format];
    if (
      l < 0 || t < 0 || r > 1024 || b > 600 || r <= l || b <= t ||
      offset + (r - l) * (b - t) * bpp > data.byteLength
    )
      return;
    for (let y = t; y < b; y++)
      for (let x = l, pos = y * 1024 + l; x < r; x++, pos++, offset += bpp) {
        buffer[pos] =
          format === 0
            ? colors[bytes[offset] | (bytes[offset + 1] << 8)]
            : (0xff000000 |
                (bytes[offset] << 16) |
                (bytes[offset + 1] << 8) |
                bytes[offset + 2]) >>>
              0;
      }
    context.putImageData(image, 0, 0, l, t, r - l, b - t);
    if (showDirty) {
      dirtyCtx.fillRect(l, t, r - l, b - t);
      dirtyCtx.strokeRect(l + 0.5, t + 0.5, r - l - 1, b - t - 1);
    }
  }
  if (!detail.hidden) drawDetail();
  if (!firstFrame) {
    firstFrame = true;
    started = rateStart = performance.now();
    received = 0;
    setStatus("实时观察中", true);
  } else {
    received++;
  }
}

function connect() {
  const url = new URLSearchParams(location.search).get("ws");
  if (!url) {
    setStatus("请通过 simulator/run.py 启动", false);
    return;
  }
  try {
    const parsed = new URL(url);
    if (!["ws:", "wss:"].includes(parsed.protocol) || !["localhost", "127.0.0.1", "[::1]"].includes(parsed.hostname))
      throw Error();
    socket = new WebSocket(parsed);
    socket.binaryType = "arraybuffer";
  } catch {
    setStatus("模拟器地址无效", false);
    return;
  }
  socket.onmessage = (e) => {
    if (e.data instanceof ArrayBuffer) readFrame(e.data);
  };
  socket.onclose = () => {
    firstFrame = false;
    setStatus("正在重连模拟器", false);
    setTimeout(connect, 1400);
  };
}

function pointer(x, y, pressed) {
  if (firstFrame && socket?.readyState === WebSocket.OPEN) {
    socket.send(
      JSON.stringify({
        jsonrpc: "2.0",
        id: requestId++,
        method: "feed_pointer",
        params: { x, y, pressed },
      }),
    );
  }
}

function coordinates(e) {
  const r = canvas.getBoundingClientRect();
  return [
    Math.min(1023, Math.max(0, Math.floor(((e.clientX - r.left) * 1024) / r.width))),
    Math.min(599, Math.max(0, Math.floor(((e.clientY - r.top) * 600) / r.height))),
  ];
}

canvas.onpointermove = (e) => {
  const pt = coordinates(e);
  if (!detail.hidden && trackedFish < 0) detailAt = pt;
  if (pointerDown) pointer(...pt, true);
};
canvas.onpointerdown = (e) => {
  pointerDown = true;
  canvas.setPointerCapture(e.pointerId);
  const pt = coordinates(e);
  if (trackedFish < 0) detailAt = pt;
  pointer(...pt, true);
};
canvas.onpointerup = canvas.onpointercancel = (e) => {
  pointerDown = false;
  pointer(...coordinates(e), false);
};

function tap(x, y) {
  pointer(x, y, true);
  setTimeout(() => pointer(x, y, false), 90);
}
function feed() {
  tap(...(detail.hidden ? [520, 180] : detailAt));
}

document.querySelectorAll("[data-control]").forEach((el) => {
  el.disabled = true;
  el.onclick = () => tap(Number(el.dataset.control), 25);
});
byId("feed").onclick = feed;
byId("btn-visitor").onclick = () => sendCmd("visitor");
byId("btn-breed").onclick = () => sendCmd("breed");
canvas.onkeydown = (e) => {
  if (e.key === "Enter" && !e.repeat) {
    e.preventDefault();
    feed();
  }
};

byId("lens").onclick = () => {
  detail.hidden = !detail.hidden;
  byId("lens").setAttribute("aria-pressed", String(!detail.hidden));
  if (!detail.hidden) drawDetail();
};
byId("dirty-btn").onclick = () => {
  showDirty = !showDirty;
  dirtyCanvas.hidden = !showDirty;
  byId("dirty-btn").setAttribute("aria-pressed", String(showDirty));
  if (!showDirty) dirtyCtx.clearRect(0, 0, 1024, 600);
};
byId("clean-btn").onclick = () => {
  const clean = byId("clean-btn").getAttribute("aria-pressed") !== "true";
  byId("clean-btn").setAttribute("aria-pressed", String(clean));
  sendCmd(`hud ${clean ? 0 : 1}`);
};
byId("snap-btn").onclick = () => {
  const a = document.createElement("a");
  a.download = `esp-shoal-${Date.now()}.png`;
  a.href = canvas.toDataURL("image/png");
  a.click();
};
byId("focus").onclick = async () => {
  if (document.fullscreenElement) await document.exitFullscreen();
  else await byId("exhibit").requestFullscreen();
};
byId("field").onclick = () => {
  const g = byId("guide");
  g.hidden = !g.hidden;
  byId("field").setAttribute("aria-expanded", String(!g.hidden));
  if (!g.hidden) g.scrollIntoView({ behavior: "smooth", block: "nearest" });
};
byId("toggle-studio").onclick = () => {
  const s = byId("studio");
  s.hidden = !s.hidden;
  byId("toggle-studio").setAttribute("aria-expanded", String(!s.hidden));
  byId("toggle-studio").textContent = s.hidden ? "Studio 工作台 ▸" : "Studio 工作台 ▾";
};

// Studio Tabs
document.querySelectorAll(".studio-tabs button").forEach((btn) => {
  btn.onclick = () => {
    const tab = btn.dataset.tab;
    document.querySelectorAll(".studio-tabs button").forEach((b) =>
      b.setAttribute("aria-selected", String(b === btn)),
    );
    document.querySelectorAll(".studio-pane").forEach((p) => (p.hidden = p.dataset.pane !== tab));
  };
});

// Food & Lighting pills
document.querySelectorAll("#food-pills button").forEach((b) => {
  b.onclick = () => sendCmd(`food_kind ${b.dataset.food}`);
});
document.querySelectorAll("#light-pills button").forEach((b) => {
  b.onclick = () => sendCmd(`light ${b.dataset.light}`);
});
byId("day-slider").oninput = (e) => {
  const v = Number(e.target.value) / 100;
  sendCmd(`day_phase ${v.toFixed(3)}`);
};
byId("cur-slider").oninput = (e) => {
  const v = Number(e.target.value) / 100;
  byId("cur-val").textContent = `${v.toFixed(1)}×`;
  sendCmd(`current ${v.toFixed(2)}`);
};
byId("tog-parallax").onclick = () => {
  const on = !(latestState?.parallax_auto ?? false);
  sendCmd(`parallax ${on ? 1 : 0}`);
};
byId("cam-slider").oninput = (e) => {
  const v = Number(e.target.value) / 100;
  sendCmd(`cam ${v.toFixed(3)} 0`);
};
byId("cam-reset").onclick = () => {
  byId("cam-slider").value = "0";
  sendCmd("cam 0 0");
};
byId("tog-diffuser").onclick = () => {
  const on = !(latestState?.diffuser_on ?? true);
  sendCmd(`diffuser ${on ? 1 : 0}`);
};
byId("tog-algae").onclick = () => {
  const on = !(latestState?.algae_enabled ?? false);
  sendCmd(`algae ${on ? 1 : 0}`);
};

// Playback & Debug
byId("btn-pause").onclick = () => {
  const p = !(latestState?.paused ?? false);
  sendCmd(`pause ${p ? 1 : 0}`);
};
byId("btn-step").onclick = () => sendCmd("step 1");
byId("btn-step5").onclick = () => sendCmd("step 5");
document.querySelectorAll("[data-speed]").forEach((b) => {
  b.onclick = () => {
    document.querySelectorAll("[data-speed]").forEach((x) => x.classList.toggle("active", x === b));
    sendCmd(`speed ${b.dataset.speed}`);
  };
});
document.querySelectorAll("#dbg-pills button").forEach((b) => {
  b.onclick = () => {
    const bit = Number(b.dataset.dbg);
    const cur = latestState?.debug_overlay ?? 0;
    sendCmd(`debug ${cur ^ bit}`);
  };
});
byId("lens-3x").onclick = () => {
  lensZoom = 3;
  byId("lens-3x").classList.add("active");
  byId("lens-5x").classList.remove("active");
  byId("lens").textContent = "3× 观察镜";
};
byId("lens-5x").onclick = () => {
  lensZoom = 5;
  byId("lens-5x").classList.add("active");
  byId("lens-3x").classList.remove("active");
  byId("lens").textContent = "5× 观察镜";
};
byId("lens-unlock").onclick = () => {
  trackedFish = -1;
};

let board = {};
let deviceError = "";
async function scanPorts() {
  const select = byId("usb-port");
  const selected = select.value || board.port;
  try {
    const data = await (await fetch("/api/device/ports")).json();
    select.replaceChildren(new Option(data.error || "选择 USB 串口", ""));
    for (const p of data.ports) select.add(new Option(p.name + " · " + p.port, p.port));
    if (selected) select.value = selected;
    deviceError = "";
  } catch (error) { deviceError = error.message; }
  showDevice(board);
}

function showDevice(state) {
  board = state;
  byId("usb-port").disabled = !!state.port;
  byId("usb-connect").textContent = state.port ? "断开" : "连接";
  byId("usb-connect").disabled = state.busy;
  byId("usb-layout").disabled = state.mode !== "pointer" || state.busy;
  const mode = state.mode === "pointer" ? "触摸同步" : state.mode === "tap" ? "点击同步" : "等待设备";
  byId("usb-status").textContent = deviceError || (state.port
    ? [state.port, mode, state.events ? "输入 " + state.events : "", state.detail, state.error].filter(Boolean).join(" · ")
    : "未连接");
}
async function deviceAction(action) {
  try {
    const response = await fetch("/api/device", {
      method: "POST", headers: {"Content-Type": "application/json"},
      body: JSON.stringify({action, port: byId("usb-port").value})
    });
    const result = await response.json();
    deviceError = result.ok ? "" : result.error;
    showDevice(result.device || board);
  } catch (error) { deviceError = error.message; showDevice(board); }
}
byId("usb-scan").onclick = scanPorts;
byId("usb-connect").onclick = () => deviceAction(board.port ? "disconnect" : "connect");
byId("usb-layout").onclick = () => deviceAction("layout");
scanPorts();

// DIY Save/Load/Reload/Export
byId("btn-save").onclick = () => sendCmd("save");
byId("btn-load").onclick = () => sendCmd("load");
byId("btn-reload").onclick = () => sendCmd("reload");
byId("btn-export-sd").onclick = async () => {
  const out = byId("export-result");
  out.textContent = "正在校验并导出 SD 卡资源包...";
  try {
    const res = await fetch("/api/export-sd", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ target: byId("sd-target").value.trim() }),
    });
    const data = await res.json();
    if (data.ok) {
      out.textContent = `导出成功：${data.path}（${(data.bytes / 1048576).toFixed(2)} MiB）。请将 shoal 目录拷贝到 FAT32 TF 卡根目录（/sdcard/shoal）。`;
    } else {
      out.textContent = `导出失败：${data.error}`;
    }
  } catch (err) {
    out.textContent = `导出异常：${err}`;
  }
};

async function loadManifest() {
  try {
    const res = await fetch("/api/manifest");
    manifest = await res.json();
  } catch {
    return;
  }
  const hWrap = byId("habitat-pills");
  hWrap.innerHTML = "";
  (manifest.habitats || []).forEach((h, idx) => {
    const btn = document.createElement("button");
    btn.dataset.scene = idx;
    btn.textContent = `${HABITAT_CN[h.id] || h.label} ${h.label}`;
    btn.onclick = () => sendCmd(`scene ${idx}`);
    hWrap.appendChild(btn);
  });

  const stWrap = byId("stock-pills");
  stWrap.innerHTML = "";
  (manifest.stocks || []).forEach((st, idx) => {
    const btn = document.createElement("button");
    btn.dataset.stock = idx;
    btn.textContent = st.name;
    btn.onclick = () => sendCmd(`stock ${idx}`);
    stWrap.appendChild(btn);
  });

  const spWrap = byId("species-picker");
  spWrap.innerHTML = "";
  (manifest.species || []).forEach((sp, idx) => {
    const btn = document.createElement("button");
    btn.className = "sp-tile";
    const img = document.createElement("img");
    img.src = SPECIES_THUMB[sp.id] || "tetra.png";
    img.alt = sp.name;
    const title = document.createElement("span");
    title.textContent = SPECIES_CN[sp.id] || sp.name;
    const tag = document.createElement("span");
    tag.className = "tag";
    tag.textContent = sp.marine ? "海水 · ＋放入" : sp.bottom ? "底栖 · ＋放入" : "淡水 · ＋放入";
    btn.append(img, title, tag);
    btn.onclick = () => sendCmd(`spawn ${idx}`);
    spWrap.appendChild(btn);
  });

  const totalKb = (manifest.species || []).reduce((acc, s) => acc + (s.bytes || 0), 0) / 1024;
  byId("pack-summary").textContent =
    `当前资源包：${(manifest.habitats || []).length} 套造景 · ${(manifest.species || []).length} 种鱼（图集 ${(totalKb / 1024).toFixed(2)} MiB）· 目录：${manifest.assets_dir || ""}`;
}

function syncUI(st) {
  if (st.file_sequence && st.file_sequence !== fileSequence) {
    fileSequence = st.file_sequence;
    const name = { save: "保存", load: "恢复", reload: "重载" }[st.file_action];
    byId("file-status").textContent = st.file_ok ? name + "成功" : name + "失败，请检查素材包或存档";
    if (st.file_action === "reload" && st.file_ok) loadManifest();
  }
  latestState = st;
  if (typeof st.scene !== "number") return;

  byId("perf-pill").textContent = `Draw ${st.draw_ms.toFixed(1)}ms · Dirty ${st.dirty_pct.toFixed(0)}% (${st.dirty_count})`;
  document.querySelectorAll("#habitat-pills button").forEach((b) =>
    b.classList.toggle("active", Number(b.dataset.scene) === st.scene),
  );
  document.querySelectorAll("#stock-pills button").forEach((b) =>
    b.classList.toggle("active", Number(b.dataset.stock) === st.stock),
  );
  document.querySelectorAll("#food-pills button").forEach((b) =>
    b.classList.toggle("active", Number(b.dataset.food) === st.food_kind),
  );
  document.querySelectorAll("#light-pills button").forEach((b) =>
    b.classList.toggle("active", Number(b.dataset.light) === st.light_mode),
  );
  const lightNames = ["AUTO", "DAWN", "DAY", "DUSK", "NIGHT"];
  byId("day-label").textContent = `${lightNames[st.light_mode] || "DAY"} · ${Math.round(st.day_phase * 24)}:00`;
  if (document.activeElement !== byId("day-slider")) {
    byId("day-slider").value = String(Math.round(st.day_phase * 100));
  }
  byId("tog-parallax").classList.toggle("active", Boolean(st.parallax_auto));
  byId("tog-parallax").textContent = `3D 自动环视: ${st.parallax_auto ? "开" : "关"}`;
  if (document.activeElement !== byId("cam-slider") && typeof st.cam_x === "number") {
    byId("cam-slider").value = String(Math.round(st.cam_x * 100));
  }
  byId("tog-diffuser").classList.toggle("active", st.diffuser_on);
  byId("tog-diffuser").textContent = `气石气泡: ${st.diffuser_on ? "开" : "关"}`;
  byId("tog-algae").classList.toggle("active", st.algae_enabled);
  byId("tog-algae").textContent = `玻璃微藻闭环: ${st.algae_enabled ? "开" : "关"}`;
  byId("btn-pause").textContent = st.paused ? "继续播放" : "暂停";
  byId("btn-pause").classList.toggle("active", st.paused);
  document.querySelectorAll("#dbg-pills button").forEach((b) =>
    b.classList.toggle("active", (st.debug_overlay & Number(b.dataset.dbg)) !== 0),
  );

  byId("eco-stats").innerHTML =
    `<span>鱼群 ${st.count}/24</span>` +
    `<span>已进食 ${st.meals}</span>` +
    `<span>繁殖 ${NEST_CN[st.nest_stage] || "平静"}</span>` +
    `<span>翻砂 ${st.sifts}</span>` +
    `<span>除藻 ${st.algae_cleaned}</span>` +
    `<span>稀有访客 ${st.visitor_active ? "出没中!" : "待机"}</span>`;

  byId("bar-draw").style.width = `${Math.min(100, (st.draw_ms / 16.6) * 100)}%`;
  byId("val-draw").textContent = `${st.draw_ms.toFixed(1)} ms`;
  byId("bar-dirty").style.width = `${Math.min(100, st.dirty_pct)}%`;
  byId("val-dirty").textContent = `${st.dirty_pct.toFixed(1)} %`;

  // Update tracked fish magnifier position
  if (trackedFish >= 0 && Array.isArray(st.fish)) {
    const f = st.fish.find((x) => x.i === trackedFish);
    if (f) {
      detailAt = [f.x, f.y];
      if (!detail.hidden) drawDetail();
    } else {
      trackedFish = -1;
    }
  }

  // Update fish roster when Compose tab is open
  const composePane = document.querySelector('[data-pane="compose"]');
  if (composePane && !composePane.hidden && Array.isArray(st.fish)) {
    const roster = byId("fish-roster");
    roster.innerHTML = "";
    st.fish.forEach((f) => {
      const sp = manifest?.species?.[f.sp];
      const row = document.createElement("div");
      row.className = "roster-row";
      const label = document.createElement("span");
      label.textContent = `#${f.i + 1} ${SPECIES_CN[sp?.id] || sp?.name || `Sp${f.sp}`} · z=${f.z}`;
      const btns = document.createElement("div");
      btns.className = "btns";
      const track = document.createElement("button");
      track.className = "mini" + (trackedFish === f.i ? " active" : "");
      track.textContent = trackedFish === f.i ? "追踪中" : "追踪";
      track.onclick = () => {
        trackedFish = trackedFish === f.i ? -1 : f.i;
        if (trackedFish >= 0 && detail.hidden) {
          detail.hidden = false;
          byId("lens").setAttribute("aria-pressed", "true");
        }
      };
      const rm = document.createElement("button");
      rm.className = "mini";
      rm.textContent = "捞出";
      rm.onclick = () => sendCmd(`remove ${f.i}`);
      btns.append(track, rm);
      row.append(label, btns);
      roster.appendChild(row);
    });
  }
}

setInterval(async () => {
  if (firstFrame) {
    const now = performance.now();
    const windowMs = now - rateStart;
    if (windowMs >= 2000) {
      byId("frame-rate").textContent = " · " + Math.round((received * 1000) / windowMs) + " FPS";
      received = 0;
      rateStart = now;
    }
    const sec = Math.floor((now - started) / 1000);
    byId("elapsed").textContent = [Math.floor(sec / 60), sec % 60]
      .map((n) => String(n).padStart(2, "0"))
      .join(":");
    try {
      const res = await fetch("/api/state");
      const st = await res.json();
      if (st.device) showDevice(st.device);
      if (st && typeof st.scene === "number") syncUI(st);
    } catch {
      // Ignore transient poll errors
    }
  }
}, 280);

loadManifest();
connect();
