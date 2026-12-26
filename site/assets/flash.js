// SPDX-FileCopyrightText: 2026 Treader contributors
// SPDX-License-Identifier: Apache-2.0
// 刷机页（flash.html，三种语言共用）：先选设备（小纸 Pico 或 Metalio E-Ink4-Plus），给出这块板的最新构建下载
// 链接和更新记录，核对固件文件，再用 Espressif 的 esptool-js 经 Web Serial 写进去。小纸 Pico 的写入逻辑和以前首页上的
// 刷机工具一样（已在真机上验证）；Metalio 的写入位置和备份照 TreaderOS 的刷机页（那边在 Metalio 真机上用过）。
// The flasher page (flash.html, shared by all three languages): pick the device first (Read Pico, or the Metalio
// E-Ink4-Plus), get that board's latest build links and the changelog, check the firmware file, then write it over
// Web Serial with Espressif's esptool-js. Read Pico's write logic is the flasher that used to sit on the home page
// (tested on devices); Metalio's offsets and backup follow TreaderOS's flasher (used on Metalio hardware there).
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
    wrongImg: (img, chip) => "⚠️ 镜像是给 " + img + " 的，所选设备是 " + chip, notPico: "⚠️ 工程名不是 Read_Pico，可能不是 Treader",
    otherEdition: (f) => (f ? "⚠️ 这是番茄版，上面选的是普通版" : "⚠️ 这是普通版，上面选的是番茄版"),
    fileOk: "文件没问题，可以开始", fileBad: (chip) => "这个镜像不是给所选设备（" + chip + "）的，不能刷",
    otherBoard: (n) => "⚠️ 文件名看起来是 " + n + " 的固件",
    wipeAll: "从 0x0 写入整个镜像（清空设置区）", confirmWipe: "会清空设备上的所有设置（Wi-Fi、阅读进度等），确定继续？",
    backingUp: "正在备份整片 Flash（16 MB，约几分钟），请勿拔线…", backedUp: (n) => "备份好了：" + n + "。要恢复原厂固件时用 esptool 从 0x0 写回。",
    upgrading: "升级主程序", erasing: "擦除后完整写入", fullKeep: "完整安装（保留设置）",
    confirmErase: "会清空设备上的所有设置（Wi-Fi、阅读进度等），确定继续？",
    connecting: "正在连接…", chipIs: "芯片：", wrongChip: (c, d, want) => "连接的芯片是 " + c + "，所选设备“" + d + "”应该是 " + want + "，已停止，什么都没写。请确认设备选对了。",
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
    wrongImg: (img, chip) => "⚠️ The image is for the " + img + "; the chosen device is " + chip, notPico: "⚠️ The project name is not Read_Pico; this may not be Treader",
    otherEdition: (f) => (f ? "⚠️ This is the Fanqie edition; the regular one is chosen above" : "⚠️ This is the regular edition; the Fanqie one is chosen above"),
    fileOk: "File looks good, ready to start", fileBad: (chip) => "This image is not for the chosen device (" + chip + ") and can't be flashed",
    otherBoard: (n) => "⚠️ The file name looks like firmware for " + n,
    wipeAll: "Writing the whole image from 0x0 (settings area cleared)", confirmWipe: "This erases all settings on the device (Wi-Fi, reading progress and more). Continue?",
    backingUp: "Backing up the whole flash (16 MB, a few minutes); don't unplug the cable…", backedUp: (n) => "Saved " + n + ". To restore the stock firmware, write it back from 0x0 with esptool.",
    upgrading: "Upgrading the app", erasing: "Erasing, then writing everything", fullKeep: "Full install (keeping settings)",
    confirmErase: "This erases all settings on the device (Wi-Fi, reading progress and more). Continue?",
    connecting: "Connecting…", chipIs: "Chip: ", wrongChip: (c, d, want) => "The connected chip is " + c + ", but " + d + " should be " + want + "; stopped without writing anything. Check the device choice.",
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
    wrongImg: (img, chip) => "⚠️ " + img + "용 이미지인데 고른 기기는 " + chip + "입니다", notPico: "⚠️ 프로젝트 이름이 Read_Pico가 아니어서 Treader가 아닐 수 있습니다",
    otherEdition: (f) => (f ? "⚠️ 판체판 펌웨어입니다. 위에서는 일반판을 골랐습니다" : "⚠️ 일반판 펌웨어입니다. 위에서는 판체판을 골랐습니다"),
    fileOk: "파일 확인 완료, 시작할 수 있습니다", fileBad: (chip) => "고른 기기(" + chip + ")용 이미지가 아니어서 설치할 수 없습니다",
    otherBoard: (n) => "⚠️ 파일 이름이 " + n + "용 펌웨어로 보입니다",
    wipeAll: "0x0부터 이미지 전체 기록 중(설정 영역 지움)", confirmWipe: "기기의 모든 설정(Wi-Fi, 읽기 진도 등)이 지워집니다. 계속할까요?",
    backingUp: "플래시 전체 백업 중(16MB, 몇 분 걸림), 케이블을 뽑지 마세요…", backedUp: (n) => n + " 저장 완료. 순정 펌웨어로 되돌릴 때 esptool로 0x0부터 다시 기록하세요.",
    upgrading: "앱 업데이트 중", erasing: "지운 뒤 전체 기록 중", fullKeep: "전체 설치 중(설정 유지)",
    confirmErase: "기기의 모든 설정(Wi-Fi, 읽기 진도 등)이 지워집니다. 계속할까요?",
    connecting: "연결 중…", chipIs: "칩: ", wrongChip: (c, d, want) => "연결된 칩은 " + c + "인데 고른 기기 " + d + "는 " + want + "여야 합니다. 아무것도 쓰지 않고 중단했습니다. 기기를 맞게 골랐는지 확인하세요.",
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

/* ---- 设备 / Devices ---- */
// 每种设备：名字、芯片名（esptool-js 报的 CHIP_NAME）、镜像头里的芯片 ID、完整镜像里引导程序的位置、发布文件名、
// “擦除设备”是不是整片擦除、备份文件名。Metalio（ESP32-S31）的引导程序在 0x2000，完整镜像前 8 KB 是 0xFF；不整片擦除
// （会擦掉原厂校准），改为从 0x0 写入整个完整镜像。
// Per device: the name, the chip name (esptool-js CHIP_NAME), the chip ID in image headers, the bootloader offset in
// the full image, the release file names, whether Erase wipes the whole chip, and the backup file name. Metalio
// (ESP32-S31) has its bootloader at 0x2000 after 8 KB of 0xFF; it is never chip-erased (that would wipe the stock
// calibration): the whole full image is written from 0x0 instead.
const DEVICES = {
  pico: { name: { zh: "小纸 Pico", en: "Read Pico", ko: "Read Pico" }, chip: "ESP32-S3", chipId: 9, boot: 0x0, eraseChip: true,
    files: /^treader-(fanqie-)?(\d[\w.-]*)-(full|upgrade)\.bin$/, backup: "read-pico-backup-" },
  metalio: { name: { zh: "Metalio E-Ink4-Plus", en: "Metalio E-Ink4-Plus", ko: "Metalio E-Ink4-Plus" }, chip: "ESP32-S31", chipId: 32,
    boot: 0x2000, eraseChip: false, files: /^treader-metalio-(fanqie-)?(\d[\w.-]*)-(full|upgrade)\.bin$/, backup: "metalio-e-ink4-plus-backup-" },
};
// 版本：普通版，或多了番茄小说的番茄版（发布文件名多 fanqie-，工程名是 Read_Pico_Fanqie）。
// The edition: regular, or the one with Fanqie novels (fanqie- in release file names, project Read_Pico_Fanqie).
const editions = () => document.querySelectorAll("input[name=edition]");
const fanqie = () => ([...editions()].find((r) => r.checked) || {}).value === "fanqie";
const PROJECTS = { Read_Pico: false, Read_Pico_Fanqie: true };
const CHIPS = { 9: "ESP32-S3", 32: "ESP32-S31" };
const radios = () => document.querySelectorAll("input[name=device]");
const devKey = () => ([...radios()].find((r) => r.checked) || {}).value || "pico";
const dev = () => DEVICES[devKey()];
const devName = (d = dev()) => d.name[LANG] || d.name.en;

/* ---- 最新构建 / Latest build ---- */
// 所选设备和版本的三个文件直接给下载链接，并写上版本号和日期；TF 卡文件都通用。/ Link the chosen device and edition's
// three files directly, with version and date; the TF card pack is shared by all.
let release = null;
function showRelease() {
  if (!release) return;
  const d = dev();
  const pick = (kind) => release.assets.find((a) => {
    const m = d.files.exec(a.name);
    return m && !!m[1] === fanqie() && m[3] === kind;
  });
  const links = [["dlFull", pick("full")], ["dlUp", pick("upgrade")], ["dlSd", release.assets.find((a) => a.name.endsWith("-sdcard.zip"))]];
  for (const [id, a] of links) {
    $(id).href = a ? a.browser_download_url : "https://github.com/bidabrain/treader-eink/releases/tag/treader2-latest";
    $(id).querySelector("small").textContent = a ? a.name : $(id).dataset.end;
  }
  const f = pick("full") || pick("upgrade");
  const day = (release.published_at || "").slice(0, 10);
  $("dlVer").textContent = "LATEST " + (f ? d.files.exec(f.name)[2] : "") + (day ? " · " + day : "");
}
fetch(RELEASE)
  .then((r) => (r.ok ? r.json() : null))
  .then((rel) => { release = rel; showRelease(); })
  .catch(() => {});

// 换设备：页面上只给这块板的说明（html 的 data-dev），重新核对已选的文件。也可以用 #metalio、#fanqie 直接打开。
// Switching devices: the page shows only this board's notes (html data-dev) and rechecks a chosen file. #metalio
// opens the page with Metalio chosen, #fanqie with the Fanqie edition.
function setDevice() {
  document.documentElement.dataset.dev = devKey();
  showRelease();
  if (image) { showInfo(image.file, image); setStatus(...fileState()); }
  refreshModes();
}
if (location.hash === "#metalio") radios().forEach((r) => { r.checked = r.value === "metalio"; });
if (location.hash === "#fanqie") editions().forEach((r) => { r.checked = r.value === "fanqie"; });
[...radios(), ...editions()].forEach((r) => r.addEventListener("change", setDevice));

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

// 完整镜像里引导程序的位置：ESP32-S3 在 0x0；ESP32-S31 在 0x2000，前面 8 KB 是 0xFF。/ Where a full image keeps the
// bootloader: 0x0 on the ESP32-S3; 0x2000 on the ESP32-S31, after 8 KB of 0xFF.
function bootOffset(b) {
  if (b[0] === 0xe9) return 0;
  if (b.length > 0x2000 && b[0x2000] === 0xe9 && b.subarray(0, 0x2000).every((x) => x === 0xff)) return 0x2000;
  return -1;
}

function analyse(bytes) {
  // 单独的主程序。/ App-only image.
  const appOnly = readApp(bytes, 0);
  if (appOnly) return { kind: "app", app: appOnly };
  if (bootOffset(bytes) < 0) throw new Error(S.notImage);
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
  return { kind: "merged", app: desc, boot: bootOffset(bytes), parts, otadata: ota ? { offset: ota.offset, size: ota.size } : null };
}

function showInfo(file, res) {
  const rows = [
    [S.file, `${file.name} (${(file.size / 1048576).toFixed(2)} MB)`],
    [S.type, res.kind === "merged" ? S.merged : S.appOnly],
    [S.version, res.app.version || "—"],
    [S.project, res.app.project || "—"],
    [S.built, `${res.app.date} ${res.app.time}`],
  ];
  const d = dev();
  if (res.app.chipId !== d.chipId) rows.push([S.chip, S.wrongImg(CHIPS[res.app.chipId] || "#" + res.app.chipId, d.chip)]);
  if (res.app.project && !(res.app.project in PROJECTS)) rows.push([S.hint, S.notPico]);
  else if (res.app.project && PROJECTS[res.app.project] !== fanqie()) rows.push([S.hint, S.otherEdition(PROJECTS[res.app.project])]);
  // 文件名是另一块板的发布名（芯片一样时只能靠名字看出来）。/ The file name is another board's release name (the only
  // clue when the chips match).
  const other = Object.values(DEVICES).find((x) => x !== d && x.files.test(file.name));
  if (other) rows.push([S.hint, S.otherBoard(devName(other))]);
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
  $("go").disabled = !image || !("serial" in navigator) || image.app.chipId !== dev().chipId;
  $("backup").disabled = !("serial" in navigator);
}

const fileState = () => (image.app.chipId === dev().chipId ? [S.fileOk, "ok"] : [S.fileBad(dev().chip), "bad"]);

async function loadFile(file) {
  $("info").style.display = "none";
  image = null;
  try {
    const bytes = new Uint8Array(await file.arrayBuffer());
    const res = analyse(bytes);
    image = { bytes, file, ...res };
    showInfo(file, res);
    setStatus(...fileState());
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
  const d = dev();
  if (image.kind === "app") return { erase: false, files: [{ data: b, address: APP_OFFSET }], label: S.upgrading };
  // Metalio 不整片擦除：从 0x0 写入整个完整镜像，设置区那一段是 0xFF，等于清空。/ Metalio is never chip-erased: the
  // whole full image goes from 0x0, and its 0xFF stretch over the settings area clears them.
  if (erase) return d.eraseChip ? { erase: true, files: [{ data: b, address: 0 }], label: S.erasing }
    : { erase: false, wipe: true, files: [{ data: b, address: 0 }], label: S.wipeAll };
  // 完整安装从引导程序的位置写起（Metalio 不碰前 8 KB）。/ A full install starts at the bootloader (Metalio's first
  // 8 KB stay untouched).
  if (mode === "full") return {
    erase: false,
    files: [{ data: b.slice(image.boot, NVS_OFFSET), address: image.boot }, { data: b.slice(APP_OFFSET), address: APP_OFFSET }],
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

// 连上设备，按芯片名精确比对（“ESP32-S3” 不能把 “ESP32-S31” 当成自己）。/ Connect and compare the exact chip name
// ("ESP32-S3" must not accept "ESP32-S31").
async function connect() {
  const port = await navigator.serial.requestPort();
  const transport = new Transport(port, true);
  const terminal = { clean() {}, writeLine: (s) => log(s), write: (s) => log(s) };
  setStatus(S.connecting);
  const loader = new ESPLoader({ transport, baudrate: 921600, terminal });
  const chip = await loader.main();
  log(S.chipIs + chip);
  const name = (loader.chip && loader.chip.CHIP_NAME) || String(chip).split(" ")[0];
  if (name !== dev().chip) {
    try { await transport.disconnect(); } catch (_) {}
    throw new Error(S.wrongChip(name, devName(), dev().chip));
  }
  return { transport, loader };
}

// esptool-js 0.7.0 的 hard_reset 只把 RTS 拉低、不先拉高；连接时 RTS 已经是低的，芯片收不到复位脉冲，
// 设备停在下载模式。这里自己给一个完整脉冲：DTR 低（不进下载模式），RTS 高 200 ms 再放开。
// esptool-js 0.7.0's hard_reset only drops RTS without raising it first; RTS is already low after connecting, so
// the chip gets no reset pulse and stays in download mode. Send a full pulse: DTR low (no download mode), RTS high
// for 200 ms, then released.
const reboot = (loader) => loader.after("custom_reset", undefined, "D0|R1|W200|R0|W200");

function failed(e) {
  const msg = e && e.message ? e.message : String(e);
  log(S.error + msg);
  if (/No port selected|requestPort/i.test(msg)) setStatus(S.noPort, "warn");
  else setStatus(S.failed(msg), "bad");
}

$("go").addEventListener("click", async () => {
  const p = withOtadata(plan());
  if ((p.erase && !confirm(S.confirmErase)) || (p.wipe && !confirm(S.confirmWipe))) return;
  $("go").disabled = true;
  $("log").textContent = "";
  $("bar").style.width = "0";
  let transport = null;
  try {
    let loader;
    ({ transport, loader } = await connect());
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
    await reboot(loader);
    setStatus(S.done, "ok");
  } catch (e) {
    failed(e);
  } finally {
    try { if (transport) await transport.disconnect(); } catch (_) {}
    refreshModes();
  }
});

// 整片备份：16 MB 分段读（一次读太大 esptool-js 会越拷越慢），存成文件。第一次给 Metalio 刷 Treader 前先做，只有它能
// 恢复原厂固件。/ Whole-flash backup: read 16 MB in pieces (one huge read gets slower and slower inside esptool-js) and
// save it as a file. Do it before the first Treader flash on a Metalio: it is the only way back to the stock firmware.
$("backup").addEventListener("click", async () => {
  $("go").disabled = $("backup").disabled = true;
  $("log").textContent = "";
  $("bar").style.width = "0";
  let transport = null;
  try {
    let loader;
    ({ transport, loader } = await connect());
    const SIZE = 0x1000000, STEP = 0x40000, out = new Uint8Array(SIZE);
    setStatus(S.backingUp, "warn");
    for (let at = 0; at < SIZE; at += STEP) {
      const part = await loader.readFlash(at, STEP);
      out.set(part.subarray(0, STEP), at);
      $("bar").style.width = (((at + STEP) / SIZE) * 100).toFixed(1) + "%";
    }
    const a = document.createElement("a");
    a.href = URL.createObjectURL(new Blob([out], { type: "application/octet-stream" }));
    a.download = dev().backup + new Date().toISOString().slice(0, 10) + ".bin";
    a.click();
    log(S.backedUp(a.download));
    setStatus(S.backedUp(a.download), "ok");
    await reboot(loader);
  } catch (e) {
    failed(e);
  } finally {
    try { if (transport) await transport.disconnect(); } catch (_) {}
    refreshModes();
  }
});

setDevice();
