const byId = (id) => document.getElementById(id);
const canvas = byId("tank"),
  context = canvas.getContext("2d", { alpha: false });
const image = context.createImageData(canvas.width, canvas.height);
const colors = new Uint32Array(65536),
  buffer = new Uint32Array(image.data.buffer);
for (let n = 0; n < 65536; n++) {
  const r = n >>> 11,
    g = (n >>> 5) & 63,
    b = n & 31;
  colors[n] =
    (0xff000000 |
      (((b << 3) | (b >>> 2)) << 16) |
      (((g << 2) | (g >>> 4)) << 8) |
      ((r << 3) | (r >>> 2))) >>>
    0;
}
let socket,
  started = 0,
  firstFrame = false,
  requestId = 1,
  rateStart = 0,
  received = 0;
function status(label, ready) {
  byId("connection").textContent = label;
  if (!ready) byId("frame-rate").textContent = "";
  byId("connection").parentElement.classList.toggle("ready", ready);
  byId("feed").disabled = !ready;
  document
    .querySelectorAll("[data-control]")
    .forEach((el) => (el.disabled = !ready));
}
function readFrame(data) {
  const view = new DataView(data),
    bytes = new Uint8Array(data);
  if (
    data.byteLength < 36 ||
    view.getUint32(0, false) !== 0x47535046 ||
    bytes[4] !== 1
  )
    return;
  const format = bytes[5],
    count = view.getUint32(28, true);
  if (
    format > 3 ||
    view.getUint32(16, true) !== 1024 ||
    view.getUint32(20, true) !== 600 ||
    count > 4096 ||
    36 + 16 * count + view.getUint32(32, true) !== data.byteLength
  )
    return;
  let offset = 36 + 16 * count;
  for (let i = 0; i < count; i++) {
    const k = 36 + 16 * i,
      l = view.getInt32(k, true),
      t = view.getInt32(k + 4, true);
    const r = view.getInt32(k + 8, true),
      b = view.getInt32(k + 12, true),
      bpp = [2, 3, 4, 4][format];
    if (
      l < 0 ||
      t < 0 ||
      r > 1024 ||
      b > 600 ||
      r <= l ||
      b <= t ||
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
  }
  if (!detail.hidden) drawDetail();
  if (!firstFrame) {
    firstFrame = true;
    started = rateStart = performance.now();
    received = 0;
    status("实时观察中", true);
  } else {
    received++;
  }
}
function connect() {
  const url = new URLSearchParams(location.search).get("ws");
  if (!url) {
    status("请通过 simulator/run.py 启动", false);
    return;
  }
  try {
    const parsed = new URL(url);
    if (
      !["ws:", "wss:"].includes(parsed.protocol) ||
      !["localhost", "127.0.0.1", "[::1]"].includes(parsed.hostname)
    )
      throw Error();
    socket = new WebSocket(parsed);
    socket.binaryType = "arraybuffer";
  } catch {
    status("模拟器地址无效", false);
    return;
  }
  socket.onmessage = (e) => {
    if (e.data instanceof ArrayBuffer) readFrame(e.data);
  };
  socket.onclose = () => {
    firstFrame = false;
    status("正在重连模拟器", false);
    setTimeout(connect, 1400);
  };
}
function pointer(x, y, pressed) {
  if (firstFrame && socket?.readyState === WebSocket.OPEN)
    socket.send(
      JSON.stringify({
        jsonrpc: "2.0",
        id: requestId++,
        method: "feed_pointer",
        params: { x, y, pressed },
      }),
    );
}
function coordinates(e) {
  const r = canvas.getBoundingClientRect();
  return [
    Math.min(
      1023,
      Math.max(0, Math.floor(((e.clientX - r.left) * 1024) / r.width)),
    ),
    Math.min(
      599,
      Math.max(0, Math.floor(((e.clientY - r.top) * 600) / r.height)),
    ),
  ];
}
const detail = byId("detail");
const detailContext = detail.getContext("2d", { alpha: false });
let detailAt = [520, 180];

function drawDetail() {
  const [x, y] = detailAt;
  const left = Math.max(0, Math.min(canvas.width - 90, x - 45));
  const top = Math.max(0, Math.min(canvas.height - 60, y - 30));
  detailContext.drawImage(canvas, left, top, 90, 60, 0, 0, detail.width, detail.height);
  detail.dataset.side = x > 660 && y < 240 ? "left" : "right";
}
byId("lens").onclick = () => {
  detail.hidden = !detail.hidden;
  byId("lens").setAttribute("aria-pressed", String(!detail.hidden));
  if (!detail.hidden) drawDetail();
};
canvas.onpointermove = (e) => {
  if (!detail.hidden) detailAt = coordinates(e);
};
canvas.onpointerdown = (e) => {
  canvas.setPointerCapture(e.pointerId);
  detailAt = coordinates(e);
  pointer(...detailAt, true);
};
canvas.onpointerup = canvas.onpointercancel = (e) =>
  pointer(...coordinates(e), false);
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
canvas.onkeydown = (e) => {
  if (e.key === "Enter" && !e.repeat) {
    e.preventDefault();
    feed();
  }
};
byId("feed").onclick = feed;
byId("field").onclick = () => {
  const g = byId("guide");
  g.hidden = !g.hidden;
  byId("field").setAttribute("aria-expanded", String(!g.hidden));
  if (!g.hidden) g.scrollIntoView({ behavior: "smooth", block: "nearest" });
};
byId("focus").onclick = async () => {
  if (document.fullscreenElement) await document.exitFullscreen();
  else await byId("exhibit").requestFullscreen();
};
setInterval(() => {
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
  }
}, 500);
connect();
