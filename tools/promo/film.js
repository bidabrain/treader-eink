// SPDX-FileCopyrightText: 2026 Treader contributors
// SPDX-License-Identifier: Apache-2.0
// 中文：Treader 2.0 宣传片的分镜（1 分钟）。每个场景是 draw(ctx, 场内秒数)；场景之间用一页纸翻过去转场。设备屏幕用
// tools/page_render 画出来的真实界面（先跑 tools/page_render/run.sh）。
// English: The Treader 2.0 promo storyboard (one minute). Each scene is draw(ctx, seconds into the scene); scenes
// change with a sheet folding over. Device screens are real pages drawn by tools/page_render (run
// tools/page_render/run.sh first).
"use strict";

/* ---- 开场 / Opening (0–11) ---- */
// 和网站首屏同一个动作：蓝色折纸光圈展开，白纸落下压出折痕、一分为二，两半翻过来变成 Metalio 和小纸 Pico。
// The same move as the site's hero: the blue folded halo opens, a sheet lands and creases, splits in two, and the
// halves flip into the Metalio and the Read Pico.
const HX = 1370, HY = 545, HALO_R = 240 * K;
const AREA = { x: HX - 240 * K, y: HY - 270 * K };
const PICO_END = { x: AREA.x + 480 * K - 0.02 * 480 * K - PICO.w / 2, y: AREA.y + 10 * K + PICO.h / 2, a: 6 };
const MET_END = { x: AREA.x + 0.02 * 480 * K + MET.w / 2, y: AREA.y + 40 * K + MET.h / 2, a: -5 };
const SHEET = { w: 720, h: 660, x: HX, y: HY + 20 };

// 光圈：折成 16 瓣的圆纸。/ The halo: a round sheet folded into 16 petals.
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

const FORMATS = ["TXT", "EPUB", "MOBI", "AZW3", "CBZ"];
function sceneOpening(ctx, t) {
  halo(ctx, HX, HY, HALO_R, seg(t, 0.1, 1.2));
  const land = out(seg(t, 0.5, 1.5)), crease = seg(t, 1.5, 2.0), split = inOut(seg(t, 2.0, 2.5));
  const flip = inOut(seg(t, 2.5, 3.4)), morph = inOut(seg(t, 3.3, 5.0));
  const float = t > 5.0 ? Math.sin((t - 5.0) * Math.PI * 2 / 5) : 0;
  if (land > 0) {
    const half = SHEET.w / 2, yOff = (1 - land) * -80, rotIn = (1 - land) * -5;
    ctx.save(); ctx.globalAlpha = clamp(land * 2);
    if (split <= 0) {
      card(ctx, { x: SHEET.x, y: SHEET.y + yOff, w: SHEET.w, h: SHEET.h, a: rotIn, r: 2, lift: 0.3 * (1 - land) });
      if (crease > 0) {
        ctx.save(); ctx.translate(SHEET.x, SHEET.y + yOff); ctx.setLineDash([10, 9]); ctx.lineWidth = 2; ctx.strokeStyle = "rgba(58,95,156,0.75)";
        ctx.beginPath(); ctx.moveTo(0, -SHEET.h / 2 + 18); ctx.lineTo(0, -SHEET.h / 2 + 18 + (SHEET.h - 36) * out(crease)); ctx.stroke(); ctx.restore();
      }
    } else {
      const L = { x: lerp(SHEET.x - half / 2 - split * 24, MET_END.x, morph), y: lerp(SHEET.y + yOff, MET_END.y, morph) + float * 4 };
      const R = { x: lerp(SHEET.x + half / 2 + split * 24, PICO_END.x, morph), y: lerp(SHEET.y + yOff, PICO_END.y, morph) - float * 4 };
      const detail = seg(t, 4.6, 5.0);
      // 白纸先翻到蓝色背面，再翻回白色正面成了机身。/ The sheet flips to its blue back, then on to the white front
      // that becomes the body.
      const sx = Math.cos(Math.PI * 2 * flip);
      device(ctx, t, {
        kind: "metalio", x: L.x, y: L.y, a: lerp(rotIn, MET_END.a, morph), w: lerp(half, MET.w, morph), h: lerp(SHEET.h, MET.h, morph),
        r: lerp(2, MET.r, morph), sx, lift: Math.sin(Math.PI * flip) * 0.8, detail, keys: seg(t, 4.6, 5.3), pop: back(seg(t, 4.5, 5.1)),
        screen: { unfold: seg(t, 5.0, 5.8), ...pages(t, [{ img: "demo_book/reader_100" }, { at: 9.4, img: "demo_comic/reader_100" }]) },
      });
      device(ctx, t, {
        kind: "pico", x: R.x, y: R.y, a: lerp(rotIn, PICO_END.a, morph), w: lerp(half, PICO.w, morph), h: lerp(SHEET.h, PICO.h, morph),
        r: lerp(2, PICO.r, morph), sx, lift: Math.sin(Math.PI * flip) * 0.8, detail,
        screen: { unfold: seg(t, 5.3, 6.1), ...pages(t, [{ img: "home/normal_100" }, { at: 8.6, img: "demo_book/shelf_100" }]) },
      });
    }
    ctx.restore();
  }
  // 标题。/ The title.
  const X = 150;
  eyebrow(ctx, "OPEN SOURCE · E-INK READER · ESP32-S3 / S31", X, 330, seg(t, 5.2, 6.1));
  ctx.save(); ctx.letterSpacing = "-9px";
  const font = `500 176px ${SERIF}`;
  ctx.font = font;
  const tw = ctx.measureText("Treader ").width;
  strip(ctx, "Treader ", X - 6, 520, font, C.ink, seg(t, 5.6, 6.5));
  strip(ctx, "2.0", X - 6 + tw, 520, font, C.blueDeep, seg(t, 6.1, 7.0));
  ctx.restore();
  ctx.save(); ctx.letterSpacing = "-1px";
  strip(ctx, "A quiet reader, all offline.", X, 610, `italic 50px ${SERIF}`, C.copy, seg(t, 6.6, 7.4));
  ctx.restore();
  const c = seg(t, 7.3, 8.1);
  if (c > 0) {
    ctx.save(); ctx.globalAlpha = c; ctx.translate(0, 16 * (1 - out(c))); ctx.font = `30px ${SANS}`; ctx.fillStyle = C.copy;
    ctx.fillText("小纸 Pico 和 Metalio E-Ink4-Plus 上的", X, 712); ctx.fillText("开源墨水屏阅读固件", X, 760); ctx.restore();
  }
  ctx.save(); ctx.font = `600 22px ${MONO}`;
  let x = X;
  FORMATS.forEach((f, i) => {
    const w = ctx.measureText(f).width + 28;
    tag(ctx, f, x + w / 2, 850, seg(t, 8.0 + i * 0.12, 8.45 + i * 0.12), { bg: i === 4 ? C.blueDeep : C.ink, font: `600 22px ${MONO}` });
    x += w + 14;
  });
  ctx.restore();
  const cap = seg(t, 8.8, 9.6);
  if (cap > 0) {
    ctx.save(); ctx.globalAlpha = cap * 0.8; ctx.font = `15px ${MONO}`; ctx.fillStyle = C.muted; ctx.letterSpacing = "3px"; ctx.textAlign = "center";
    ctx.fillText("METALIO E-INK4-PLUS · READ PICO", HX, 1010); ctx.restore();
  }
}

/* ---- 功能组 / Feature groups ---- */
// 每组：左边标题，右边一排设备轮换真实界面；kinds 给每台用哪块板。/ Each group: the heading on the left and a row of
// devices cycling real pages on the right; kinds picks the board for each.
const GROUPS = {
  reading: { num: "01 — READING", title: "Your books,\nyour shelf.", zh: "TXT · EPUB · MOBI · AZW3\n首页看时钟、继续阅读和阅读统计，\n书架、目录、字号随手调。",
    apps: [{ name: "阅读首页", screens: ["home/normal_100", "stats/year_100"] }, { name: "书库", screens: ["demo_book/shelf_100", "demo_book/shelf_grid_100"] },
      { name: "阅读", screens: ["demo_book/reader_100", "demo_book/toolbar_100"] }] },
  comics: { num: "02 — COMICS", title: "Comics, one\npage a screen.", zh: "本地 CBZ 漫画单独一个书架，\n按系列和话整理，\n记住每一话看到哪一页。",
    apps: [{ name: "我的漫画", screens: ["demo_comic/shelf_100", "demo_comic/ui7_100"] }, { name: "一屏一页", screens: ["demo_comic/reader_100", "demo_comic/ui8_100"] }] },
  sizes: { num: "03 — DISPLAY SIZE", title: "Bigger, all\nof it.", zh: "显示大小 100% · 130% · 145%\n字、图标和按钮一起放大，\n书页跟着重新排版分页。",
    kinds: ["pico", "pico", "pico"],
    apps: [{ name: "100%", screens: ["demo_book/shelf_100", "demo_book/reader_100"] }, { name: "130%", screens: ["demo_book/shelf_130", "demo_book/reader_130"] },
      { name: "145%", screens: ["demo_book/shelf_145", "demo_book/reader_145"] }] },
  books: { num: "04 — NO SERVER", title: "Books in,\nno cloud.", zh: "网上书源（OPDS）直接下载，\n手机扫码传书，插上 USB 当 U 盘。\n不要服务器，不要账号。",
    apps: [{ name: "网上书源", screens: ["opds/sources_100", "opds/feed_100", "opds/downloading_100"] }, { name: "扫码传书", screens: ["demo_transfer/ui14_100", "demo_transfer/home_100"] },
      { name: "USB 传书", screens: ["demo_usb/ui18_100", "demo_usb/running_100"] }] },
  langs: { num: "05 — 3 LANGUAGES · 2 BOARDS", title: "One firmware,\nthree languages.", zh: "中文、English、한국어 一个固件；\n小纸 Pico 和 Metalio E-Ink4-Plus\n同一块屏、同一套界面。",
    apps: [{ name: "中文", screens: ["home/normal_100", "demo_book/shelf_100"] }, { name: "English", screens: ["en/home/normal_100", "en/demo_book/shelf_100"] },
      { name: "한국어", screens: ["ko/home/normal_100", "ko/demo_book/shelf_100"] }] },
};
// d 是这一组的秒数：第二、三屏在 40%、70% 处换上。/ d is the group's length in seconds: the second and third
// screens swap in at 40% and 70%.
function sceneGroup(g, d) {
  const n = g.apps.length, kinds = g.kinds || ["metalio", "pico", "metalio"];
  return (ctx, lt) => {
    const lines = g.title.split("\n").length;
    heading(ctx, lt, { x: 120, y: lines > 1 ? 250 : 300, num: g.num, title: g.title, size: 84, zh: g.zh });
    g.apps.forEach((app, i) => {
      const kind = kinds[i], D = kind === "pico" ? PICO : MET;
      const o = { kind, x: 1300 + (i - (n - 1) / 2) * 370, y: 500, scale: 0.84, a: [-3, 2, -2][i] };
      const e = out(seg(lt, 0.5 + i * 0.25, 1.4 + i * 0.25));
      const list = app.screens.map((img, k) => ({ img, at: k === 0 ? 0 : d * (k === 1 ? 0.4 : 0.7) + i * 0.3 }));
      device(ctx, lt, { ...o, y: o.y + 70 * (1 - e) + Math.sin((lt + i) * 1.2) * 3, alpha: e, screen: { unfold: seg(lt, 1.2 + i * 0.25, 2.0 + i * 0.25), ...pages(lt, list) } });
      tag(ctx, app.name, o.x, o.y + D.h * o.scale / 2 + 52, seg(lt, 1.8 + i * 0.25, 2.3 + i * 0.25), { bg: C.white, fg: C.ink });
    });
    if (g.extra) g.extra(ctx, lt);
  };
}
// 传书那组：一架纸飞机飞进中间那台，屏幕跟着换成“正在接收”。/ The transfer group: a paper plane flies into the
// middle device just as its screen turns to receiving.
GROUPS.books.extra = (ctx, lt) => flyPlane(ctx, [[1980, 120], [1700, -40], [1420, 60], [1290, 330]], seg(lt, 2.4, 4.0), 1.1, 0.35);

/* ---- 结尾 / Ending (6 s) ---- */
function sceneEnd(ctx, lt) {
  halo(ctx, W / 2, 450, 300, seg(lt, 0.1, 1.2), lt * 0.02);
  ctx.save(); ctx.letterSpacing = "-8px";
  const font = `500 150px ${SERIF}`;
  ctx.font = font;
  const a = ctx.measureText("Treader ").width, b = ctx.measureText("2.0").width, x0 = W / 2 - (a + b) / 2;
  strip(ctx, "Treader ", x0, 520, font, C.ink, seg(lt, 0.6, 1.5));
  strip(ctx, "2.0", x0 + a, 520, font, C.blueDeep, seg(lt, 1.0, 1.9));
  ctx.restore();
  ctx.save(); ctx.letterSpacing = "-1px";
  strip(ctx, "A quiet reader, all offline.", W / 2, 604, `italic 46px ${SERIF}`, C.copy, seg(lt, 1.5, 2.3), "center");
  ctx.restore();
  const c = seg(lt, 2.2, 3.0);
  if (c > 0) {
    ctx.save(); ctx.globalAlpha = c; ctx.font = `28px ${SANS}`; ctx.fillStyle = C.copy; ctx.textAlign = "center";
    ctx.fillText("固件、网页刷机和源码都在 GitHub 上，Apache-2.0", W / 2, 690); ctx.restore();
  }
  eyebrow(ctx, "GITHUB.COM/BIDABRAIN/TREADER-EINK", W / 2, 790, seg(lt, 2.6, 3.5), "center");
  const f = seg(lt, 5.0, 6.0);
  if (f > 0) { ctx.fillStyle = `rgba(238,240,244,${f})`; ctx.fillRect(0, 0, W, H); }
}

/* ---- 时间线 / Timeline ---- */
const SCENES = [
  { at: 0, draw: sceneOpening },
  { at: 11, draw: sceneGroup(GROUPS.reading, 11) },
  { at: 22, draw: sceneGroup(GROUPS.comics, 8) },
  { at: 30, draw: sceneGroup(GROUPS.sizes, 8) },
  { at: 38, draw: sceneGroup(GROUPS.books, 10) },
  { at: 48, draw: sceneGroup(GROUPS.langs, 6) },
  { at: 54, draw: sceneEnd },
];
const DUR = 60;
const CUTS = SCENES.slice(1).map((s) => s.at);

function drawFilm(ctx, t) {
  ground(ctx);
  let i = SCENES.length - 1;
  while (i > 0 && t < SCENES[i].at) i--;
  SCENES[i].draw(ctx, t - SCENES[i].at);
  CUTS.forEach((c, k) => { if (t > c - 0.5 && t < c + 0.5) wipe(ctx, t - (c - 0.5), k % 2 ? -1 : 1); });
}

const IMAGES = ["demo_book/reader_100", "demo_comic/reader_100", "home/normal_100", "demo_book/shelf_100",
  ...Object.values(GROUPS).flatMap((g) => g.apps.flatMap((a) => a.screens))];
startPlayer({ dur: DUR, fade: 3, draw: drawFilm, images: IMAGES });
