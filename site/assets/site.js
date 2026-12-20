// SPDX-FileCopyrightText: 2026 Treader contributors
// SPDX-License-Identifier: Apache-2.0
// 网站共用的小脚本：窄屏菜单、滚动渐入、画廊左右翻、旧链接 #flash / #download 转到刷机页。
// Shared site script: the narrow-screen menu, reveal on scroll, gallery paging, and sending the old #flash /
// #download links to the flasher page.

// 刷机以前在首页的 #flash、#download，旧链接转到刷机页。/ Flashing used to live at #flash and #download on the
// home page; old links go to the flasher page.
if (/^#(flash|download)$/.test(location.hash) && document.body.dataset.page === "intro") {
  location.replace("flash.html" + (location.hash === "#flash" ? "#flasher" : location.hash));
}

const nav = document.querySelector(".nav");
const menu = document.querySelector(".menu-btn");
if (nav && menu) menu.addEventListener("click", () => nav.classList.toggle("open"));

const io = new IntersectionObserver((es) => es.forEach((e) => {
  if (e.isIntersecting) { e.target.classList.add("visible"); io.unobserve(e.target); }
}), { threshold: 0.1 });
document.querySelectorAll(".reveal").forEach((el) => io.observe(el));

// 画廊：按钮一次翻一屏能看到的卡片，到头了按钮变灰。/ Gallery: each button moves by the cards in view and greys out
// at either end.
const gal = document.querySelector(".gallery");
if (gal) {
  const prev = document.querySelector(".g-prev"), next = document.querySelector(".g-next");
  const step = () => {
    const card = gal.querySelector(".card-g");
    const w = card ? card.getBoundingClientRect().width + 22 : 300;
    return Math.max(w, Math.floor(gal.clientWidth / w) * w - w);
  };
  const sync = () => {
    prev.disabled = gal.scrollLeft < 8;
    next.disabled = gal.scrollLeft + gal.clientWidth > gal.scrollWidth - 8;
  };
  prev.addEventListener("click", () => gal.scrollBy({ left: -step(), behavior: "smooth" }));
  next.addEventListener("click", () => gal.scrollBy({ left: step(), behavior: "smooth" }));
  gal.addEventListener("scroll", sync, { passive: true });
  addEventListener("resize", sync);
  sync();
}

// 点阵竖字：data-dots 里的英文按 5×7 点阵画成竖排的圆点 SVG（从上往下读），像墨水屏的像素。
// Dot-matrix rails: the English text in data-dots becomes a vertical SVG of round dots on a 5x7 grid (reading top to
// bottom), like e-ink pixels.
const GLYPHS = {
  A: "0e1111111f1111", B: "1e11111e11111e", C: "0e11101010110e", D: "1c12111111121c", E: "1f10101e10101f",
  F: "1f10101e101010", G: "0e11101711110f", H: "1111111f111111", I: "0e04040404040e", J: "0702020202120c",
  K: "11121418141211", L: "1010101010101f", M: "111b1515111111", N: "11111915131111", O: "0e11111111110e",
  P: "1e11111e101010", Q: "0e11111115120d", R: "1e11111e141211", S: "0f10100e01011e", T: "1f040404040404",
  U: "1111111111110e", V: "11111111110a04", W: "1111111515150a", X: "11110a040a1111", Y: "1111110a040404",
  Z: "1f01020408101f", 0: "0e11131519110e", 1: "040c040404040e", 2: "0e11010204081f", 3: "1f02040201110e",
  4: "02060a121f0202", 5: "1f101e0101110e", 6: "0608101e11110e", 7: "1f010204080808", 8: "0e11110e11110e",
  9: "0e11110f01020c", ".": "00000000000c0c", "%": "18190204081303", "(": "02040808080402", ")": "08040202020408",
  "-": "0000001f000000",
};
function rows(ch) {
  const g = GLYPHS[ch];
  if (!g) return null;
  return Array.from({ length: 7 }, (_, i) => parseInt(g.slice(i * 2, i * 2 + 2), 16));
}
// 带 data-dots-h 的横着排，从左往右读。/ With data-dots-h the text runs sideways, left to right.
document.querySelectorAll("[data-dots]").forEach((el) => {
  const flat = "dotsH" in el.dataset;
  const dots = [];
  let y = 0;
  for (const ch of el.dataset.dots.toUpperCase()) {
    const r = rows(ch);
    if (!r) { y += 3; continue; }
    // 字横着排时第 col 列、第 row 行；顺时针转 90° 后 x = 6 - row，y = 列。/ Column col and row row when the text runs
    // sideways; turned 90° clockwise, x = 6 - row and y = column.
    for (let col = 0; col < 5; col++) for (let row = 0; row < 7; row++) {
      if (!(r[row] & (16 >> col))) continue;
      dots.push(flat ? `<circle cx="${y + col + .5}" cy="${row + .5}" r=".4"/>` : `<circle cx="${6 - row + .5}" cy="${y + col + .5}" r=".4"/>`);
    }
    y += 6;
  }
  const len = Math.max(1, y - 1);
  el.innerHTML = `<svg viewBox="${flat ? `0 0 ${len} 7` : `0 0 7 ${len}`}" fill="currentColor" aria-hidden="true">${dots.join("")}</svg>`;
});

/* ---- 折纸开场 / Paper-fold opening ----
   中文：首屏的画布动画：一圈蓝色折纸光圈展开，一张白纸落下、压出折痕、一分为二，两半各翻过来变成 Metalio E-Ink4-Plus
   和小纸 Pico，屏幕上的界面像墨水屏整刷那样（先黑、再白、再出新页）轮换。图片用 data-hero 给的设备图；不想要动效的
   系统直接停在最后一帧。
   English: the hero's canvas animation: a blue paper halo unfolds, a white sheet drops, creases and splits in two, and
   each half flips into the Metalio E-Ink4-Plus and the Read Pico, whose screens then change like an e-ink full refresh
   (black, white, new page). Pictures are the device images listed in data-hero; with reduced motion it rests on the
   last frame. */
(() => {
  const cv = document.querySelector("canvas.hero-fold");
  if (!cv) return;
  const clamp = (x) => Math.min(1, Math.max(0, x));
  const seg = (t, a, b) => clamp((t - a) / (b - a));
  const out = (p) => 1 - Math.pow(1 - p, 3);
  const inOut = (p) => (p < 0.5 ? 4 * p * p * p : 1 - Math.pow(-2 * p + 2, 3) / 2);
  const back = (p) => 1 + 2.5 * Math.pow(p - 1, 3) + 1.5 * Math.pow(p - 1, 2);
  const lerp = (a, b, p) => a + (b - a) * p;
  const SW = 1200, SH = 900;
  // 设备图里屏幕的位置（和 compose_site.py 的外框一致）。/ Where the screen sits in each device image (matches the
  // frames in compose_site.py).
  const KIND = {
    pico: { w: 640, h: 1124, scr: [24, 24, 592, 1052] },
    metalio: { w: 640, h: 1148, scr: [43, 43, 541, 962] },
  };
  const S = 0.56;
  const DEV = [
    { kind: "metalio", x: 425, y: 478, a: -5, list: cv.dataset.left.split(","), from: -1 },
    { kind: "pico", x: 785, y: 462, a: 6, list: cv.dataset.right.split(","), from: 1 },
  ];
  const base = cv.dataset.base;
  const imgs = {};
  const load = (n) => imgs[n] || (imgs[n] = Object.assign(new Image(), { src: `${base}${n}.webp` }));
  DEV.forEach((d) => d.list.forEach(load));
  const ctx = cv.getContext("2d");
  function size() {
    const r = Math.min(2, window.devicePixelRatio || 1);
    cv.width = cv.clientWidth * r; cv.height = cv.clientWidth * r * SH / SW;
  }
  function rr(x, y, w, h, r) { ctx.beginPath(); ctx.roundRect(x, y, w, h, r); }
  function halo(p) {
    if (p <= 0) return;
    const r = 330 * back(p), n = 16;
    ctx.save(); ctx.translate(600, 470); ctx.rotate((1 - out(p)) * -0.7);
    for (let i = 0; i < n; i++) {
      ctx.beginPath(); ctx.moveTo(0, 0); ctx.arc(0, 0, r, (i / n) * Math.PI * 2, ((i + 1) / n) * Math.PI * 2); ctx.closePath();
      ctx.fillStyle = i % 2 ? "#d3deef" : "#c4d4ec"; ctx.fill();
    }
    ctx.restore();
  }
  // 一张纸或一台设备：sx 是翻面（负数是背面），show 是设备图的淡入。/ A sheet or a device: sx flips it (negative is
  // the back) and show fades the device picture in.
  function piece(o) {
    ctx.save(); ctx.translate(o.x, o.y); ctx.rotate(o.a * Math.PI / 180);
    ctx.shadowColor = "rgba(28,42,68,.22)"; ctx.shadowBlur = 30 + o.lift * 40; ctx.shadowOffsetY = 16 + o.lift * 24;
    ctx.save(); ctx.scale(Math.max(Math.abs(o.sx), 0.002), 1);
    rr(-o.w / 2, -o.h / 2, o.w, o.h, o.r);
    ctx.fillStyle = o.sx >= 0 ? "#fbfcfe" : "#c4d4ec"; ctx.fill();
    ctx.shadowColor = "transparent";
    const edge = 1 - Math.abs(o.sx);
    if (edge > 0) { ctx.fillStyle = `rgba(20,24,32,${0.25 * edge})`; ctx.fill(); }
    ctx.restore();
    if (o.show > 0 && o.img && o.img.complete && o.img.naturalWidth) {
      ctx.globalAlpha = o.show; ctx.shadowColor = "transparent";
      ctx.drawImage(o.img, -o.w / 2, -o.h / 2, o.w, o.h);
      if (o.flash) {
        const k = KIND[o.kind], f = o.w / k.w, [sx, sy, sw, sh] = k.scr;
        ctx.globalAlpha = o.show * o.flash.a; ctx.fillStyle = o.flash.c;
        ctx.fillRect(-o.w / 2 + sx * f, -o.h / 2 + sy * f, sw * f, sh * f);
      }
    }
    ctx.restore();
  }
  const SHEET = { w: 620, h: 600, x: 600, y: 480 };
  const STEP = 3.2;
  function frame(t) {
    ctx.setTransform(cv.width / SW, 0, 0, cv.width / SW, 0, 0);
    ctx.clearRect(0, 0, SW, SH);
    halo(seg(t, 0.1, 1.3));
    const land = out(seg(t, 0.5, 1.5)), crease = seg(t, 1.5, 2.1), split = inOut(seg(t, 2.1, 2.7));
    const flip = inOut(seg(t, 2.7, 3.7)), morph = inOut(seg(t, 3.6, 5.2)), show = seg(t, 4.8, 5.4);
    const float = t > 5.2 ? Math.sin((t - 5.2) * Math.PI * 2 / 6) : 0;
    if (land <= 0) return;
    ctx.save(); ctx.globalAlpha = clamp(land * 2);
    const yOff = (1 - land) * -90, rot = (1 - land) * -5;
    if (split <= 0) {
      piece({ x: SHEET.x, y: SHEET.y + yOff, w: SHEET.w, h: SHEET.h, a: rot, r: 3, sx: 1, lift: 0.4 * (1 - land), show: 0 });
      if (crease > 0) {
        ctx.save(); ctx.translate(SHEET.x, SHEET.y + yOff); ctx.setLineDash([10, 9]); ctx.lineWidth = 2; ctx.strokeStyle = "rgba(58,95,156,.75)";
        ctx.beginPath(); ctx.moveTo(0, -SHEET.h / 2 + 16); ctx.lineTo(0, -SHEET.h / 2 + 16 + (SHEET.h - 32) * out(crease)); ctx.stroke(); ctx.restore();
      }
    } else {
      DEV.forEach((d, i) => {
        const k = KIND[d.kind], half = SHEET.w / 2;
        // 屏幕轮换：每 STEP 秒一页，换页前先黑后白。/ Screens change every STEP seconds, black then white first.
        const lt = Math.max(0, t - 6.4 - i * STEP / 2), n = Math.floor(lt / STEP), ph = lt - n * STEP;
        let idx = n % d.list.length, flash = null;
        if (t > 6.4 && ph > STEP - 0.5) {
          const q = (ph - (STEP - 0.5)) / 0.5;
          flash = q < 0.45 ? { c: "#000", a: q / 0.45 } : { c: "#fff", a: 1 - Math.max(0, (q - 0.75) / 0.25) };
          if (q > 0.75) idx = (n + 1) % d.list.length;
        }
        piece({
          kind: d.kind, img: imgs[d.list[idx]], flash, show,
          x: lerp(SHEET.x + d.from * (half / 2 + split * 26), d.x, morph), y: lerp(SHEET.y + yOff, d.y, morph) + d.from * float * 5,
          w: lerp(half, k.w * S, morph), h: lerp(SHEET.h, k.h * S, morph), a: lerp(rot, d.a, morph), r: lerp(3, 26, morph),
          sx: Math.cos(Math.PI * flip), lift: Math.sin(Math.PI * flip) * 0.8,
        });
      });
    }
    ctx.restore();
  }
  size();
  window.addEventListener("resize", size);
  const still = window.matchMedia("(prefers-reduced-motion: reduce)").matches;
  let t0 = null;
  function tick(now) {
    if (t0 === null) t0 = now;
    frame(still ? 5.6 : (now - t0) / 1000);
    requestAnimationFrame(tick);
  }
  // 图片到了再开演，免得翻过来是空的。/ Start once the pictures arrive, so nothing flips over to a blank.
  Promise.all(Object.values(imgs).map((im) => im.decode().catch(() => {}))).then(() => requestAnimationFrame(tick));
})();

// 宣传片：视频文件在了就换成播放器，不在就留着占位。/ The film: show the player when the file is there, otherwise
// keep the placeholder.
document.querySelectorAll(".film video").forEach((v) => {
  const src = v.querySelector("source[type='video/mp4']");
  fetch(src.src, { method: "HEAD" }).then((r) => {
    if (!r.ok) return;
    v.hidden = false;
    v.parentElement.querySelector(".film-wait").remove();
  }).catch(() => {});
});
