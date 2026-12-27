// SPDX-FileCopyrightText: 2026 Treader contributors
// SPDX-License-Identifier: Apache-2.0
// 中文：OPDS 书库宣传片的面板截图。面板要先在本机以桌面模式跑着（令牌 PROMO_TOKEN，默认 promo），用本机 Edge/Chrome
// 无头打开各页，按 1440×900 截下来写到 build/promo-opds/shots/。不装任何依赖（Node 22+ 自带 WebSocket）。
// English: Panel screenshots for the OPDS library promo. The panel must already be running here in desktop mode
// (token PROMO_TOKEN, promo by default); headless Edge/Chrome opens each page and captures it at 1440×900 into
// build/promo-opds/shots/. No dependencies (Node 22+ has WebSocket built in).
//
//   node tools/promo/opds_shots.mjs [http://127.0.0.1:8080]
import { writeFile, mkdir } from "node:fs/promises";
import { existsSync } from "node:fs";
import { spawn } from "node:child_process";
import { join, resolve } from "node:path";
import { tmpdir } from "node:os";

const ROOT = resolve(new URL("../..", import.meta.url).pathname.replace(/^\/([A-Za-z]:)/, "$1"));
const BASE = process.argv[2] || "http://127.0.0.1:8080";
const OUT = join(ROOT, "build/promo-opds/shots");
const EXTRA = join(ROOT, "build/promo-opds/extra");
// 一步一张截图：go 打开地址，files 往文件框放文件（[选择器, [文件…]]），js 在页面里跑（可以是点按钮、填字），
// wait 等多久（毫秒）或等到任务都做完（"jobs"），at 截图前滚到哪个元素，rects 记下哪些元素的位置（截图坐标，
// 写进 rects.json 给鼠标动画用）。顺序就是片里的操作顺序：上传、换封面、改元数据、开机启动都是真做的，书库会变。
// One screenshot per step: go opens an address, files puts files into a file input ([selector, [files…]]), js runs in
// the page (clicking, typing), wait waits (ms) or until every job is done ("jobs"), at scrolls to an element first,
// rects records element positions (screenshot coordinates, into rects.json for the cursor). The order is the order of
// the film; the upload, cover change, metadata edits and startup option really happen and change the library.
const R = { url: ".lanbar-url", nav_books: "nav a[href^='/?'], nav a[href='/']", nav_upload: "nav a[href='/upload']",
  nav_settings: "nav a[href='/settings']" };
const setv = (sel, v) => `(() => { const e = document.querySelector(${JSON.stringify(sel)}); e.focus(); e.value = ${JSON.stringify(v)}; e.dispatchEvent(new Event('input', {bubbles: true})); })()`;
const STEPS = [
  { name: "books", go: "/?kind=book", rects: { ...R, tab_comics: "a[href*='kind=comic']" } },
  { name: "comics", go: "/?kind=comic", rects: { ...R, sea: "a[href*='series?name=%E6%B5%B7']" } },
  { name: "series", go: "/series?name=" + encodeURIComponent("海边的少年"), rects: R },
  { name: "upload", go: "/upload", rects: { ...R, pick: "label:has(#pick-files)", start: "#start", kindle: "label:has(#opt-kindle-comic)" } },
  { name: "upload_picked", files: ["#pick-files", ["儒林外史.epub", "The Time Machine.epub", "猫咪侦探社 第4话.cbz"]], wait: 800,
    rects: { start: "#start", queue: "#queue" } },
  { name: "upload_running", js: "document.querySelector('#start').click()", wait: 700, at: "#jobs", rects: { jobs: "#jobs" } },
  { name: "upload_done", wait: "jobs", at: "#jobs", rects: { jobs: "#jobs" } },
  { name: "books_new", go: "/?kind=book", rects: R },
  { name: "item", go: "/item/10", rects: { ...R, cover: "label.file", title: "input[name=title]", author: "input[name=author]",
    series: "input[name=series]", number: "input[name=number]", desc: "textarea[name=description]", save: "form.stack button.primary" } },
  { name: "item_cover", files: ["input[name=cover]", ["cover/红楼梦-新封面.jpg"]], wait: 2500,
    rects: { img: ".item-side img, .item img, img.cover", series: "input[name=series]", number: "input[name=number]", save: "form.stack button.primary" } },
  { name: "item_series", js: setv("input[name=series]", "中国古典四大名著") + ";" + setv("input[name=number]", "4"), wait: 300,
    rects: { series: "input[name=series]", number: "input[name=number]", save: "form.stack button.primary" } },
  { name: "item_saved", js: "document.querySelector('form.stack button.primary').click()", wait: 2500, rects: { series: "input[name=series]" } },
  { name: "books_cover", go: "/?kind=book", rects: R },
  { name: "comic_item", go: "/item/29", rects: { title: "input[name=title]", series: "input[name=series]", number: "input[name=number]",
    desc: "textarea[name=description]", save: "form.stack button.primary" } },
  { name: "comic_item_typed", js: setv("input[name=title]", "雪国列车员 第1话 出发") + ";" + setv("textarea[name=description]", "北方小站来了新列车员，第一天就遇上大雪。"),
    wait: 300, rects: { title: "input[name=title]", desc: "textarea[name=description]", save: "form.stack button.primary" } },
  { name: "comic_item_saved", js: "document.querySelector('form.stack button.primary').click()", wait: 2500, rects: { title: "input[name=title]" } },
  { name: "settings_app", go: "/settings", at: "#app", rects: { auto: "#app input[name=autostart]", hidden: "#app input[name=start_hidden]", save: "#app button" } },
  { name: "settings_checked", js: "document.querySelector('#app input[name=autostart]').checked = true; document.querySelector('#app input[name=start_hidden]').checked = true",
    wait: 300, at: "#app", rects: { auto: "#app input[name=autostart]", hidden: "#app input[name=start_hidden]", save: "#app button" } },
  { name: "settings_saved", js: "document.querySelector('#app button').click()", wait: 2000, at: "#app", rects: { save: "#app button" } },
];

const exe = ["C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe", "C:/Program Files/Microsoft/Edge/Application/msedge.exe",
  "C:/Program Files/Google/Chrome/Application/chrome.exe", "/usr/bin/google-chrome", "/usr/bin/chromium"].find(existsSync);
if (!exe) throw new Error("no Edge or Chrome found");
await mkdir(OUT, { recursive: true });
const br = spawn(exe, ["--headless=new", "--remote-debugging-port=9334", `--user-data-dir=${join(tmpdir(), "treader-promo-shots")}`,
  "--hide-scrollbars", "--force-device-scale-factor=1", "--lang=zh-CN", "about:blank"], { stdio: "ignore" });
let target;
for (let i = 0; i < 60 && !target; i++) {
  await new Promise((r) => setTimeout(r, 250));
  try { target = (await (await fetch("http://127.0.0.1:9334/json")).json()).find((x) => x.type === "page"); } catch {}
}
if (!target) throw new Error("browser did not start");
const ws = new WebSocket(target.webSocketDebuggerUrl);
await new Promise((ok, bad) => { ws.onopen = ok; ws.onerror = bad; });
let id = 0; const wait = new Map(), events = [];
ws.onmessage = (m) => { const d = JSON.parse(m.data); if (d.id && wait.has(d.id)) { wait.get(d.id)(d); wait.delete(d.id); } else events.push(d.method); };
const send = (method, params = {}) => new Promise((ok) => { const i = ++id; wait.set(i, ok); ws.send(JSON.stringify({ id: i, method, params })); });
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
async function go(url) {
  await send("Page.navigate", { url });
  for (let i = 0; i < 40; i++) {
    await sleep(150);
    const r = await send("Runtime.evaluate", { expression: "document.readyState + '|' + [...document.images].every(i => i.complete)", returnByValue: true });
    if (r.result?.result?.value === "complete|true") break;
  }
  await sleep(400);
}
await send("Page.enable");
await send("Emulation.setDeviceMetricsOverride", { width: 1440, height: 900, deviceScaleFactor: 1, mobile: false });
await go(`${BASE}/desktop/login?token=${process.env.PROMO_TOKEN || "promo"}`);
await send("DOM.enable");
const rects = {};
const evalv = async (expression) => (await send("Runtime.evaluate", { expression, returnByValue: true, awaitPromise: true })).result?.result?.value;
for (const st of STEPS) {
  if (st.go) await go(BASE + st.go);
  if (st.files) {
    const doc = await send("DOM.getDocument", {});
    const q = await send("DOM.querySelector", { nodeId: doc.result.root.nodeId, selector: st.files[0] });
    // 选了文件自己提交的表单会换页，靠下面的 wait 等它载完。/ Forms that submit on pick load a new page; the wait
    // below covers it.
    await send("DOM.setFileInputFiles", { nodeId: q.result.nodeId, files: st.files[1].map((f) => join(EXTRA, f)) });
  }
  if (st.js) await evalv(st.js);
  if (st.wait === "jobs") {
    for (let i = 0; i < 300; i++) {
      const left = await evalv("fetch('/api/jobs').then(r => r.json()).then(j => j.jobs.filter(x => x.status === 'queued' || x.status === 'running').length)");
      if (left === 0) break;
      await sleep(1000);
    }
    await sleep(2500);
  } else if (st.wait) await sleep(st.wait);
  for (let i = 0; i < 20; i++) {
    if ((await evalv("document.readyState + '|' + [...document.images].every(i => i.complete)")) === "complete|true") break;
    await sleep(150);
  }
  if (st.at) {
    await evalv(`(() => { const e = document.querySelector(${JSON.stringify(st.at)}); if (e) { e.scrollIntoView({block: "start"}); scrollBy(0, -140); } })()`);
    await sleep(300);
  } else await evalv("scrollTo(0, 0)");
  const r = await send("Page.captureScreenshot", { format: "png" });
  await writeFile(join(OUT, `${st.name}.png`), Buffer.from(r.result.data, "base64"));
  rects[st.name] = await evalv(`(() => { const o = {}; for (const [k, s] of Object.entries(${JSON.stringify(st.rects || {})})) {
    const e = document.querySelector(s); if (e) { const b = e.getBoundingClientRect(); o[k] = [Math.round(b.x), Math.round(b.y), Math.round(b.width), Math.round(b.height)]; } }
    return o; })()`);
  console.log("shot", st.name, JSON.stringify(rects[st.name]));
}
await writeFile(join(OUT, "rects.json"), JSON.stringify(rects, null, 1));
ws.close(); br.kill();
