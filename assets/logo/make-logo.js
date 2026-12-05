// Copyright 2026 Oshiruko contributors
// SPDX-License-Identifier: BSD-3-Clause

if (!process.env.CODIXEL) throw new Error("Set CODIXEL to the path of Codixel's core/pixel.js");
const P = require(process.env.CODIXEL);
const W = 48, H = 48;
// Ramps (hue-shifted, Codixel style)
const tileR = P.hueRamp(3, { hue: 135, sat: 0.38, light: [0.09, 0.2], shift: 20 });
const bowlR = P.hueRamp(6, { hue: 120, sat: 0.3, light: [0.32, 0.84], shift: 30 });
const soupR = P.hueRamp(5, { hue: 6, sat: 0.52, light: [0.11, 0.38], shift: 25 });
const mochiR = P.hueRamp(4, { hue: 40, sat: 0.28, light: [0.64, 0.95], shift: 20 });
const toast = P.col(P.hsl(28, 0.5, 0.42)), toastD = P.col(P.hsl(22, 0.5, 0.3));
const steamC = P.col(P.hsl(125, 0.14, 0.74)), steamL = P.col(P.hsl(110, 0.12, 0.86));
const LX = -0.55, LY = -0.62, LZ = 0.56; // light from top-left, toward viewer

// ---------- tile (rounded square, flat bands) ----------
const tile = new P.Buf(W, H);
const R = 10;
const inTile = (x, y) => {
  const cx = Math.min(Math.max(x + 0.5, R), W - R), cy = Math.min(Math.max(y + 0.5, R), H - R);
  return (x + 0.5 - cx) ** 2 + (y + 0.5 - cy) ** 2 <= R * R;
};
for (let y = 0; y < H; y++) for (let x = 0; x < W; x++) if (inTile(x, y)) {
  const v = 1 - (y + x * 0.35) / (H * 1.35); // lighter top-left
  tile.px[y * W + x] = tileR[P.band(v, 3, x, y, 0.1)];
}

// ---------- bowl layer ----------
const b = new P.Buf(W, H);
const cx = 24, rimY = 25, rx = 18.5, ry = 6, bodyH = 15;
const inEll = (x, y, ex, ey, ax, ay) => ((x - ex) / ax) ** 2 + ((y - ey) / ay) ** 2 <= 1;
// body (front half-ellipse below rim) + foot
for (let y = 0; y < H; y++) for (let x = 0; x < W; x++) {
  const px = x + 0.5, py = y + 0.5;
  const body = py >= rimY && inEll(px, py, cx, rimY, rx, bodyH);
  const foot = py >= rimY + bodyH - 3 && py <= rimY + bodyH + 1.5 && Math.abs(px - cx) <= 7.5;
  if (!body && !foot) continue;
  let nx = (px - cx) / rx, ny = (py - rimY) / bodyH; // sphere-ish normal
  const nz = Math.sqrt(Math.max(0.05, 1 - nx * nx - ny * ny));
  let v = (nx * LX + ny * LY + nz * LZ) * 0.85 + 0.12;
  if (foot && !body) v = 0.18 - (px - cx) / 40;
  b.px[y * W + x] = bowlR[P.band(P.clamp(v), 6, x, y, 0.3)];
}
// rim lip (ring), inner back wall, soup surface
for (let y = 0; y < H; y++) for (let x = 0; x < W; x++) {
  const px = x + 0.5, py = y + 0.5;
  if (!inEll(px, py, cx, rimY, rx, ry)) continue;
  const inner = inEll(px, py, cx, rimY + 0.3, rx - 1.6, ry - 1.2);
  if (!inner) { // lip: lit at top-left, darker bottom-right
    const a = Math.atan2(py - rimY, px - cx);
    const v = 0.78 - 0.32 * Math.max(0, Math.cos(a - 0.9));
    b.px[y * W + x] = bowlR[P.band(v, 6, x, y, 0.3)];
    continue;
  }
  const soup = inEll(px, py, cx, rimY + 1.2, rx - 2.6, ry - 2.0);
  if (!soup) { // inner back wall in shade, lighter toward the right (lit from left)
    const v = 0.22 + (px - cx) / rx * 0.14;
    b.px[y * W + x] = bowlR[P.band(P.clamp(v), 6, x, y, 0.3)];
    continue;
  }
  // soup: darker at the back edge, a soft sheen top-left
  const sx = (px - cx) / (rx - 2.6), sy = (py - rimY - 1.2) / (ry - 2.0);
  let v = 0.45 + sy * 0.18 - sx * 0.06;
  const sheen = Math.exp(-(((sx + 0.45) / 0.28) ** 2 + ((sy + 0.25) / 0.5) ** 2));
  v += sheen * 0.35;
  b.px[y * W + x] = soupR[P.band(P.clamp(v), 5, x, y, 0.3)];
}
// beans: a few 2px dots one ramp step lighter with a highlight
const soupHas = (x, y) => soupR.includes(b.px[y * W + x]);
for (const [x, y] of [[13, 25], [16, 27], [33, 27], [36, 25], [27, 28], [21, 28]]) {
  if (!soupHas(x, y) || !soupHas(x + 1, y)) continue;
  b.pset(x, y, soupR[3]); b.pset(x + 1, y, soupR[2]); b.pset(x, y - 1 >= 0 ? y : y, soupR[3]);
  b.pset(x, y, soupR[4]);
}
// mochi: two soft pillows sitting in the soup, lit top-left, with toasted spots
const owner = new Int8Array(W * H);
let mochiId = 0;
const mochi = (mx, my, ax, ay, spots) => {
  mochiId++;
  for (let y = 0; y < H; y++) for (let x = 0; x < W; x++) {
    const px = x + 0.5, py = y + 0.5;
    const dx = (px - mx) / ax, dy = (py - my) / ay;
    const d = dx * dx + dy * dy;
    if (d > 1) continue;
    if (py > my + ay * 0.55) continue; // bottom sits under the soup line
    const nz = Math.sqrt(Math.max(0, 1 - d));
    const v = (dx * LX + dy * LY + nz * LZ) * 0.9 + 0.15;
    b.px[y * W + x] = mochiR[P.band(P.clamp(v), 4, x, y, 0.3)];
    owner[y * W + x] = mochiId;
  }
  if (mochiId > 1) for (let y = 0; y < H; y++) for (let x = 1; x < W; x++)
    if (owner[y * W + x] === mochiId && owner[y * W + x - 1] && owner[y * W + x - 1] !== mochiId) b.px[y * W + x] = mochiR[0];
  // soft shadow line where it meets the soup
  for (let x = Math.round(mx - ax + 1); x <= Math.round(mx + ax - 1); x++) {
    const y = Math.round(my + ay * 0.55);
    if (soupHas(x, y)) b.pset(x, y, soupR[0]);
  }
  for (const [x, y, dark] of spots) b.pset(x, y, dark ? toastD : toast);
};
mochi(19.2, 25.0, 5.4, 3.6, [[20, 23], [21, 23], [22, 24], [17, 24]]);
mochi(29.6, 26.2, 5.0, 3.4, [[30, 24], [31, 24, true], [32, 25]]);

// outline the bowl group with its own ramp (selout), then place on the tile
const outl = P.selout(P.rimLight(b, bowlR), bowlR[1], P.col(P.hsl(140, 0.45, 0.05)));
const out = new P.Buf(W, H);
out.px.set(tile.px);
for (let y = 0; y < outl.h; y++) for (let x = 0; x < outl.w; x++) {
  const c = outl.px[y * outl.w + x];
  if (!(c >>> 24)) continue;
  const tx = x - 1, ty = y - 1;
  if (tx < 0 || ty < 0 || tx >= W || ty >= H || !inTile(tx, ty)) continue;
  out.px[ty * W + tx] = c;
}
// steam: three pixel-perfect wisps rising from the soup
const wisp = (x0, y0, len, amp, phase) => {
  const mask = new Uint8Array(W * H);
  for (let i = 0; i <= len * 8; i++) {
    const t = i / (len * 8), y = y0 - t * len, x = x0 + Math.sin(t * Math.PI * 1.15 + phase) * amp;
    const ix = Math.round(x), iy = Math.round(y);
    if (iy >= 0 && ix >= 0 && ix < W && iy < H) mask[iy * W + ix] = 1;
  }
  const pp = P.pixelPerfect(mask, W, H);
  for (let y = 0; y < H; y++) for (let x = 0; x < W; x++) if (pp[y * W + x]) {
    const t = (y0 - y) / len; // dense near the soup, thinner and broken as it rises
    if (t > 0.7 && P.bt(x, y) < (t - 0.7) * 3) continue;
    out.px[y * W + x] = t < 0.5 ? steamL : steamC;
  }
};
wisp(19, 18, 9, 1.3, 0.2);
wisp(25, 17, 10, 1.4, 3.3);
wisp(31, 18, 8, 1.2, 1.2);

P.save(out, "oshiruko-logo-48.png");
P.save(out.scaled(8), "oshiruko-logo-384.png");
P.save(out.scaled(4), "oshiruko-logo-192.png");
const sheet = P.sheet([{ buf: out, label: "1X", scale: 1 }, { buf: out, label: "4X", scale: 4 }, { buf: out, label: "8X", scale: 8 }], { gap: 8 });
P.save(sheet, "preview-sheet.png");
const ec = P.edgeCheck(outl);
console.log("edge", JSON.stringify({ nubs: ec.nubs.length, strips: ec.strips.length, holes: ec.holes.length }));
console.log("colors", P.colorCount(out).length);
