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

// 首屏短片播一遍；系统要求减少动效、或者浏览器不让自动播放时，直接停在最后一帧（poster 就是最后一帧）。
// The hero clip plays once; with reduced motion, or when the browser refuses autoplay, it rests on the last frame
// (the poster is that frame).
{
  const hv = document.querySelector(".hero-film");
  if (hv) {
    const toEnd = () => {
      const go = () => { hv.currentTime = Math.max(0, hv.duration - 0.05); };
      hv.readyState >= 1 ? go() : hv.addEventListener("loadedmetadata", go, { once: true });
    };
    if (matchMedia("(prefers-reduced-motion: reduce)").matches) { hv.pause(); toEnd(); }
    else hv.play().catch(toEnd);
  }
}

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
