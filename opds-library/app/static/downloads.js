// SPDX-FileCopyrightText: 2026 Treader contributors
// SPDX-License-Identifier: Apache-2.0
//
// 中文：下载队列页：轮询 /api/sources/downloads 显示进度；取消（排着的和正在下的）、全部取消、重试、删除、清除已完成、
// 立即检查订阅。
// English: The download queue page: polls /api/sources/downloads for progress; cancel (queued and running), cancel
// all, retry, delete, clear finished and check subscriptions now.
(function () {
  const el = document.getElementById("dl");
  const pills = { queued: "", running: "run", done: "ok", failed: "bad" };

  async function post(url) {
    const r = await fetch(url, { method: "POST", headers: { "X-CSRF": CSRF } });
    if (!r.ok) alert(r.status + " " + (await r.text()));
    return r.ok;
  }

  function render(list) {
    if (!list.length) { el.innerHTML = `<tr><td class="muted">${T.none}</td></tr>`; return; }
    el.innerHTML = "";
    for (const d of list) {
      const tr = document.createElement("tr");
      tr.innerHTML = `<td class="kind"></td><td class="name"></td><td><span class="pill ${pills[d.status] || ""}"></span></td><td class="acts"></td>`;
      tr.querySelector(".kind").textContent = d.source;
      const name = tr.querySelector(".name");
      name.textContent = d.name;
      for (const text of [d.sub, d.message]) {
        if (!text) continue;
        const m = document.createElement("div"); m.className = "hint"; m.textContent = text; name.appendChild(m);
      }
      let label = T[d.status] || d.status;
      if (d.status === "running") label += " " + Math.round(d.progress) + "%";
      tr.querySelector(".pill").textContent = label;
      const acts = tr.querySelector(".acts");
      const button = (text, fn) => { const b = document.createElement("button"); b.className = "btn small"; b.textContent = text; b.onclick = fn; acts.appendChild(b); };
      if (d.status === "done" && d.item) {
        const a = document.createElement("a"); a.className = "btn small"; a.textContent = T.open; a.href = "/item/" + d.item; acts.appendChild(a);
      }
      if (d.status === "failed") button(T.retry, async () => { await post(`/api/sources/downloads/${d.id}/retry`); poll(); });
      if (d.status === "queued" || d.status === "running") {
        button(T.cancel, async (e) => {
          e.target.disabled = true;
          if (await post(`/api/sources/downloads/${d.id}/cancel`)) { if (d.status === "running") e.target.textContent = T.cancelling; }
          poll();
        });
      } else {
        button(T.remove, async () => { await post(`/api/sources/downloads/${d.id}/delete`); poll(); });
      }
      el.appendChild(tr);
    }
  }

  let timer = null;
  async function poll() {
    clearTimeout(timer);
    try {
      const r = await fetch("/api/sources/downloads");
      if (r.status === 401) { location.href = "/login?next=/sources/downloads"; return; }
      const d = await r.json();
      render(d.downloads);
      const live = d.downloads.some((x) => x.status === "queued" || x.status === "running");
      cancelAll.hidden = !live;
      timer = setTimeout(poll, live ? 2000 : 10000);
    } catch (e) { timer = setTimeout(poll, 5000); }
  }
  const cancelAll = document.getElementById("cancel-dl");
  cancelAll.addEventListener("click", async () => {
    if (confirm(T.cancelAllAsk)) { await post("/api/sources/downloads/cancel-all"); poll(); }
  });
  document.getElementById("clear-dl").addEventListener("click", async () => { await post("/api/sources/downloads/clear"); poll(); });
  const check = document.getElementById("check-subs");
  if (check) check.addEventListener("click", async () => {
    if (await post("/api/sources/downloads/check")) { check.disabled = true; check.textContent = T.checking; setTimeout(poll, 4000); }
  });
  poll();
})();
