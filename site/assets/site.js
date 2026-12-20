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
