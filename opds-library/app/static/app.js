// SPDX-FileCopyrightText: 2026 Treader contributors
// SPDX-License-Identifier: Apache-2.0
//
// 中文：面板共用的小脚本：删除前确认、选了封面就提交、点一下复制地址、顶栏的任务提示点。
// English: Small shared panel script: confirm before deleting, submit when a cover is picked, click to copy the
// address, and the job dot in the top bar.
(function () {
  const csrf = document.body.dataset.csrf || "";
  window.CSRF = csrf;

  document.querySelectorAll("form[data-confirm]").forEach((f) =>
    f.addEventListener("submit", (e) => { if (!confirm(f.dataset.confirm)) e.preventDefault(); }));
  document.querySelectorAll("input[data-autosubmit]").forEach((i) =>
    i.addEventListener("change", () => i.files.length && i.form.submit()));
  document.querySelectorAll("code.copy").forEach((c) => c.addEventListener("click", () => {
    navigator.clipboard && navigator.clipboard.writeText(c.textContent.trim());
    c.style.background = "var(--blue)";
    setTimeout(() => (c.style.background = ""), 600);
  }));

  // 有任务在跑时，顶栏“上传”旁边亮一个点。/ A dot next to "Upload" while jobs are running.
  const dot = document.getElementById("job-dot");
  if (dot && !document.getElementById("jobs")) {
    fetch("/api/jobs").then((r) => r.ok ? r.json() : null).then((d) => {
      if (d && d.jobs.some((j) => ["queued", "running", "action"].includes(j.status))) dot.hidden = false;
    }).catch(() => {});
  }
})();
