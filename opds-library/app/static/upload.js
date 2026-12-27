// SPDX-FileCopyrightText: 2026 Treader contributors
// SPDX-License-Identifier: Apache-2.0
//
// 中文：上传页：拖放或选择文件 / 文件夹（保留文件夹路径，图片文件夹按文件夹成话），每个文件按 32 MB 分块上传
// （Cloudflare 单个请求最多 100 MB），断了从已传的位置接着传；全部传完再按选项建任务，任务列表每 2 秒刷新。
// English: The upload page: drop or pick files and folders (folder paths kept, so an image folder becomes an
// episode), upload each file in 32 MB chunks (Cloudflare caps a request at 100 MB) resuming from what arrived, then
// create the jobs with the options; the job list refreshes every 2 s.
(function () {
  const T = window.T, CSRF = window.CSRF;
  const CHUNK = 32 * 1024 * 1024;
  const drop = document.getElementById("drop"), queueEl = document.getElementById("queue");
  const startBtn = document.getElementById("start"), status = document.getElementById("up-status");
  let files = [];   // [{file, path, li, bar}]
  let busy = false;

  function add(file, path) {
    path = path || file.webkitRelativePath || file.name;
    if (files.some((f) => f.path === path && f.file.size === file.size)) return;
    const li = document.createElement("li");
    li.innerHTML = '<span class="n"></span><span class="mono s"></span><span class="bar"><i></i></span>';
    li.querySelector(".n").textContent = path;
    li.querySelector(".s").textContent = size(file.size);
    queueEl.appendChild(li);
    files.push({ file, path, li, bar: li.querySelector(".bar i") });
    startBtn.disabled = busy || !files.length;
    status.textContent = T.files.replace("{n}", files.length);
  }

  function size(n) {
    const u = ["B", "KB", "MB", "GB"];
    let i = 0;
    while (n >= 1024 && i < 3) { n /= 1024; i++; }
    return (i ? n.toFixed(1) : n) + " " + u[i];
  }

  // 拖进来的文件夹要逐层读。/ Dropped folders are read level by level.
  function walk(entry, prefix) {
    return new Promise((resolve) => {
      if (entry.isFile) {
        entry.file((f) => { add(f, prefix + f.name); resolve(); }, () => resolve());
      } else if (entry.isDirectory) {
        const reader = entry.createReader();
        const all = [];
        const more = () => reader.readEntries((ents) => {
          if (!ents.length) {
            Promise.all(all.map((e) => walk(e, prefix + entry.name + "/"))).then(resolve);
          } else { all.push(...ents); more(); }
        }, () => resolve());
        more();
      } else resolve();
    });
  }

  drop.addEventListener("dragover", (e) => { e.preventDefault(); drop.classList.add("over"); });
  drop.addEventListener("dragleave", () => drop.classList.remove("over"));
  drop.addEventListener("drop", async (e) => {
    e.preventDefault();
    drop.classList.remove("over");
    const items = [...(e.dataTransfer.items || [])];
    const entries = items.map((i) => i.webkitGetAsEntry && i.webkitGetAsEntry()).filter(Boolean);
    if (entries.length) await Promise.all(entries.map((en) => walk(en, "")));
    else [...e.dataTransfer.files].forEach((f) => add(f));
  });
  document.getElementById("pick-files").addEventListener("change", (e) => { [...e.target.files].forEach((f) => add(f)); e.target.value = ""; });
  document.getElementById("pick-dir").addEventListener("change", (e) => { [...e.target.files].forEach((f) => add(f)); e.target.value = ""; });

  function uid() {
    const a = new Uint8Array(12);
    crypto.getRandomValues(a);
    return [...a].map((b) => b.toString(16).padStart(2, "0")).join("");
  }

  async function sendChunk(id, path, offset, blob) {
    const url = `/api/upload/${id}?path=${encodeURIComponent(path)}&offset=${offset}`;
    for (let attempt = 0; attempt < 4; attempt++) {
      try {
        const r = await fetch(url, { method: "POST", headers: { "X-CSRF": CSRF }, body: blob });
        if (r.ok) return (await r.json()).size;
        if (r.status === 409) return (await r.json()).size;   // 服务器已有的长度 / What the server has
        if (r.status < 500) throw new Error(r.status + " " + (await r.text()));
      } catch (err) {
        if (attempt === 3) throw err;
      }
      await new Promise((res) => setTimeout(res, 1500 * (attempt + 1)));
    }
  }

  startBtn.addEventListener("click", async () => {
    if (busy || !files.length) return;
    busy = true;
    startBtn.disabled = true;
    const id = uid();
    try {
      for (const f of files) {
        let off = 0;
        status.textContent = T.uploading + " " + f.path;
        if (f.file.size === 0) await sendChunk(id, f.path, 0, new Blob([]));
        while (off < f.file.size) {
          const got = await sendChunk(id, f.path, off, f.file.slice(off, off + CHUNK));
          off = got;
          f.bar.style.width = (100 * off / f.file.size).toFixed(1) + "%";
        }
        f.bar.style.width = "100%";
      }
      const r = await fetch(`/api/upload/${id}/done`, {
        method: "POST", headers: { "X-CSRF": CSRF, "Content-Type": "application/json" },
        body: JSON.stringify({
          txt_epub: document.getElementById("opt-txt-epub").checked,
          pdf_mode: document.getElementById("opt-pdf-comic").checked ? "comic" : "auto",
          kindle_comic: document.getElementById("opt-kindle-comic").checked,
          series: document.getElementById("opt-series").value.trim(),
        }),
      });
      if (!r.ok) throw new Error(r.status + " " + (await r.text()));
      const d = await r.json();
      status.textContent = T.uploaded + (d.skipped.length ? " · " + T.skipped + d.skipped.join(", ") : "");
      files = [];
      queueEl.innerHTML = "";
      poll();
    } catch (err) {
      status.textContent = T.upFailed + err.message;
    } finally {
      busy = false;
      startBtn.disabled = !files.length;
    }
  });

  // ---- 任务 / Jobs ----
  const jobsEl = document.getElementById("jobs");
  const pills = { queued: "", running: "run", done: "ok", failed: "bad", action: "warn" };

  async function act(id, what) {
    const r = await fetch(`/api/jobs/${id}/${what}`, { method: "POST", headers: { "X-CSRF": CSRF } });
    if (!r.ok) alert(r.status + " " + (await r.text()));
    poll();
  }

  function render(list) {
    if (!list.length) { jobsEl.innerHTML = `<tr><td class="muted">${T.none}</td></tr>`; return; }
    jobsEl.innerHTML = "";
    for (const j of list) {
      const tr = document.createElement("tr");
      let label = T[j.status] || j.status;
      if (j.status === "running") label += " " + Math.round(j.progress) + "%";
      const msg = j.status === "action" ? (T.why[j.message] || j.message) : (j.status === "failed" ? j.message : "");
      tr.innerHTML = `<td class="kind"></td><td class="name"></td><td><span class="pill ${pills[j.status] || ""}"></span></td><td class="acts"></td>`;
      tr.querySelector(".kind").textContent = T.kinds[j.kind] || j.kind;
      const name = tr.querySelector(".name");
      name.textContent = j.name;
      if (msg) { const m = document.createElement("div"); m.className = "hint"; m.textContent = msg; name.appendChild(m); }
      tr.querySelector(".pill").textContent = label;
      const acts = tr.querySelector(".acts");
      const button = (text, cls, fn) => { const b = document.createElement("button"); b.className = "btn small " + cls; b.textContent = text; b.onclick = fn; acts.appendChild(b); };
      if (j.status === "action" && (j.message === "textbook" || j.message === "no_calibre")) {
        button(T.asBook, "blue", () => act(j.id, "book"));
        if (j.message === "textbook") button(T.stillComic, "", () => act(j.id, "comic"));
      } else if (j.status === "action" && j.message === "scanned") {
        button(T.toComic, "blue", () => act(j.id, "comic"));
      }
      if (j.status === "failed") button(T.retry, "", () => act(j.id, "retry"));
      if (j.status === "done" && j.items.length) {
        const a = document.createElement("a"); a.className = "btn small"; a.textContent = T.open; a.href = "/item/" + j.items[0]; acts.appendChild(a);
      }
      if (j.status !== "running") button(T.remove, "", () => act(j.id, "delete"));
      jobsEl.appendChild(tr);
    }
  }

  let timer = null;
  async function poll() {
    clearTimeout(timer);
    try {
      const r = await fetch("/api/jobs");
      if (r.status === 401) { location.href = "/login?next=/upload"; return; }
      const d = await r.json();
      render(d.jobs);
      const live = d.jobs.some((j) => j.status === "queued" || j.status === "running");
      timer = setTimeout(poll, live ? 2000 : 8000);
    } catch (e) { timer = setTimeout(poll, 5000); }
  }
  document.getElementById("clear-jobs").addEventListener("click", async () => {
    await fetch("/api/jobs/clear", { method: "POST", headers: { "X-CSRF": CSRF } });
    poll();
  });
  poll();
})();
