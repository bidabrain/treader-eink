// SPDX-FileCopyrightText: 2026 Treader contributors
// SPDX-License-Identifier: Apache-2.0
// 刷机页（flash.html，三种语言共用）：最新构建的下载链接、更新记录、核对固件文件，再用 Espressif 的 esptool-js 经
// Web Serial 写进小纸 Pico。写入逻辑和以前首页上的刷机工具一样（已在真机上验证），只把文字挪进 STR 按语言取。
// The flasher page (flash.html, shared by all three languages): latest build links, the changelog, checking the
// firmware file, then writing it to Read Pico over Web Serial with Espressif's esptool-js. The write logic is the
// same as the flasher that used to sit on the home page (tested on devices); only the text moved into STR by language.
import { ESPLoader, Transport } from "https://cdn.jsdelivr.net/npm/esptool-js@0.7.0/bundle.js";

const LANG = (document.documentElement.lang || "zh").slice(0, 2);
const STR = {
  zh: {
    notImage: "不是 ESP32 固件镜像。",
    bootOnly: "这只是引导程序，请选下载的 treader-版本-full.bin（自己编译的用 build/treader-full.bin）。",
    noTable: "没找到分区表。请选合并好的 treader-版本-full.bin（自己编译的用 build/treader-full.bin）。",
    layout: "分区布局和 Treader 不一样，为安全起见不刷。",
    tooBig: "主程序比分区还大。",
    noApp: "0x10000 处不是有效的主程序。",
    file: "文件", type: "类型", version: "版本", project: "工程", built: "编译时间", chip: "芯片", hint: "提示",
    merged: "合并镜像（引导程序 + 分区表 + 主程序）", appOnly: "只有主程序（只能升级）",
    notS3: "⚠️ 镜像不是给 ESP32-S3 的", notPico: "⚠️ 工程名不是 Read_Pico，可能不是 Treader",
    fileOk: "文件没问题，可以开始", fileBad: "这个镜像不是给 ESP32-S3 的，不能刷",
    upgrading: "升级主程序", erasing: "擦除后完整写入", fullKeep: "完整安装（保留设置）",
    confirmErase: "会清空设备上的所有设置（Wi-Fi、阅读进度等），确定继续？",
    connecting: "正在连接…", chipIs: "芯片：", wrongChip: (c) => "连接的不是 ESP32-S3（" + c + "），已停止。",
    writing: (l) => l + "，请勿拔线…", written: "写入完成，正在重启设备…",
    done: "完成。已让设备重启，屏幕出现 Treader 界面后就可以拔线。",
    error: "错误：", noPort: "没有选择设备",
    failed: (m) => "失败：" + m + "。换根数据线、关掉其他占用串口的程序，或拔插 USB 后再试。",
    pickFirst: "先选择固件文件", older: (n) => "更早的 " + n + " 个版本", noChanges: "暂时读不到更新记录，点下面的链接看完整记录。",
  },
  en: {
    notImage: "This is not an ESP32 firmware image.",
    bootOnly: "This is only the bootloader. Choose the downloaded treader-<version>-full.bin (or build/treader-full.bin if you build it yourself).",
    noTable: "No partition table found. Choose the merged treader-<version>-full.bin (or build/treader-full.bin if you build it yourself).",
    layout: "The partition layout differs from Treader's, so it won't be flashed, to be safe.",
    tooBig: "The app is larger than its partition.",
    noApp: "There is no valid app at 0x10000.",
    file: "File", type: "Type", version: "Version", project: "Project", built: "Build time", chip: "Chip", hint: "Note",
    merged: "Merged image (bootloader + partition table + app)", appOnly: "App only (upgrade only)",
    notS3: "⚠️ This image is not for the ESP32-S3", notPico: "⚠️ The project name is not Read_Pico; this may not be Treader",
    fileOk: "File looks good, ready to start", fileBad: "This image is not for the ESP32-S3 and can't be flashed",
    upgrading: "Upgrading the app", erasing: "Erasing, then writing everything", fullKeep: "Full install (keeping settings)",
    confirmErase: "This erases all settings on the device (Wi-Fi, reading progress and more). Continue?",
    connecting: "Connecting…", chipIs: "Chip: ", wrongChip: (c) => "The connected chip is not an ESP32-S3 (" + c + "); stopped.",
    writing: (l) => l + ", don't unplug the cable…", written: "Write complete, restarting the device…",
    done: "Done. The device is restarting; you can unplug the cable once the Treader screen appears.",
    error: "Error: ", noPort: "No device selected",
    failed: (m) => "Failed: " + m + ". Try another data cable, close other programs using the serial port, or unplug and replug USB, then try again.",
    pickFirst: "Choose a firmware file first", older: (n) => n + " earlier versions", noChanges: "The changelog could not be loaded; see the full changelog below.",
  },
  ko: {
    notImage: "ESP32 펌웨어 이미지가 아닙니다.",
    bootOnly: "부트로더만 있는 파일입니다. 내려받은 treader-<버전>-full.bin(직접 빌드했다면 build/treader-full.bin)을 고르세요.",
    noTable: "파티션 테이블이 없습니다. 합쳐진 treader-<버전>-full.bin(직접 빌드했다면 build/treader-full.bin)을 고르세요.",
    layout: "파티션 구성이 Treader와 달라 안전을 위해 기록하지 않습니다.",
    tooBig: "앱이 파티션보다 큽니다.",
    noApp: "0x10000에 올바른 앱이 없습니다.",
    file: "파일", type: "종류", version: "버전", project: "프로젝트", built: "빌드 시각", chip: "칩", hint: "참고",
    merged: "합친 이미지(부트로더 + 파티션 테이블 + 앱)", appOnly: "앱만(업데이트 전용)",
    notS3: "⚠️ ESP32-S3용 이미지가 아닙니다", notPico: "⚠️ 프로젝트 이름이 Read_Pico가 아니어서 Treader가 아닐 수 있습니다",
    fileOk: "파일 확인 완료, 시작할 수 있습니다", fileBad: "ESP32-S3용 이미지가 아니어서 설치할 수 없습니다",
    upgrading: "앱 업데이트 중", erasing: "지운 뒤 전체 기록 중", fullKeep: "전체 설치 중(설정 유지)",
    confirmErase: "기기의 모든 설정(Wi-Fi, 읽기 진도 등)이 지워집니다. 계속할까요?",
    connecting: "연결 중…", chipIs: "칩: ", wrongChip: (c) => "연결된 칩이 ESP32-S3가 아닙니다(" + c + "). 중단했습니다.",
    writing: (l) => l + ", 케이블을 뽑지 마세요…", written: "기록 완료, 기기를 다시 시작합니다…",
    done: "완료. 기기가 다시 시작합니다. Treader 화면이 나오면 케이블을 뽑아도 됩니다.",
    error: "오류: ", noPort: "기기를 선택하지 않았습니다",
    failed: (m) => "실패: " + m + ". 다른 데이터 케이블을 쓰거나, 시리얼 포트를 쓰는 다른 프로그램을 닫거나, USB를 뽑았다 다시 꽂은 뒤 다시 시도하세요.",
    pickFirst: "먼저 펌웨어 파일을 고르세요", older: (n) => "이전 버전 " + n + "개", noChanges: "변경 기록을 불러오지 못했습니다. 아래 링크에서 전체 기록을 보세요.",
  },
}[LANG] || null;
const S = STR || {};

const $ = (id) => document.getElementById(id);
const RELEASE = "https://api.github.com/repos/bidabrain/treader-eink/releases/tags/treader2-latest";

/* ---- 最新构建 / Latest build ---- */
// 三个文件直接给下载链接，并写上版本和日期。/ Link the latest build's three files directly, with version and date.
let release = null;
fetch(RELEASE)
  .then((r) => (r.ok ? r.json() : null))
  .then((rel) => {
    if (!rel) return;
    release = rel;
    const pick = (end) => rel.assets.find((a) => a.name.endsWith(end));
    for (const [id, end] of [["dlFull", "-full.bin"], ["dlUp", "-upgrade.bin"], ["dlSd", "-sdcard.zip"]]) {
      const a = pick(end);
      if (!a) continue;
      $(id).href = a.browser_download_url;
      $(id).querySelector("small").textContent = a.name;
    }
    const f = pick("-full.bin") || pick("-upgrade.bin");
    const ver = f && f.name.match(/treader-(.+?)-(full|upgrade)\.bin/);
    const day = (rel.published_at || "").slice(0, 10);
    $("dlVer").textContent = "LATEST " + (ver ? ver[1] : "") + (day ? " · " + day : "");
  })
  .catch(() => {});

/* ---- 更新记录 / Changelog ---- */
// 读同站的 changelog.md（Pages 发布时从 docs/CHANGELOG.md 拷来）。每条是“中文。/ English.”，中文页取前半，英文、
// 韩文页取后半；最新 2 个版本展开，更早的收起。/ Read the same-site changelog.md (copied from docs/CHANGELOG.md at
// publish). Each item is "Chinese. / English."; the Chinese page takes the first half, the English and Korean pages
// the second. The newest two versions are open, older ones folded.
const esc = (s) => s.replace(/[&<>"']/g, (c) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;", "'": "&#39;" })[c]);
const inline = (s) => esc(s).replace(/`([^`]+)`/g, "<code>$1</code>").replace(/\*\*([^*]+)\*\*/g, "<b>$1</b>");
function half(line) {
  // 标题里的“（中文 / English）”。/ "(Chinese / English)" inside a heading.
  line = line.replace(/（([^）]*?)\s*\/\s*([^）]*)）/g, LANG === "zh" ? "（$1）" : " ($2)");
  const m = /^(.*?[。）)！？])\s*\/\s+(.+)$/.exec(line);
  if (!m) return line;
  return LANG === "zh" ? m[1] : m[2];
}
function parseChanges(md) {
  return md.split(/^## /m).slice(1).map((part) => {
    const lines = part.split("\n");
    const items = lines.filter((l) => /^- /.test(l)).map((l) => half(l.slice(2).trim()));
    return { version: half(lines[0].trim()), items };
  }).filter((v) => v.items.length).slice(0, 10);
}
const block = (v) => `<div class="ver"><div class="ver-head">${inline(v.version)}</div><ul>${v.items.map((i) => `<li>${inline(i)}</li>`).join("")}</ul></div>`;
// 英文、韩文页在下一层目录。/ The English and Korean pages sit one directory down.
fetch(LANG === "zh" ? "changelog.md" : "../changelog.md", { cache: "no-cache" })
  .then((r) => (r.ok ? r.text() : Promise.reject()))
  .then((md) => {
    const vs = parseChanges(md);
    if (!vs.length) throw new Error("empty");
    const open = vs.slice(0, 2), rest = vs.slice(2);
    $("changesBody").innerHTML = open.map(block).join("") +
      (rest.length ? `<details><summary class="link">${S.older(rest.length)}</summary>${rest.map(block).join("")}</details>` : "");
  })
  .catch(() => { $("changesBody").textContent = S.noChanges; });

/* ---- 镜像 / Images ---- */
// 和 Treader 的分区表一致。/ Matches Treader's partition table.
const NVS_OFFSET = 0x9000;
const APP_OFFSET = 0x10000;
const PT_OFFSET = 0x8000;
// 启动选择区：写完程序把它擦成全 FF，设备才会从刚写的第一个程序槽启动。
// otadata: blank it after writing so the device boots the slot just written.
const OTADATA_OFFSET = 0xe10000;
const OTADATA_SIZE = 0x2000;

let image = null;   // { bytes, kind: "merged" | "app", app }

if (!("serial" in navigator)) $("unsupported").style.display = "block";

function log(line) {
  const el = $("log");
  el.textContent += line + "\n";
  el.scrollTop = el.scrollHeight;
}
function setStatus(text, cls = "") {
  const el = $("status");
  el.textContent = text;
  el.className = "status " + cls;
}

const u32 = (b, o) => (b[o] | (b[o + 1] << 8) | (b[o + 2] << 16) | (b[o + 3] << 24)) >>> 0;
const cstr = (b, o, n) => {
  let end = o;
  while (end < o + n && b[end]) end++;
  return new TextDecoder().decode(b.subarray(o, end));
};

// 读 ESP-IDF 应用描述（镜像头 24 字节 + 段头 8 字节之后）。/ Read the ESP-IDF app description after the image and segment headers.
function readApp(b, base) {
  if (b.length < base + 0x100 || b[base] !== 0xe9) return null;
  const d = base + 0x20;
  if (u32(b, d) !== 0xabcd5432) return null;
  return {
    chipId: b[base + 12] | (b[base + 13] << 8),
    version: cstr(b, d + 16, 32),
    project: cstr(b, d + 48, 32),
    time: cstr(b, d + 80, 16),
    date: cstr(b, d + 96, 16),
  };
}

function readPartitions(b) {
  const out = [];
  for (let o = PT_OFFSET; o + 32 <= Math.min(b.length, PT_OFFSET + 0xc00); o += 32) {
    if (b[o] !== 0xaa || b[o + 1] !== 0x50) break;
    out.push({ type: b[o + 2], subtype: b[o + 3], offset: u32(b, o + 4), size: u32(b, o + 8), label: cstr(b, o + 12, 16) });
  }
  return out;
}

function analyse(bytes) {
  // 单独的主程序。/ App-only image.
  const appOnly = readApp(bytes, 0);
  if (appOnly) return { kind: "app", app: appOnly };
  if (bytes[0] !== 0xe9) throw new Error(S.notImage);
  if (bytes.length <= APP_OFFSET) throw new Error(S.bootOnly);
  const parts = readPartitions(bytes);
  if (!parts.length) throw new Error(S.noTable);
  const nvs = parts.find((p) => p.type === 1 && p.subtype === 2);
  const app = parts.find((p) => p.type === 0);
  if (!nvs || nvs.offset !== NVS_OFFSET || !app || app.offset !== APP_OFFSET) throw new Error(S.layout);
  if (bytes.length - APP_OFFSET > app.size) throw new Error(S.tooBig);
  const desc = readApp(bytes, APP_OFFSET);
  if (!desc) throw new Error(S.noApp);
  const ota = parts.find((p) => p.type === 1 && p.subtype === 0);
  return { kind: "merged", app: desc, parts, otadata: ota ? { offset: ota.offset, size: ota.size } : null };
}

function showInfo(file, res) {
  const rows = [
    [S.file, `${file.name} (${(file.size / 1048576).toFixed(2)} MB)`],
    [S.type, res.kind === "merged" ? S.merged : S.appOnly],
    [S.version, res.app.version || "—"],
    [S.project, res.app.project || "—"],
    [S.built, `${res.app.date} ${res.app.time}`],
  ];
  if (res.app.chipId !== 9) rows.push([S.chip, S.notS3]);
  if (res.app.project && res.app.project !== "Read_Pico") rows.push([S.hint, S.notPico]);
  $("infoTable").innerHTML = rows.map(([k, v]) => `<tr><td>${esc(k)}</td><td>${esc(v)}</td></tr>`).join("");
  $("info").style.display = "block";
}

function refreshModes() {
  const merged = image && image.kind === "merged";
  $("modeFull").classList.toggle("disabled", !merged);
  $("modeFull").querySelector("input").disabled = !merged;
  $("erase").disabled = !merged;
  if (!merged) {
    $("modeUpgrade").querySelector("input").checked = true;
    $("erase").checked = false;
  }
  $("go").disabled = !image || !("serial" in navigator) || image.app.chipId !== 9;
}

async function loadFile(file) {
  $("info").style.display = "none";
  image = null;
  try {
    const bytes = new Uint8Array(await file.arrayBuffer());
    const res = analyse(bytes);
    image = { bytes, ...res };
    showInfo(file, res);
    setStatus(res.app.chipId === 9 ? S.fileOk : S.fileBad, res.app.chipId === 9 ? "ok" : "bad");
  } catch (e) {
    setStatus(e.message, "bad");
  }
  refreshModes();
}

setStatus(S.pickFirst);
$("file").addEventListener("change", (e) => e.target.files[0] && loadFile(e.target.files[0]));
const drop = $("drop");
drop.addEventListener("dragover", (e) => { e.preventDefault(); drop.classList.add("over"); });
drop.addEventListener("dragleave", () => drop.classList.remove("over"));
drop.addEventListener("drop", (e) => {
  e.preventDefault();
  drop.classList.remove("over");
  if (e.dataTransfer.files[0]) loadFile(e.dataTransfer.files[0]);
});
$("erase").addEventListener("change", (e) => {
  if (e.target.checked) $("modeFull").querySelector("input").checked = true;
});
document.querySelectorAll("input[name=mode]").forEach((r) => r.addEventListener("change", () => {
  if (r.value === "upgrade" && r.checked) $("erase").checked = false;
}));

// 按方式切出要写的段；默认绝不碰 0x9000～0x10000 的设置区。
// Slice the regions to write; by default never touch the settings area at 0x9000-0x10000.
function plan() {
  const b = image.bytes;
  const mode = document.querySelector("input[name=mode]:checked").value;
  const erase = $("erase").checked;
  if (image.kind === "app") return { erase: false, files: [{ data: b, address: APP_OFFSET }], label: S.upgrading };
  if (erase) return { erase: true, files: [{ data: b, address: 0 }], label: S.erasing };
  if (mode === "full") return {
    erase: false,
    files: [{ data: b.slice(0, NVS_OFFSET), address: 0 }, { data: b.slice(APP_OFFSET), address: APP_OFFSET }],
    label: S.fullKeep,
  };
  return { erase: false, files: [{ data: b.slice(APP_OFFSET), address: APP_OFFSET }], label: S.upgrading };
}

// 不擦整片时补一段全 FF 的启动选择区。旧分区表没有它，那片地址也没被使用，写 FF 无害。
// Without a full erase, blank otadata too. Old layouts have none there and the area is unused, so FF is harmless.
function withOtadata(p) {
  if (p.erase) return p;
  const ota = (image.kind === "merged" && image.otadata) || { offset: OTADATA_OFFSET, size: OTADATA_SIZE };
  p.files.push({ data: new Uint8Array(ota.size).fill(0xff), address: ota.offset });
  return p;
}

$("go").addEventListener("click", async () => {
  const p = withOtadata(plan());
  if (p.erase && !confirm(S.confirmErase)) return;
  $("go").disabled = true;
  $("log").textContent = "";
  $("bar").style.width = "0";
  let transport = null;
  try {
    const port = await navigator.serial.requestPort();
    transport = new Transport(port, true);
    const terminal = { clean() {}, writeLine: (s) => log(s), write: (s) => log(s) };
    setStatus(S.connecting);
    const loader = new ESPLoader({ transport, baudrate: 921600, terminal });
    const chip = await loader.main();
    log(S.chipIs + chip);
    if (!/ESP32-S3/i.test(chip)) throw new Error(S.wrongChip(chip));
    const total = p.files.reduce((n, f) => n + f.data.length, 0);
    setStatus(S.writing(p.label), "warn");
    await loader.writeFlash({
      fileArray: p.files,
      flashSize: "keep",
      flashMode: "keep",
      flashFreq: "keep",
      eraseAll: p.erase,
      compress: true,
      reportProgress: (i, written) => {
        const before = p.files.slice(0, i).reduce((n, f) => n + f.data.length, 0);
        $("bar").style.width = Math.min(100, ((before + written) / total) * 100).toFixed(1) + "%";
      },
    });
    $("bar").style.width = "100%";
    log(S.written);
    // esptool-js 0.7.0 的 hard_reset 只把 RTS 拉低、不先拉高；连接时 RTS 已经是低的，芯片收不到复位脉冲，
    // 设备停在下载模式。这里自己给一个完整脉冲：DTR 低（不进下载模式），RTS 高 200 ms 再放开。
    // esptool-js 0.7.0's hard_reset only drops RTS without raising it first; RTS is already low after connecting, so
    // the chip gets no reset pulse and stays in download mode. Send a full pulse: DTR low (no download mode), RTS high
    // for 200 ms, then released.
    await loader.after("custom_reset", undefined, "D0|R1|W200|R0|W200");
    setStatus(S.done, "ok");
  } catch (e) {
    const msg = e && e.message ? e.message : String(e);
    log(S.error + msg);
    if (/No port selected|requestPort/i.test(msg)) setStatus(S.noPort, "warn");
    else setStatus(S.failed(msg), "bad");
  } finally {
    try { if (transport) await transport.disconnect(); } catch (_) {}
    refreshModes();
  }
});
