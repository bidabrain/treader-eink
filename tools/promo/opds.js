// SPDX-FileCopyrightText: 2026 Treader contributors
// SPDX-License-Identifier: Apache-2.0
// 中文：Treader OPDS书库（Windows 版）宣传片的分镜（约 1 分 45 秒），画法和配乐沿用 Treader 2.0 宣传片（lib.js）。窗口里是
// 面板的真实截图（tools/promo/opds_shots.mjs 写到 build/promo-opds/shots/，上传、换封面、改元数据、开机启动都是真做的），
// 鼠标照截图里按钮的位置点；设备屏幕是 tools/page_render 的 opds_promo、settings、demo_book、demo_comic 用固件代码画出的
// 真实界面，目录来自同一个书库，手指点的就是界面上的按钮。操作时镜头推近，字幕说明在做什么。
// English: The storyboard of the Treader OPDS书库 (Windows app) promo, about 1:45, drawn and scored like the Treader
// 2.0 promo (lib.js). The window shows real panel screenshots (tools/promo/opds_shots.mjs writes them to
// build/promo-opds/shots/; the upload, cover change, metadata edits and startup option really happen), and the cursor
// clicks where the buttons are in them. The device screens are real pages drawn with firmware code by
// tools/page_render's opds_promo, settings, demo_book and demo_comic, from the catalogs of the same library, and the
// finger taps the buttons on them. The camera moves in for each operation and a caption says what is happening.
"use strict";

const SHOT = (n) => "/build/promo-opds/shots/" + n + ".png";
const DEV = (n) => n.includes("/") ? n + "_100" : "opds_promo/" + n + "_100";
const ICON = "/opds-library/app/static/treader-icon.png";
const APP = "Treader OPDS书库";
const OPDS_URL = "http://192.168.1.20:8080/opds";
// 截图里局域网书源地址那一格（截图 1440×900 的坐标）。/ The LAN catalog address box in the 1440×900 screenshots.
const URLBOX = { x: 309, y: 53, w: 291, h: 45 };

/* ---- 镜头、鼠标、手指、字幕 / Camera, cursor, finger, captions ---- */
// 按关键帧插值：keys 是 [[t, v1, v2, …]]，两帧之间缓动，首帧前和末帧后停住。/ Keyframe interpolation: keys are
// [[t, v1, v2, …]], eased between frames and held before the first and after the last.
function track(t, keys) {
  if (t <= keys[0][0]) return keys[0].slice(1);
  for (let i = 1; i < keys.length; i++) {
    if (t < keys[i][0]) {
      const a = keys[i - 1], b = keys[i], p = inOut(seg(t, a[0], b[0]));
      return a.slice(1).map((v, k) => lerp(v, b[k + 1], p));
    }
  }
  return keys[keys.length - 1].slice(1);
}
// 镜头 {x, y, z}：画面中心对着世界坐标 (x, y)，放大 z 倍。/ Camera {x, y, z}: the stage centre looks at world (x, y)
// at zoom z.
const camAt = (t, keys) => { const [x, y, z] = track(t, keys); return { x, y, z }; };
const toScreen = (cam, [x, y]) => [(x - cam.x) * cam.z + W / 2, (y - cam.y) * cam.z + H / 2];
function withCam(ctx, cam, fn) {
  ctx.save(); ctx.translate(W / 2, H / 2); ctx.scale(cam.z, cam.z); ctx.translate(-cam.x, -cam.y); fn(); ctx.restore();
}

// 鼠标箭头：在画面坐标里画，大小不随镜头变。press 0..1 是按下。/ The mouse arrow, drawn in stage coordinates at a
// fixed size; press 0..1 is the click.
function pointer(ctx, x, y, alpha, press) {
  if (alpha <= 0) return;
  ctx.save(); ctx.globalAlpha *= alpha; ctx.translate(x, y); ctx.scale(1.5 - 0.15 * press, 1.5 - 0.15 * press);
  ctx.shadowColor = "rgba(0,0,0,0.3)"; ctx.shadowBlur = 6; ctx.shadowOffsetY = 3;
  ctx.beginPath(); ctx.moveTo(0, 0); ctx.lineTo(0, 22); ctx.lineTo(5.5, 17); ctx.lineTo(9.5, 26); ctx.lineTo(13, 24.5);
  ctx.lineTo(9, 15.5); ctx.lineTo(16, 15.5); ctx.closePath();
  ctx.fillStyle = C.white; ctx.fill(); ctx.shadowColor = "transparent"; ctx.lineWidth = 1.4; ctx.strokeStyle = C.ink; ctx.stroke();
  ctx.restore();
}
// 点一下：一圈蓝色涟漪。/ A click: a blue ripple.
function ripple(ctx, x, y, p, r0 = 10, r1 = 46) {
  if (p <= 0 || p >= 1) return;
  ctx.save(); ctx.strokeStyle = `rgba(58,95,156,${0.9 * (1 - p)})`; ctx.lineWidth = 4;
  ctx.beginPath(); ctx.arc(x, y, lerp(r0, r1, out(p)), 0, Math.PI * 2); ctx.stroke(); ctx.restore();
}
// 鼠标：keys 是 [[t, 截图 x, 截图 y]]，clicks 是点下去的时刻，map 把截图坐标换到世界。/ The cursor: keys are
// [[t, shot x, shot y]], clicks the moments it clicks, map takes screenshot coordinates to the world.
function cursor(ctx, t, cam, map, o) {
  const alpha = life(t, o.from, o.to, 0.3, 0.3);
  if (alpha <= 0) return;
  const [sx, sy] = track(t, o.keys), [x, y] = toScreen(cam, map(sx, sy));
  let press = 0;
  for (const c of o.clicks) { press = Math.max(press, 1 - Math.abs(t - c) / 0.12); ripple(ctx, x, y, seg(t, c, c + 0.5)); }
  pointer(ctx, x, y, alpha, clamp(press));
}
// 手指点屏：一个半透明的圆点按下去，再荡开一圈。/ A finger tap: a translucent dot pressing in, then a ripple.
function tap(ctx, x, y, t, at) {
  const p = life(t, at - 0.35, at + 0.3, 0.25, 0.25);
  if (p > 0) {
    ctx.save(); ctx.globalAlpha *= p; ctx.fillStyle = "rgba(58,95,156,0.35)"; ctx.strokeStyle = "rgba(255,255,255,0.9)"; ctx.lineWidth = 3;
    ctx.beginPath(); ctx.arc(x, y, 30 - 6 * clamp(1 - Math.abs(t - at) / 0.15), 0, Math.PI * 2); ctx.fill(); ctx.stroke(); ctx.restore();
  }
  ripple(ctx, x, y, seg(t, at, at + 0.55), 24, 70);
}
// 字幕：底部一条深色纸条，可以两行。/ A caption: a dark slip at the bottom, one or two lines.
function sub(ctx, t, text, a, b) {
  const p = life(t, a, b, 0.35, 0.3);
  if (p <= 0) return;
  const lines = text.split("\n");
  ctx.save(); ctx.globalAlpha *= p; ctx.font = `500 34px ${SANS}`;
  const w = Math.max(...lines.map((l) => ctx.measureText(l).width)) + 64, h = 30 + lines.length * 48, y = 1020 - h + 12 * (1 - out(p));
  ctx.shadowColor = C.shadow; ctx.shadowBlur = 20; ctx.shadowOffsetY = 8;
  rr(ctx, W / 2 - w / 2, y, w, h, 14); ctx.fillStyle = "rgba(21,24,29,0.9)"; ctx.fill(); ctx.shadowColor = "transparent";
  ctx.fillStyle = C.white; ctx.textAlign = "center"; ctx.textBaseline = "middle";
  lines.forEach((l, i) => ctx.fillText(l, W / 2, y + 15 + 24 + i * 48));
  ctx.restore();
}
// 一串定时换的图：[{at, img, full}]。返回 {img} 或交叉淡入用的 {from, to, p}。/ A timed image list [{at, img, full}].
// Returns {img} or {from, to, p} for a cross-fade.
function pick(t, list, dur = 0.3) {
  let cur = list[0].img;
  for (let i = 1; i < list.length; i++) {
    if (t < list[i].at) break;
    const d = list[i].full ? 0.6 : dur;
    if (t < list[i].at + d) return { from: cur, to: list[i].img, p: (t - list[i].at) / d, full: list[i].full };
    cur = list[i].img;
  }
  return { img: cur };
}

/* ---- 应用窗口 / The app window ---- */
// 一个 Windows 窗口：标题栏带图标和名字，内容是截图，list 里按时间交叉淡入换页。返回把截图坐标换到画面的函数。
// A Windows window: a title bar with the icon and name, a screenshot as content, cross-fading through list by time.
// Returns a function mapping screenshot coordinates onto the stage.
function appWindow(ctx, t, o) {
  const w = o.w, ch = w * 900 / 1440, th = Math.round(w * 0.036), h = ch + th, sc = o.scale ?? 1, alpha = o.alpha ?? 1;
  const map = (sx, sy) => [o.x + (-w / 2 + sx * w / 1440) * sc, o.y + (-h / 2 + th + sy * w / 1440) * sc];
  if (alpha <= 0 || sc <= 0) return map;
  ctx.save(); ctx.globalAlpha *= alpha; ctx.translate(o.x, o.y); ctx.scale(sc, sc);
  card(ctx, { x: 0, y: 0, w, h, r: 10, front: C.white, lift: o.lift ?? 0.2, facet: false });
  ctx.save(); rr(ctx, -w / 2, -h / 2, w, h, 10); ctx.clip();
  ctx.fillStyle = "#f3f4f7"; ctx.fillRect(-w / 2, -h / 2, w, th);
  const ic = th * 0.56;
  if (IMG[ICON]) ctx.drawImage(IMG[ICON], -w / 2 + th * 0.4, -h / 2 + (th - ic) / 2, ic, ic);
  ctx.font = `${Math.round(th * 0.4)}px ${SANS}`; ctx.fillStyle = C.ink; ctx.textBaseline = "middle";
  ctx.fillText(APP, -w / 2 + th * 0.4 + ic + th * 0.3, -h / 2 + th / 2 + 1);
  // 最小化、最大化、关闭。/ Minimize, maximize, close.
  ctx.strokeStyle = C.ink; ctx.lineWidth = 1.3;
  const gx = w / 2 - th * 0.75, gy = -h / 2 + th / 2, g = th * 0.2;
  ctx.beginPath(); ctx.moveTo(gx - g, gy - g); ctx.lineTo(gx + g, gy + g); ctx.moveTo(gx + g, gy - g); ctx.lineTo(gx - g, gy + g); ctx.stroke();
  ctx.strokeRect(gx - th * 1.3 - g, gy - g, g * 2, g * 2);
  ctx.beginPath(); ctx.moveTo(gx - th * 2.6 - g, gy); ctx.lineTo(gx - th * 2.6 + g, gy); ctx.stroke();
  // 内容：从上往下展开，换页交叉淡入。/ Content: unfolds downward and cross-fades between pages.
  const unfold = inOut(o.unfold ?? 1);
  if (unfold > 0) {
    ctx.save(); ctx.translate(-w / 2, -h / 2 + th); ctx.scale(1, Math.max(unfold, 0.01));
    ctx.beginPath(); ctx.rect(0, 0, w, ch); ctx.clip();
    const s = pick(t, o.list.map((e, i) => ({ at: i ? e.at : 0, img: e.img })), o.fade ?? 0.35);
    if (s.img) drawImg(ctx, s.img, 0, 0, w, ch);
    else { drawImg(ctx, s.from, 0, 0, w, ch); ctx.globalAlpha *= s.p; drawImg(ctx, s.to, 0, 0, w, ch); }
    ctx.restore();
    if (unfold < 1) { ctx.fillStyle = `rgba(20,24,32,${0.3 * (1 - unfold)})`; ctx.fillRect(-w / 2, -h / 2 + th, w, ch); }
  }
  ctx.restore();
  ctx.lineWidth = 1; ctx.strokeStyle = C.edge; rr(ctx, -w / 2, -h / 2, w, h, 10); ctx.stroke();
  ctx.restore();
  return map;
}

// 圈出书源地址：一圈蓝框一呼一吸，下面一张小纸条。/ Circle the catalog address: a breathing blue frame and a tag below.
function markUrl(ctx, map, lt, a, b, text) {
  const p = life(lt, a, b, 0.5, 0.4);
  if (p <= 0) return;
  const [x0, y0] = map(URLBOX.x, URLBOX.y), [x1, y1] = map(URLBOX.x + URLBOX.w, URLBOX.y + URLBOX.h);
  const pad = 8 + 4 * Math.sin((lt - a) * 5);
  ctx.save(); ctx.globalAlpha *= p; ctx.strokeStyle = C.blueDeep; ctx.lineWidth = 4;
  rr(ctx, x0 - pad, y0 - pad, x1 - x0 + 2 * pad, y1 - y0 + 2 * pad, 10); ctx.stroke(); ctx.restore();
  if (text) tag(ctx, text, (x0 + x1) / 2, y1 + 48, seg(lt, a + 0.3, a + 0.9) * p, { bg: C.blueDeep });
}

// 光圈：折成 16 瓣的圆纸（和 Treader 2.0 宣传片一样）。/ The halo: a round sheet folded into 16 petals, as in the
// Treader 2.0 promo.
function halo(ctx, x, y, R, p, spin = 0) {
  if (p <= 0) return;
  const r = R * back(p), n = 16;
  ctx.save(); ctx.translate(x, y); ctx.rotate((1 - out(p)) * -0.6 + spin);
  for (let i = 0; i < n; i++) {
    ctx.beginPath(); ctx.moveTo(0, 0); ctx.arc(0, 0, r, (i / n) * Math.PI * 2, ((i + 1) / n) * Math.PI * 2); ctx.closePath();
    ctx.fillStyle = i % 2 ? C.halo2 : C.halo; ctx.fill();
  }
  ctx.restore();
}

/* ---- 开场 / Opening (0–8) ---- */
const FORMATS = ["EPUB", "MOBI", "AZW3", "TXT", "PDF", "CBZ"];
const OPEN_WIN = { x: 1250, y: 560, w: 980 };
function sceneOpening(ctx, t) {
  halo(ctx, OPEN_WIN.x + 120, OPEN_WIN.y - 40, 330, seg(t, 0.1, 1.2));
  // 一张纸落下、压出折痕，再展开成窗口。/ A sheet lands, creases, then opens into the window.
  const land = out(seg(t, 0.5, 1.5)), crease = seg(t, 1.4, 1.9), grow = inOut(seg(t, 1.9, 3.0));
  if (land > 0) {
    const fw = OPEN_WIN.w, fh = fw * 900 / 1440 + Math.round(fw * 0.036);
    const w = lerp(420, fw, grow), h = lerp(520, fh, grow), y = OPEN_WIN.y + (1 - land) * -90;
    if (grow < 1) {
      ctx.save(); ctx.globalAlpha = clamp(land * 2);
      card(ctx, { x: OPEN_WIN.x, y, w, h, r: lerp(2, 10, grow), a: (1 - land) * -6 * (1 - grow), lift: 0.3 * (1 - land) });
      if (crease > 0 && grow < 0.5) {
        ctx.save(); ctx.globalAlpha *= 1 - grow * 2; ctx.translate(OPEN_WIN.x, y); ctx.setLineDash([10, 9]); ctx.lineWidth = 2; ctx.strokeStyle = "rgba(58,95,156,0.75)";
        ctx.beginPath(); ctx.moveTo(-w / 2 + 18, 0); ctx.lineTo(-w / 2 + 18 + (w - 36) * out(crease), 0); ctx.stroke(); ctx.restore();
      }
      ctx.restore();
    } else {
      const float = Math.sin((t - 3) * Math.PI * 2 / 6) * 4;
      appWindow(ctx, t, { ...OPEN_WIN, y: OPEN_WIN.y + float, unfold: seg(t, 3.0, 3.8), fade: 0.5, list: [{ img: SHOT("books") }, { at: 6.0, img: SHOT("comics") }] });
    }
  }
  const X = 120;
  eyebrow(ctx, "WINDOWS · LAN · OPDS", X, 250, seg(t, 3.2, 4.0));
  ctx.save(); ctx.letterSpacing = "-6px";
  strip(ctx, "Treader", X - 4, 400, `500 140px ${SERIF}`, C.ink, seg(t, 3.5, 4.4));
  strip(ctx, "OPDS书库", X - 4, 550, `500 128px ${SERIF}`, C.blueDeep, seg(t, 3.9, 4.8));
  ctx.restore();
  ctx.save(); ctx.letterSpacing = "-1px";
  strip(ctx, "Your shelf, served from your PC.", X, 640, `italic 42px ${SERIF}`, C.copy, seg(t, 4.5, 5.3));
  ctx.restore();
  const c = seg(t, 5.0, 5.8);
  if (c > 0) {
    ctx.save(); ctx.globalAlpha = c; ctx.translate(0, 16 * (1 - out(c))); ctx.font = `30px ${SANS}`; ctx.fillStyle = C.copy;
    ctx.fillText("Windows 版：解压就能用，不用 Docker", X, 730); ctx.fillText("通用 OPDS 协议，支持 OPDS 的阅读器都能连", X, 778); ctx.restore();
  }
  ctx.save(); ctx.font = `600 22px ${MONO}`;
  let x = X;
  FORMATS.forEach((f, i) => {
    const w = ctx.measureText(f).width + 28;
    tag(ctx, f, x + w / 2, 870, seg(t, 5.6 + i * 0.12, 6.05 + i * 0.12), { bg: i === 5 ? C.blueDeep : C.ink, font: `600 22px ${MONO}` });
    x += w + 14;
  });
  ctx.restore();
}

/* ---- 01 解压就能用 / Unzip and run (8–15) ---- */
const FILES = [["calibre", "dir"], ["data", "dir"], ["_internal", "dir"], ["Treader OPDS书库.exe", "exe"], ["README.txt", "txt"]];
function fileIcon(ctx, kind, x, y, s) {
  ctx.save(); ctx.translate(x, y);
  if (kind === "dir") {
    ctx.fillStyle = "#e9b949"; rr(ctx, -s / 2, -s * 0.32, s * 0.45, s * 0.2, 3); ctx.fill();
    ctx.fillStyle = "#f4cd62"; rr(ctx, -s / 2, -s * 0.22, s, s * 0.62, 4); ctx.fill();
  } else if (kind === "exe" && IMG[ICON]) {
    ctx.drawImage(IMG[ICON], -s / 2, -s / 2, s, s);
  } else {
    ctx.fillStyle = C.white; ctx.strokeStyle = C.line; ctx.lineWidth = 2; rr(ctx, -s * 0.36, -s / 2, s * 0.72, s, 3); ctx.fill(); ctx.stroke();
    ctx.fillStyle = C.line; for (let i = 0; i < 3; i++) ctx.fillRect(-s * 0.22, -s * 0.2 + i * s * 0.18, s * 0.44, 2);
  }
  ctx.restore();
}
function sceneUnzip(ctx, lt) {
  heading(ctx, lt, { x: 120, y: 230, num: "01 — UNZIP & RUN", title: "Unzip, click,\nit runs.", size: 84,
    zh: "从 Releases 下载 zip，解压到一个文件夹，\n双击 Treader OPDS书库.exe。\n不用装 Docker、Python 或 Calibre。" });
  const CX = 1260, CY = 520;
  // zip 包落下，翻过来变成解压出的文件夹。/ The zip lands and flips over into the unpacked folder.
  const zin = out(seg(lt, 0.3, 1.0)), flip = inOut(seg(lt, 1.3, 2.0)), sx = Math.cos(Math.PI * flip);
  const pop = back(seg(lt, 3.0, 3.6)), gone = seg(lt, 3.0, 3.3);
  if (zin > 0 && flip < 0.5) {
    card(ctx, { x: CX, y: CY - 60 * (1 - zin), w: 260, h: 320, r: 14, sx, alpha: zin, lift: 0.2 });
    if (sx > 0.1) {
      ctx.save(); ctx.globalAlpha *= zin; ctx.translate(CX, CY - 60 * (1 - zin)); ctx.scale(sx, 1);
      ctx.fillStyle = C.blueDeep; ctx.fillRect(-12, -160, 24, 190);
      for (let i = 0; i < 8; i++) { ctx.fillStyle = i % 2 ? C.white : C.ink; ctx.fillRect(-12, -150 + i * 22, 24, 11); }
      ctx.font = `600 44px ${MONO}`; ctx.fillStyle = C.ink; ctx.textAlign = "center"; ctx.fillText("ZIP", 0, 100);
      ctx.restore();
      tag(ctx, "treader-opds-library-windows-x64.zip", CX, CY + 160, seg(lt, 0.7, 1.1) * (1 - seg(lt, 1.2, 1.4)),
        { bg: C.white, fg: C.ink, font: `500 20px ${MONO}` });
    }
  }
  const w = 620, h = 400, exeY = CY - h / 2 + 100 + 3 * 60;
  if (flip >= 0.5 && gone < 1) {
    ctx.save(); ctx.globalAlpha *= 1 - gone;
    card(ctx, { x: CX, y: CY, w, h, r: 12, sx: -sx, lift: 0.2, facet: false });
    if (-sx > 0.2) {
      ctx.save(); ctx.translate(CX, CY); ctx.scale(-sx, 1);
      ctx.fillStyle = "#f3f4f7"; ctx.fillRect(-w / 2 + 1, -h / 2 + 1, w - 2, 52);
      ctx.font = `22px ${SANS}`; ctx.fillStyle = C.muted; ctx.textBaseline = "middle"; ctx.fillText("D:\\  ›  " + APP, -w / 2 + 24, -h / 2 + 27);
      FILES.forEach(([name, kind], i) => {
        const y = -h / 2 + 100 + i * 60, hot = kind === "exe" && lt > 2.4;
        if (hot) { ctx.fillStyle = "rgba(58,95,156,0.14)"; rr(ctx, -w / 2 + 12, y - 26, w - 24, 52, 6); ctx.fill(); }
        fileIcon(ctx, kind, -w / 2 + 52, y, 34);
        ctx.font = `${kind === "exe" ? 600 : 400} 26px ${SANS}`; ctx.fillStyle = C.ink; ctx.fillText(name, -w / 2 + 90, y + 1);
      });
      ctx.restore();
    }
    ctx.restore();
    // 鼠标移到 exe 上双击。/ The cursor moves onto the exe and double-clicks.
    const k = out(seg(lt, 1.8, 2.4)), px = lerp(CX + 300, CX - w / 2 + 160, k), py = lerp(CY + 260, exeY + 4, k);
    for (const at of [2.55, 2.75]) ripple(ctx, px, py, seg(lt, at, at + 0.4));
    pointer(ctx, px, py, seg(lt, 1.7, 1.9) * (1 - gone), clamp(1 - Math.min(Math.abs(lt - 2.55), Math.abs(lt - 2.75)) / 0.1));
  }
  if (pop > 0) {
    const map = appWindow(ctx, lt, { x: 1250, y: 560, w: 1000, scale: pop, unfold: seg(lt, 3.3, 3.9), list: [{ img: SHOT("books") }] });
    markUrl(ctx, map, lt, 4.2, 7.0, "阅读器里填这个地址");
  }
}

/* ---- 面板操作场景的共用部分 / Shared parts of the panel scenes ---- */
// 窗口固定在右边；镜头按 cam 推拉，鼠标按 mouse 走。/ The window sits on the right; the camera follows cam and the
// cursor follows mouse.
const WIN = { x: 1210, y: 560, w: 1120 };
function panelScene(ctx, lt, o) {
  const cam = camAt(lt, o.cam);
  let map;
  withCam(ctx, cam, () => {
    // 推近时标题淡掉，不在画面边上露半截。/ The heading fades while zoomed so no half of it shows at the edge.
    ctx.save(); ctx.globalAlpha *= clamp((1.35 - cam.z) / 0.35); heading(ctx, lt, o.heading); ctx.restore();
    const e = out(seg(lt, 0.2, 0.9));
    map = appWindow(ctx, lt, { ...WIN, y: WIN.y + 50 * (1 - e), alpha: e, list: o.list.map(([n, at]) => ({ img: SHOT(n), at })) });
    if (o.world) o.world(map, cam);
  });
  if (o.mouse) cursor(ctx, lt, cam, map, o.mouse);
  for (const [text, a, b] of o.subs || []) sub(ctx, lt, text, a, b);
}
// 截图坐标里的点换成镜头要对准的世界坐标。/ A screenshot point as the world point for the camera.
const WTH = Math.round(WIN.w * 0.036);
const W0 = (sx, sy) => [WIN.x - WIN.w / 2 + sx * WIN.w / 1440, WIN.y - (WIN.w * 900 / 1440 + WTH) / 2 + WTH + sy * WIN.w / 1440];
const CAM0 = [W / 2, H / 2, 1];
const camOn = (t, sx, sy, z) => [t, ...W0(sx, sy), z];

/* ---- 02 上传和转换 / Upload and convert (15–28) ---- */
function sceneUpload(ctx, lt) {
  panelScene(ctx, lt, {
    heading: { x: 120, y: 230, num: "02 — UPLOAD & CONVERT", title: "Drop it in,\nit's converted.", size: 76,
      zh: "小说和漫画一起传，\n自动转成适合墨水屏的 EPUB 和 CBZ；\n自带 Calibre，MOBI、AZW3 也能转。" },
    list: [["upload", 0], ["upload_picked", 3.0], ["upload_running", 6.2], ["upload_done", 8.8], ["books_new", 10.4]],
    cam: [[0, ...CAM0], [1.4, ...CAM0], camOn(2.3, 640, 360, 2.0), camOn(4.0, 640, 420, 2.0), camOn(4.8, 430, 620, 2.0),
      camOn(6.4, 700, 260, 1.6), camOn(8.6, 700, 260, 1.6), [10.0, ...CAM0]],
    mouse: { from: 1.3, to: 6.4, clicks: [2.7, 5.6], keys: [[1.3, 1000, 700], [2.4, 639, 357], [4.3, 639, 357], [5.3, 202, 769]] },
    subs: [["① 点“选文件”，或者把文件、文件夹直接拖进来", 2.0, 4.4], ["② 点“开始上传”", 4.5, 6.2],
      ["③ 后台自动转换：小说整理成 EPUB，漫画切成一屏一页的 CBZ", 6.4, 9.6], ["④ 传完就进书库，阅读器里马上能看到", 10.2, 12.8]],
  });
}

/* ---- 03 改封面和元数据 / Covers and metadata (28–43) ---- */
function sceneEdit(ctx, lt) {
  panelScene(ctx, lt, {
    heading: { x: 120, y: 230, num: "03 — COVERS & METADATA", title: "Edit covers\nand details.", size: 76,
      zh: "封面、书名、作者、系列、序号、\n话数和简介，都能在面板里改；\n阅读器里看到的就是改好的。" },
    list: [["item", 0], ["item_cover", 2.6], ["item_series", 5.4], ["item_saved", 6.9], ["books_cover", 7.9],
      ["comic_item", 9.4], ["comic_item_typed", 10.9], ["comic_item_saved", 12.4]],
    cam: [[0, ...CAM0], [1.0, ...CAM0], camOn(1.9, 300, 520, 1.9), camOn(3.8, 300, 520, 1.9), camOn(4.6, 760, 560, 1.9),
      camOn(7.2, 760, 560, 1.9), [8.0, ...CAM0], [9.2, ...CAM0], camOn(10.0, 760, 420, 1.9), camOn(13.4, 760, 420, 1.9), [14.6, ...CAM0]],
    mouse: { from: 1.0, to: 13.4, clicks: [2.2, 5.0, 6.6, 10.5, 12.0],
      keys: [[1.0, 900, 800], [1.9, 176, 707], [3.9, 176, 707], [4.7, 700, 524], [5.6, 700, 524], [6.3, 452, 727],
        [7.6, 452, 727], [9.4, 900, 700], [10.2, 700, 303], [11.2, 700, 303], [11.8, 452, 588]] },
    subs: [["换封面：点“选择文件”，挑一张图，马上换好", 1.6, 4.2], ["系列、序号、作者、简介，改完点“保存”", 4.4, 7.6],
      ["书库里也换上了新封面", 7.9, 9.2], ["漫画也一样：每一话的标题、系列、话数和简介", 9.6, 14.6]],
  });
}

/* ---- 04 漫画 / Comics (43–49) ---- */
function sceneComics(ctx, lt) {
  panelScene(ctx, lt, {
    heading: { x: 120, y: 230, num: "04 — COMICS", title: "Comics, by\nseries.", size: 76,
      zh: "漫画按系列和话整理，\n长条漫画自动切成一屏一页；\nWEBTOON 也能直接下载、订阅。" },
    list: [["comics", 0], ["series", 2.4]],
    cam: [[0, ...CAM0], [0.8, ...CAM0], camOn(1.6, 548, 437, 1.6), camOn(2.6, 548, 437, 1.6), [3.4, ...CAM0]],
    mouse: { from: 0.8, to: 3.2, clicks: [2.1], keys: [[0.8, 1000, 750], [1.8, 548, 437]] },
    subs: [["点开一部漫画，按话排好", 1.4, 3.6], ["长条漫画自动切页；WEBTOON 在“漫画下载”里", 3.7, 5.8]],
    world: () => tag(ctx, "WEBTOON", 1640, 930, seg(lt, 3.8, 4.4), { bg: C.blueDeep }),
  });
}

/* ---- 05 开机启动和托盘 / Startup and tray (49–56) ---- */
const TRAY = { x: 1790, y: 1052 };
function sceneTray(ctx, lt) {
  const m = inOut(seg(lt, 3.9, 4.6));
  const cam = camAt(lt, [[0, ...CAM0], [0.6, ...CAM0], camOn(1.3, 280, 590, 2.1), camOn(3.0, 280, 590, 2.1), [3.7, ...CAM0]]);
  let map;
  withCam(ctx, cam, () => {
    ctx.save(); ctx.globalAlpha *= clamp((1.35 - cam.z) / 0.35);
    heading(ctx, lt, { x: 120, y: 230, num: "05 — TRAY & STARTUP", title: "Always on,\nout of the way.", size: 76,
      zh: "关窗口缩到右下角托盘，书源一直在；\n可以开机自动启动、启动时只在托盘。\n不设密码时只有这台电脑能管理书库。" });
    ctx.restore();
    // 任务栏一角。/ A corner of the taskbar.
    const bar = out(seg(lt, 3.6, 4.0));
    ctx.save(); ctx.globalAlpha *= bar; ctx.fillStyle = "rgba(243,244,247,0.96)"; ctx.fillRect(1380, H - 56 * bar, W - 1380, 56);
    ctx.fillStyle = C.line; ctx.fillRect(1380, H - 56 * bar, W - 1380, 1);
    ctx.font = `20px ${SANS}`; ctx.fillStyle = C.ink; ctx.textAlign = "right"; ctx.fillText("20:30", W - 28, H - 28 * bar + 7);
    ctx.fillStyle = C.muted; ctx.font = `22px ${SANS}`; ctx.fillText("^", TRAY.x - 120, H - 28 * bar + 9);
    if (IMG[ICON]) ctx.drawImage(IMG[ICON], TRAY.x - 15, H - 28 * bar - 15, 30, 30);
    ctx.restore();
    const e = out(seg(lt, 0.2, 0.9));
    map = appWindow(ctx, lt, { x: lerp(WIN.x, TRAY.x, m), y: lerp(WIN.y + 50 * (1 - e), TRAY.y, m), w: WIN.w, scale: lerp(1, 0.03, m),
      alpha: e * (1 - seg(m, 0.8, 1)), list: [{ img: SHOT("settings_app") }, { at: 2.0, img: SHOT("settings_checked") }, { at: 2.9, img: SHOT("settings_saved") }] });
    // 托盘菜单（照 app/desktop.py 的菜单项）。/ The tray menu, with the items of app/desktop.py.
    const p = seg(lt, 4.9, 5.3);
    if (p > 0) {
      const w = 430, h = 210, x = TRAY.x - w + 40, y = TRAY.y - 40 - h;
      ctx.save(); ctx.globalAlpha *= p; ctx.translate(0, 14 * (1 - out(p)));
      card(ctx, { x: x + w / 2, y: y + h / 2, w, h, r: 10, lift: 0.3, facet: false });
      ctx.textBaseline = "middle";
      ctx.font = `600 24px ${SANS}`; ctx.fillStyle = C.ink; ctx.fillText("打开 " + APP, x + 28, y + 40);
      ctx.font = `24px ${SANS}`; ctx.fillText("复制书源地址", x + 28, y + 92);
      ctx.font = `19px ${MONO}`; ctx.fillStyle = C.muted; ctx.fillText(OPDS_URL, x + 28, y + 124);
      ctx.fillStyle = C.line; ctx.fillRect(x + 16, y + 150, w - 32, 1);
      ctx.font = `24px ${SANS}`; ctx.fillStyle = C.ink; ctx.fillText("退出（停止书源服务）", x + 28, y + 180);
      ctx.restore();
    }
  });
  cursor(ctx, lt, cam, map, { from: 0.6, to: 3.4, clicks: [1.6, 1.95, 2.7], keys: [[0.6, 900, 800], [1.4, 165, 549], [1.75, 165, 586], [2.4, 181, 664]] });
  if (lt > 3.4 && lt < 3.9) tag(ctx, "✕", WIN.x + WIN.w / 2 - 22, WIN.y - 330, life(lt, 3.4, 3.9, 0.15, 0.15), { bg: "#c42b1c" });
  sub(ctx, lt, "设置里勾上“开机自动启动”和“只在托盘”，点“保存”", 1.0, 3.6);
  sub(ctx, lt, "关掉窗口只是缩到托盘，书源服务照常运行", 4.2, 7.0);
}

/* ---- 在 Treader 上操作 / On Treader ---- */
// 设备大一点放在右边；镜头推近到手指点的地方。截图坐标是屏幕图片的像素（684×1216）。
// The device sits large on the right; the camera moves in on each tap. Shot coordinates are screen pixels (684×1216).
const DV = { kind: "metalio", x: 1330, y: 540, scale: 1.4, a: 0 };
const onScreen = (sx, sy) => [DV.x + (-MET.w / 2 + MET.pad + MET.bz + sx * MET.iw / 684) * DV.scale,
  DV.y + (-MET.h / 2 + MET.pad + MET.bz + sy * MET.ih / 1216) * DV.scale];
// 镜头跟着点击走：每次点之前 0.55 秒推到那里，最后退回全景。/ The camera follows the taps: it reaches each one 0.55 s
// before, and pulls back at the end.
function tapCam(taps, z, start, end) {
  const keys = [[0, ...CAM0], [start, ...CAM0]];
  for (const [at, sx, sy] of taps) {
    const [x, y] = onScreen(sx, sy), cy = clamp(y, H / 2 - 120 * z, H / 2 + 120 * z);
    keys.push([at - 0.55, x, cy, z], [at + 0.25, x, cy, z]);
  }
  // 最后一下点完，退到能看全屏幕的位置，看下载进度和结果。/ After the last tap, pull back to the whole screen to
  // show the progress and the result.
  const [sx, sy] = screenCenter(DV), lastAt = taps[taps.length - 1][0];
  keys.push([lastAt + 0.9, sx, sy, 1.15], [end - 0.8, sx, sy, 1.15], [end, ...CAM0]);
  return keys;
}
// 小一点的电脑窗口，在左下，下载时纸飞机从这里飞到设备。/ A smaller PC window bottom left; paper planes fly from it
// to the device while downloading.
const PC = { x: 470, y: 820, w: 560 };
function deviceScene(ctx, lt, o) {
  const cam = camAt(lt, o.cam);
  withCam(ctx, cam, () => {
    ctx.save(); ctx.globalAlpha *= clamp((1.5 - cam.z) / 0.35);
    heading(ctx, lt, { x: 120, y: 110, num: o.num, title: o.title, size: 66 });
    // 步骤：走到哪一步就点亮哪一步。/ Steps light up as the device reaches them.
    o.steps.forEach(([at, text], i) => {
      const p = seg(lt, 0.8 + i * 0.12, 1.3 + i * 0.12);
      if (p <= 0) return;
      const on = lt >= at && (i === o.steps.length - 1 || lt < o.steps[i + 1][0]), y = 345 + i * 46;
      ctx.save(); ctx.globalAlpha *= p * (on ? 1 : 0.42); ctx.translate(14 * (1 - out(p)), 0);
      ctx.beginPath(); ctx.arc(134, y - 9, 15, 0, Math.PI * 2); ctx.fillStyle = on ? C.blueDeep : C.ink; ctx.fill();
      ctx.font = `600 17px ${MONO}`; ctx.fillStyle = C.white; ctx.textAlign = "center"; ctx.fillText(String(i + 1), 134, y - 3);
      ctx.textAlign = "left"; ctx.font = `${on ? 600 : 400} 27px ${SANS}`; ctx.fillStyle = C.ink; ctx.fillText(text, 166, y);
      ctx.restore();
    });
    ctx.restore();
    const e = out(seg(lt, 0.2, 0.9));
    const map = appWindow(ctx, lt, { ...PC, y: PC.y + 40 * (1 - e), alpha: e, list: [{ img: SHOT(o.pc || "books") }] });
    if (o.markUrl) markUrl(ctx, map, lt, o.markUrl[0], o.markUrl[1], null);
    // 无线连线和纸飞机。/ The wireless link and the paper planes.
    const P = [[760, 640], [880, 470], [960, 420], [1050, 450]];
    ctx.save(); ctx.globalAlpha *= e; ctx.setLineDash([8, 10]); ctx.lineDashOffset = -lt * 30; ctx.lineWidth = 2.5; ctx.strokeStyle = "rgba(58,95,156,0.6)";
    ctx.beginPath(); ctx.moveTo(...P[0]); ctx.bezierCurveTo(...P[1], ...P[2], ...P[3]); ctx.stroke(); ctx.restore();
    ctx.save(); ctx.globalAlpha *= e; ctx.font = `600 16px ${MONO}`; ctx.fillStyle = C.blueDeep; ctx.letterSpacing = "3px"; ctx.fillText("WI-FI · LAN", 790, 470); ctx.restore();
    for (const [a, b] of o.planes || []) flyPlane(ctx, P, seg(lt, a, b), 0.6, 0.4);
    // 设备，屏幕是固件画的页。/ The device, with screens drawn by the firmware.
    const d = out(seg(lt, 0.1, 0.8)), s = pick(lt, o.screens.map(([n, at, full]) => ({ img: DEV(n), at, full })));
    const scr = s.img ? { img: s.img } : { swap: { from: s.from, to: s.to, p: s.p, soft: !s.full } };
    device(ctx, lt, { ...DV, y: DV.y + 50 * (1 - d), alpha: d, screen: { unfold: o.unfold ? seg(lt, 0.5, 1.2) : 1, ...scr } });
  });
  for (const [at, sx, sy] of o.taps) tap(ctx, ...toScreen(cam, onScreen(sx, sy)), lt, at);
  for (const [text, a, b] of o.subs) sub(ctx, lt, text, a, b);
}

/* ---- 06 添加书源 / Adding the source (56–70) ---- */
const SETUP_TAPS = [[2.0, 160, 820], [3.3, 200, 240], [4.6, 184, 1132], [5.8, 200, 274], [7.2, 578, 1110], [8.4, 200, 370],
  [9.9, 578, 1108], [11.1, 496, 1132]];
function sceneSetup(ctx, lt) {
  deviceScene(ctx, lt, {
    num: "06 — ON TREADER 2.0", title: "Add the\nsource.", unfold: true,
    steps: [[0, "设置 › 内容来源"], [3.3, "网上书源 › 添加书源"], [5.8, "填名称和地址"], [11.1, "保存"]],
    screens: [["settings/home", 0], ["settings/source", 2.25], ["set_empty", 3.55], ["set_form", 4.85], ["set_name", 6.05],
      ["set_form_name", 7.45], ["set_url", 8.65], ["set_form_done", 10.15], ["set_saved", 11.35]],
    taps: SETUP_TAPS, cam: tapCam(SETUP_TAPS, 1.7, 1.2, 13.4), markUrl: [8.2, 11.0], pc: "books",
    subs: [["在 Treader 上打开 设置 › 内容来源", 1.2, 3.1], ["点“网上书源”，再点“添加书源”", 3.2, 5.6],
      ["名称随便起，比如 Treader OPDS书库", 5.7, 8.1], ["地址填面板顶上显示的那个：" + OPDS_URL, 8.2, 10.9], ["点“保存”，书源就加好了", 11.0, 13.6]],
  });
}

/* ---- 07 从书库下载小说 / Novels from the library (70–81) ---- */
const LIB_TAPS = [[1.6, 394, 116], [2.8, 250, 284], [3.9, 200, 370], [5.0, 462, 1028], [6.1, 150, 490], [7.3, 186, 1132]];
function sceneLibrary(ctx, lt) {
  deviceScene(ctx, lt, {
    num: "07 — NOVELS", title: "From the\nlibrary.",
    steps: [[0, "书库右上角的书源图标"], [2.8, "Treader OPDS书库 › 小说"], [6.1, "选一本，下载 EPUB"], [8.9, "存进书库"]],
    screens: [["demo_book/shelf", 0], ["sources", 1.85], ["root", 3.05], ["books", 4.15], ["books2", 5.25], ["book", 6.35],
      ["book_downloading", 7.55], ["book_done", 8.9]],
    taps: LIB_TAPS, cam: tapCam(LIB_TAPS, 1.7, 0.9, 10.8), planes: [[7.6, 8.9]], pc: "books",
    subs: [["在书库页，点右上角的书源图标", 0.9, 2.6], ["选书源，进“小说”", 2.7, 4.8], ["翻页，点开《红楼梦》", 4.9, 6.9],
      ["点“下载 EPUB”，存进书库", 7.0, 10.6]],
  });
}

/* ---- 08 从漫画下载 / Comics from the comics tab (81–93) ---- */
const COMIC_TAPS = [[1.6, 540, 116], [2.7, 250, 280], [3.8, 200, 564], [4.9, 200, 468], [6.0, 462, 1028], [7.0, 250, 276], [8.1, 186, 1132]];
function sceneComicDl(ctx, lt) {
  deviceScene(ctx, lt, {
    num: "08 — COMICS", title: "From the\ncomics tab.",
    steps: [[0, "漫画页右上角的书源图标"], [2.7, "书源 › 漫画 › 选系列"], [7.0, "选一话，下载 CBZ"], [10.3, "回漫画页就能看"]],
    screens: [["demo_comic/shelf", 0], ["sources_comic", 1.85], ["root_comic", 2.95], ["comics", 4.05], ["series", 5.15],
      ["series2", 6.25], ["episode", 7.25], ["episode_downloading", 8.35], ["episode_done", 9.5], ["demo_comic/reader", 10.3, true]],
    taps: COMIC_TAPS, cam: tapCam(COMIC_TAPS, 1.7, 0.9, 10.1), planes: [[8.4, 9.5]], pc: "comics",
    subs: [["在漫画页，点右上角的书源图标", 0.9, 2.5], ["进“漫画”，选《海边的少年》", 2.6, 5.7], ["翻到第 8 话，点“下载 CBZ”", 5.8, 9.4],
      ["下载完存进漫画，按系列放好，打开就看", 9.6, 12.0]],
  });
}

/* ---- 09 通用 OPDS / Standard OPDS (93–99) ---- */
const READERS = ["Treader 2.0", "其他电子书阅读器", "手机 / 平板阅读 App", "支持 OPDS 的开源固件"];
function sceneGeneric(ctx, lt) {
  halo(ctx, W / 2, 330, 210, seg(lt, 0.1, 1.0), lt * 0.03);
  ctx.save(); ctx.font = `600 64px ${MONO}`; ctx.fillStyle = C.blueDeep; ctx.textAlign = "center"; ctx.textBaseline = "middle";
  ctx.globalAlpha *= seg(lt, 0.4, 1.0); ctx.fillText("OPDS", W / 2, 330); ctx.restore();
  eyebrow(ctx, "AN OPEN STANDARD", W / 2, 600, seg(lt, 0.6, 1.4), "center");
  ctx.save(); ctx.letterSpacing = "-3px";
  strip(ctx, "通用 OPDS 协议", W / 2, 700, `500 76px ${SERIF}`, C.ink, seg(lt, 0.8, 1.6), "center");
  ctx.restore();
  const c = seg(lt, 1.5, 2.2);
  if (c > 0) {
    ctx.save(); ctx.globalAlpha = c; ctx.font = `30px ${SANS}`; ctx.fillStyle = C.copy; ctx.textAlign = "center";
    ctx.fillText("Treader OPDS书库 发的是标准的 OPDS 目录，不只给 Treader 用：", W / 2, 780);
    ctx.fillText("任何支持 OPDS 的阅读器、App 和固件，填上同一个地址就能浏览、下载。", W / 2, 826); ctx.restore();
  }
  ctx.save(); ctx.font = `600 24px ${SANS}`;
  const ws = READERS.map((r) => ctx.measureText(r).width + 28), total = ws.reduce((a, b) => a + b, 0) + 18 * (READERS.length - 1);
  let x = W / 2 - total / 2;
  READERS.forEach((r, i) => {
    tag(ctx, r, x + ws[i] / 2, 920, seg(lt, 2.4 + i * 0.18, 2.9 + i * 0.18), { bg: i ? C.ink : C.blueDeep, font: `600 24px ${SANS}`, h: 46 });
    x += ws[i] + 18;
  });
  ctx.restore();
}

/* ---- 结尾 / Ending (99–105) ---- */
function sceneEnd(ctx, lt) {
  halo(ctx, W / 2, 440, 300, seg(lt, 0.1, 1.2), lt * 0.02);
  ctx.save(); ctx.letterSpacing = "-7px";
  const f1 = `500 130px ${SERIF}`;
  ctx.font = f1;
  const a = ctx.measureText("Treader ").width, b = ctx.measureText("OPDS书库").width, x0 = W / 2 - (a + b) / 2;
  strip(ctx, "Treader ", x0, 510, f1, C.ink, seg(lt, 0.6, 1.5));
  strip(ctx, "OPDS书库", x0 + a, 510, f1, C.blueDeep, seg(lt, 1.0, 1.9));
  ctx.restore();
  ctx.save(); ctx.letterSpacing = "-1px";
  strip(ctx, "Your shelf, served from your PC.", W / 2, 596, `italic 44px ${SERIF}`, C.copy, seg(lt, 1.5, 2.3), "center");
  ctx.restore();
  const c = seg(lt, 2.2, 3.0);
  if (c > 0) {
    ctx.save(); ctx.globalAlpha = c; ctx.font = `28px ${SANS}`; ctx.fillStyle = C.copy; ctx.textAlign = "center";
    ctx.fillText("通用 OPDS 协议 · Windows 版和 Docker 版都在 GitHub 上，开源，Apache-2.0", W / 2, 682); ctx.restore();
  }
  eyebrow(ctx, "GITHUB.COM/BIDABRAIN/TREADER-EINK", W / 2, 780, seg(lt, 2.6, 3.5), "center");
  const f = seg(lt, 5.0, 6.0);
  if (f > 0) { ctx.fillStyle = `rgba(238,240,244,${f})`; ctx.fillRect(0, 0, W, H); }
}

/* ---- 时间线 / Timeline ---- */
const SCENES = [
  { at: 0, draw: sceneOpening },
  { at: 8, draw: sceneUnzip },
  { at: 15, draw: sceneUpload },
  { at: 28, draw: sceneEdit },
  { at: 43, draw: sceneComics },
  { at: 49, draw: sceneTray },
  { at: 56, draw: sceneSetup },
  { at: 70, draw: sceneLibrary },
  { at: 81, draw: sceneComicDl },
  { at: 93, draw: sceneGeneric },
  { at: 99, draw: sceneEnd },
];
const DUR = 105;
const CUTS = SCENES.slice(1).map((s) => s.at);

function drawFilm(ctx, t) {
  ground(ctx);
  let i = SCENES.length - 1;
  while (i > 0 && t < SCENES[i].at) i--;
  SCENES[i].draw(ctx, t - SCENES[i].at);
  CUTS.forEach((c, k) => { if (t > c - 0.5 && t < c + 0.5) wipe(ctx, t - (c - 0.5), k % 2 ? -1 : 1); });
}

const DEVICE_SCREENS = ["settings/home", "settings/source", "set_empty", "set_form", "set_name", "set_form_name", "set_url",
  "set_form_done", "set_saved", "demo_book/shelf", "sources", "root", "books", "books2", "book", "book_downloading", "book_done",
  "demo_comic/shelf", "sources_comic", "root_comic", "comics", "series", "series2", "episode", "episode_downloading",
  "episode_done", "demo_comic/reader"];
const IMAGES = [ICON, ...DEVICE_SCREENS.map(DEV),
  ...["books", "comics", "series", "upload", "upload_picked", "upload_running", "upload_done", "books_new", "item", "item_cover",
    "item_series", "item_saved", "books_cover", "comic_item", "comic_item_typed", "comic_item_saved", "settings_app",
    "settings_checked", "settings_saved"].map(SHOT)];
startPlayer({ dur: DUR, fade: 3, draw: drawFilm, images: IMAGES });
