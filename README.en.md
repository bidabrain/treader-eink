[中文](README.md) | **English** | [한국어](README.ko.md)

<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="docs/images/brand/treader-logo-vertical-dark.svg">
    <img src="docs/images/brand/treader-logo-vertical.svg" alt="Treader 2.0" width="200">
  </picture>
</p>

# Treader

![ESP-IDF](https://img.shields.io/badge/ESP--IDF-v6.1-E7352C?style=for-the-badge&logo=espressif&logoColor=white)
![Target](https://img.shields.io/badge/target-ESP32--S3-E7352C?style=for-the-badge&logo=espressif&logoColor=white)
[![License](https://img.shields.io/badge/license-Apache--2.0-blue?style=for-the-badge)](LICENSE)

**Treader is a local e-ink reading firmware for the Read Pico and the Metalio E-Ink4-Plus**: a TXT / EPUB / MOBI library, CBZ comics, Wi-Fi and USB transfer, lock screen wallpapers with a daily tarot, and online updates, all redesigned around the 4.7" 16-gray e-ink panel.

It is based on MindReset's official [Read Pico demo firmware](https://github.com/MindReset/read_pico_firmware). The demo pages were replaced with a complete reading system.

> One firmware carries a Chinese, English and Korean UI.

> **Treader 2.0 is about local reading only.** The 1.x features Tomato novels, the Store, WeRead, RedNote, Weibo, X, Hupu, WEBTOON, the Authenticator and WebDAV sync are gone in 2.0; online content is covered by the separate TreaderOS project. 1.x is archived on the [`treader-1.x`](https://github.com/bidabrain/treader-eink/tree/treader-1.x) branch (last release 1.2.21); online updates on 1.x devices stay at 1.2.21 and never move to 2.0 on their own.

> ⚠️ Unofficial firmware, not affiliated with MindReset. Back up the original firmware before flashing.

## Features

**Reading**
- Library: TXT, EPUB, MOBI and AZW3 files in `books/` on the SD card, shown as a list or a cover grid (toggle at the top right), sorted by title or recently read, searchable by pinyin initials or Korean initial consonants, with batch management; TXT may be UTF-8, GBK, CP949 (Korean) or UTF-16
- Image covers: the book's own cover in EPUB, MOBI and AZW3, shown in the Library and on the Lock screen
- MOBI / AZW3: both old MOBI and KF8 open, with the TOC, illustrations, footnotes and styles as for EPUB; books with DRM do not open
- Reader: table of contents, font size, per-book progress; layout options for line spacing, paragraph spacing, margins, first-line indent, per-line underlines and skipping blank lines; body text breaks by language (Chinese line-start and line-end rules, English and Korean at spaces) and is justified; EPUB follows the book's own styles: headings, bold, italic, super/subscripts, centered and right-aligned text, indented quotes and lists, rules and page breaks, small images inline with the text and floated images with text wrapping around them, footnote popups and a zoomable image view; tap zones for turning pages can be left/right, center/bottom, or anywhere; one-tap previous / next chapter on the toolbar; partial DU fast refresh for page turns, periodic GC16 to clean the gray background, and a long press on the middle key for a full-screen refresh
- Timed auto page turn: available on the reading and comics toolbars, 3 to 30 seconds in 3-second steps; touching the screen restarts the timer, it stops on the last page, and the device does not auto-lock meanwhile
- Reading home: the device boots here. A large clock with this week's weekdays, a "Continue reading" card (tap to pick up where you left off), reading statistics (bars for the seven days of this week) and covers of recent books; tap the statistics for details: minutes today, the day streak, hours this month, books finished this month, total time, a heatmap of the year and the books read longest. The bottom bar has four fixed tabs: Reading, Library, Comics, Settings
- Reading statistics count only while the book or comic reader is open and you turn pages or tap; 3 minutes without an action does not count, and neither do the lock screen or sleep. They are kept in `.treader/stats.bin` on the SD card, and nothing is recorded without a card. While the clock is unset only the totals grow, not the days
- Online sources (OPDS): add Calibre, Kavita, Komga, Project Gutenberg and other OPDS catalogs from the library's top right or "Settings → Content sources", browse and search them level by level, and download EPUB, AZW3, MOBI or TXT into the library; accounts are stored encrypted on the SD card
- Fanqie novels (Fanqie edition): search, browse rankings, download TXT into the library and check for updates, through your own Tomato-Novel-Downloader or the default server. The Fanqie edition is released together with the regular one, with `fanqie-` in its file names, and each edition updates only to itself
- Long-press lookup: turn it on in "Settings → Content sources → Dictionary" and holding a word while reading shows its definition, offline; works in Chinese, English and Korean books with StarDict dictionaries, and the SD card template includes English-Chinese, English-Korean, Chinese-English and Korean-English
- Books downloaded through Tomato or WeRead in 1.x that are still in `books/` open as plain TXT / EPUB

**Comics**

- Managed separately from the Library: CBZ files in `comics/` on the SD card; a subfolder is one series (episodes sorted naturally by file name), a single CBZ is a standalone volume
- Cover grid, "Continue", and the episode list of a series; one page per screen, tap left/right or swipe to turn, the next episode starts automatically when one ends, and right-to-left reading can be switched on
- When you upload through the Transfer web page, the phone browser first converts every page to a grayscale JPEG scaled to the screen (WebP and PNG work too; long vertical strips are cut into screens), about 1/5 of the original size, so pages turn fast on the device
- Each comic remembers the page you reached and the reading direction; long press to clear progress or delete

**Transfer**
- Wi-Fi Transfer: over the device hotspot or an existing Wi-Fi network, upload books, fonts and comics from a browser
- USB Transfer: connect a cable to a computer and copy files straight onto the SD card as a USB drive; the device pauses during the transfer and restarts afterwards. Normally the cable is still a serial port, so flashing works as usual
- Transfer and comic uploads keep a reserve free on the SD card (the larger of 100 MB and 5% of the card), so the card never fills up

**Lock screen**
- A book card (the book you are reading and its progress) or a wallpaper from `wallpapers/` on the SD card; pick, preview full screen and delete images in Settings, or upload them from a phone browser (scaled to a screen-sized grayscale image automatically)
- Daily tarot: with a wallpaper set, today's tarot card floats over the lower half of the Lock screen (card face, name, upright or reversed, keywords, today's message and advice); the meanings are built in and need no network, the card stays the same all day on a given device, and it can be turned off in Settings
- Auto-lock: 1, 2, 5 or 10 minutes, or never; lock passcode: 4 digits, off by default; once on, it is required at boot and on every unlock

**System**
- The settings home lists one item per row: Display & reading, Language, Wallpaper, Transfer, Online update, Wi-Fi, Proxy, Content sources, Storage, Power & device
- Wi-Fi keeps several networks and joins a saved one with a tap, like a phone; when the current network fails it tries the other saved ones
- LAN proxy (Settings → Proxy): when on, online updates and other connections go through a SOCKS5 or HTTP proxy on your LAN; LAN addresses connect directly and time sync bypasses the proxy, details in [docs/TREADER.md](docs/TREADER.md#局域网代理--lan-proxy)
- Display size: Normal / Large / Extra large (100% / 115% / 130%), enlarging text, icons and buttons like Android does; the reading body font size is set separately; text depth is adjustable
- Input methods follow the UI language: full pinyin (with an offline dictionary on the SD card) and English for the Chinese UI, Korean two-set (두벌식) and English for the Korean UI, English only for the English UI; all switch to numbers and symbols
- SD card management: status, remount, and a two-step-confirmed format (which recreates the folders afterwards)
- Removing the card does not crash the device, and a reinserted card is mounted automatically; **books, images and caches live only on the SD card**, the system flash holds only the firmware and settings
- Online update: in "About Treader → System update", check GitHub for the latest version; it is downloaded to the SD card first (resumable) and written only after it passes verification
- SD card update: put the new firmware in `update/` and update from "About Treader"; there are two 7 MB app slots, and if the new firmware fails to boot the device rolls back to the old one
- Time and time zone: automatic time sync by default (SNTP when online), Beijing time; you can also turn automatic sync off and set the time by hand, or switch to one of a dozen or so time zones such as Tokyo, London or New York. The time is kept in the power-management chip's RTC and survives power loss
- When going online fails, the message gives the exact reason (Wi-Fi, DNS, HTTPS, timeout, HTTP status), see [Network troubleshooting](#network-troubleshooting)

## Screenshots

Screenshots drawn on a computer at the device's pixel size (684×1216) with the firmware's real UI code (`tools/page_render`). The content is demo data; image covers and photos are shown as gray gradients.

**Library and reading**

![Library and reading](docs/images/en/screens-reading.png)

**Comics and Transfer**

![Comics and Transfer](docs/images/en/screens-comics.png)

**Settings and display size**

![Settings and display size](docs/images/en/screens-settings.png)

**Auto-lock and lock passcode**

![Auto-lock and lock passcode](docs/images/en/screens-lock.png)

More screens, on both the Read Pico and the Metalio, are on the [project page](https://bidabrain.github.io/treader-eink/en/#highlights).

## Hardware

| Item | Read Pico | Metalio E-Ink4-Plus |
| --- | --- | --- |
| Device | Read Pico (RDP-G01-W) | Metalio E-Ink4-Plus |
| SoC | ESP32-S3, 16 MB flash, 8 MB PSRAM | ESP32-S31, 16 MB flash, 16 MB PSRAM |
| Screen | 4.7" e-ink, 1216 × 684, 16 gray levels, touch | The same, plus a two-channel (cool / warm) frontlight |
| Keys | Three keys below the panel, power key | Three touch keys on the bezel, power key, volume keys (page turns), BOOT key (frontlight) |
| Storage | SD card (FAT32; books and resources all live here) | The same |
| Release files | `treader-<version>-…` | `treader-metalio-<version>-…` (SD card pack shared) |

For the full hardware table, pinout and low-level components, see the original README of the official firmware: [docs/official/README.zh-CN.md](docs/official/README.zh-CN.md).

**Metalio E-Ink4-Plus**: Treader also has firmware for the Metalio E-Ink4-Plus (ESP32-S31, the same 4.7" 684x1216 panel), with the same interface as the Read Pico plus a frontlight and volume-key page turns. Its board code is taken from TreaderOS, where it was tested on Metalio hardware, and Treader itself has been flashed and tested on Metalio hardware. Its release files are `treader-metalio-<version>-full.bin` / `-upgrade.bin` (the SD card pack is shared), and the online upgrade only takes its own board's package. Pick the device on the flasher page before flashing; **before the first flash, use Back up flash on that page**, the only way back to the stock firmware, and never erase the whole chip (that wipes the stock calibration). To build it yourself: `python tools/build_board.py metalio-e-ink4-plus`; see [docs/BOARDS.md](docs/BOARDS.md).

## Quick start

### 1. Prepare the SD card

Format it as FAT32 and copy **everything** in the repository's [`sdcard/`](sdcard/README.md) folder to the root of the card, and the layout is complete. If you would rather not download the whole repository, `treader-<version>-sdcard.zip` in [Releases](https://github.com/bidabrain/treader-eink/releases/tag/treader2-latest) has the same content (shared by the Chinese and English builds); unzip it and copy everything inside (the flashing web page also has an "SD card files" button):

| Path on the card | Source | Notes |
| --- | --- | --- |
| `fonts/` | repo `sdcard/fonts/` | The default font Resource Han Rounded (full Chinese, English and Korean, 29 MB), **required**, otherwise book titles and text will have missing characters; ChillDuanSans and Noto Sans CJK come along as options. Your own TTF fonts go here too |
| `ime/` | repo `sdcard/ime/` | Pinyin dictionary (about 1 MB), required for typing Chinese |
| `dict/` | repo `sdcard/dict/` | StarDict dictionaries (about 50 MB), needed only for long-press lookup; put your own in unpacked, one folder each |
| `books/` | your own or web upload | TXT, EPUB, MOBI, AZW3 |
| `comics/` | your own or web upload | CBZ comics; put all episodes of one comic in the same subfolder. Web uploads are converted automatically; files you copy in yourself must contain JPEG / PNG images |
| `wallpapers/` | your own or web upload | Lock screen wallpapers, JPG/PNG, at most 2 MB each, 684×1216 portrait recommended |
| `update/` | your own | Firmware for SD card updates; online update packages are downloaded here first |

The device generates `.treader/` (book reading progress, cover, wallpaper and page caches; deleting it loses book progress), `comics/.treader/` (comic progress and covers), `treader/wifi/` (saved Wi-Fi, encrypted) and `treader/opds/` (online sources, encrypted), plus `treader/fanqie/` in the Fanqie edition (server settings, encrypted) by itself. If Treader is already flashed, you can also format the card in "Settings → Power & device → SD card", which creates the folders above.

A card coming from 1.x may still hold `tomato/`, `hupu/`, `rednote/`, `weibo/`, `x/`, `webtoon/`, `weixin/`, `treader/totp/`, `.treader/cache/` and `.treader/trash/`; 2.0 no longer uses them, so they can be deleted on a computer.

### 2. Build

Requires [ESP-IDF v6.1](https://docs.espressif.com/projects/esp-idf/):

```bash
idf.py set-target esp32s3
idf.py build
```

**Don't want to build it yourself**: GitHub Actions builds the firmware after every change and publishes it to [Releases](https://github.com/bidabrain/treader-eink/releases): the "latest build" (`treader2-latest`) is always current, and each new version number also gets its own `treader-v<version>`. It uses the same configuration as the real device and can be flashed directly. Use `treader-<version>-full.bin` for a first flash or when the partition table changes and `treader-<version>-upgrade.bin` to upgrade; `treader-<version>-sdcard.zip` holds the font and pinyin dictionary to put on the SD card on first flash. From 2.0 one firmware has a Chinese, English and Korean UI: pick one on first boot and change it later in Settings › Language. The flashing web page also has download buttons.

**UI language**: from 2.0 one firmware has a Chinese, English and Korean UI, chosen on first boot and changed later in Settings › Language; the transfer and wallpaper upload pages follow it. The UI strings are in `i18n/ui.tsv`; Hangul comes from the built-in Korean font (`main/assets/builtin_ko.ttf`, Resource Han Rounded, SIL OFL 1.1). The separate 1.x `-en` English build is no longer published.

### 3. Flash

**Option A: flash from the web (no tools to install)**

Open the [flasher page](https://bidabrain.github.io/treader-eink/flash.html) in Chrome or Edge on a computer, drag in the `build/treader-full.bin` you built (or a downloaded `treader-<version>-full.bin`), choose "Upgrade" or "Full install", and connect the device to start. The firmware is read only on your computer and never uploaded; the page writes it in segments by address and by default leaves the settings area alone, so Wi-Fi and other settings are kept. The page source is in [`site/`](site/flash.html); the intro page's device pictures are made from the demo renders by `tools/page_render/compose_site.py`.

**Option B: command line**

Connect the device over USB-C. Before the first flash, back up the original firmware (the whole 16 MB):

```bash
python -m esptool --port COM5 read-flash 0 0x1000000 pico-backup.bin
```

Flash and watch the log (`Ctrl+]` to exit):

```bash
idf.py -p COM5 flash monitor
```

- Upgrading from the official factory firmware needs no erase, and settings such as Wi-Fi are kept. Coming from another third-party firmware, erase the whole chip first: `idf.py -p COM5 erase-flash flash monitor`.
- **Do not use esptool to write a merged image (the single file produced by `merge-bin`) from 0x0 in one go**: the gaps in it overwrite the settings partition (NVS), wiping Wi-Fi and other settings (and, before 1.2.21, reading progress), and the boot selection area is not reset. On the command line use `idf.py flash` (it also writes `ota_data_initial.bin`); leave merged images to the web flasher, which writes them in segments.
- The Read Pico **has no BOOT button**, and you don't need to press any key: the flashing tool puts the device into download mode over USB automatically. The Metalio also enters download mode over USB through the flashing tool; back up the whole flash before the first flash and never erase the whole chip (see Hardware above). The device must be powered on first (USB does not work after choosing "Power off" from the Lock screen).
- If it won't connect, try in order: a different cable that carries data (an official recommendation is USB-A to C); close programs holding the serial port (serial monitors, other flashing pages); unplug and replug USB; put the device to sleep and wake it once, or power it off and on. On Windows write the port as `COM5`, not `\\.\COM5`.

Generate a merged image like this (for the web flasher):

```bash
cd build
python -m esptool --chip esp32s3 merge-bin -o treader-full.bin --flash-mode dio --flash-freq 80m --flash-size 16MB 0x0 bootloader/bootloader.bin 0x8000 partition_table/partition-table.bin 0x10000 Read_Pico.bin
```

### Later upgrades: online or SD card

Once Treader is installed, you no longer need a computer. Both methods are on the System update page: "Online update" on the settings home, or Settings → Power & device → About Treader → tap the "Version" row.

**Online update** (the public releases on GitHub):

1. Tap "Check for updates". The device joins a saved Wi-Fi network and reads the version number of the "latest build" (`treader2-latest`) on GitHub.
2. If the online version is newer, it shows "Found x.y.z"; tap "Download and update". The same version shows "Up to date", with "Reinstall" available if needed; if the current version is newer (your own build), nothing is offered.
3. The package is first downloaded to `update/` on the SD card with a progress bar; if the network drops it resumes automatically, and if you leave the page and come back the button becomes "Resume download". It is written only after both the size and SHA-256 check out, then the device restarts; once the new version is up, the downloaded package is deleted automatically.

An SD card must be inserted (with enough free space for the package).

**SD card update** (firmware you built yourself):

1. Change `PROJECT_VER` in `CMakeLists.txt` (so you can tell old from new on the device) and build.
2. Copy `build/Read_Pico.bin` (or `treader-full.bin`) to the `update/` folder on the SD card.
3. On the System update page, pick the file from the "SD card update" list → start the update.

Writing takes about a minute, then the device restarts; settings, progress and books are kept. Updating is refused when the battery is below 30% and not charging. The new firmware is written to the other app slot, and if it fails to boot the device rolls back to the current version.

### 4. First boot

1. Insert the SD card and power on, choose the UI language and follow the guide (you can skip it and see it again in Settings → Power & device → Guide); then you land on the reading home.
2. Text uses the card's Resource Han Rounded by default; to change it, go to Settings → Display & reading → Font.
3. Settings → Wi-Fi, join a 2.4 GHz network (used for online updates and automatic time sync). The clock is synced the first time the device goes online.
4. Settings → Transfer → Wi-Fi Transfer, send books to the device from a phone or computer browser; or use USB Transfer and copy files onto the SD card as a USB drive.

### Replacing the SD card

Copy the old card's contents to the new one as they are, and books, reading progress, comic progress and saved Wi-Fi all come along. A Mac is used below.

**1. Format the new card as FAT32** (the firmware does not read exFAT; new cards of 64 GB and up usually ship as exFAT and must be reformatted). The easiest way is to put the new card in the device and format it under Settings > Storage. For a 32 KB allocation unit (faster with large files), format it on the computer:

```
diskutil list                                              # find the new card by its size, e.g. /dev/disk4; make sure it is the right one
diskutil eraseDisk FAT32 PICO MBRFormat /dev/disk4         # whole card as FAT32, volume name PICO
diskutil unmount /dev/disk4s1
sudo newfs_msdos -F 32 -c 64 -v PICO /dev/rdisk4s1         # 64 sectors per cluster = 32 KB
diskutil mount /dev/disk4s1
```

> ⚠️ A wrong disk number wipes that disk for good. If unsure, use Disk Utility or the [SD Card Formatter](https://www.sdcard.org/downloads/formatter/) (choose FAT32). Windows' built-in format cannot make cards over 32 GB FAT32; use the SD Card Formatter.

**2. Copy everything, hidden folders included** (`.treader/` and others are hidden, so selecting all in Finder misses them):

```
rsync -a --exclude='.Spotlight-V100' --exclude='.fseventsd' --exclude='.Trashes' /Volumes/OLD_CARD/ /Volumes/PICO/
```

**3. Remove the `._` files macOS creates** (a Mac writing to a FAT card adds companions such as `._book.txt`, which the library would list as books):

```
dot_clean -m /Volumes/PICO
```

Then eject the new card and put it in the device.

Saved Wi-Fi networks are encrypted on the card with a key kept in **the device itself**, so after the swap they work as before in the same device; on another device they cannot be opened. Firmware upgrades that write only the app leave this key alone; the web flasher's "full install / erase all" removes it, after which you rejoin Wi-Fi.

## Keys

Three touch keys below the screen, plus the power key on the side:

| Key | Most pages | While reading |
| --- | --- | --- |
| Left | Back one level (does nothing on the first level of the four tabs) | Leaves the reader for the shelf or comic list; closes the toolbar first when it is open |
| Middle (home) | Short press returns to the Reading home; **hold 0.5 s for a full-screen refresh** (clears ghosting) | Same (progress is saved first); tap the middle of the screen for the toolbar |
| Right | On the Reading home, the shelf, the comic shelf and Settings home, cycles the four tabs (Reading → Library → Comics → Settings → Reading); the next screen in the contents and episode lists | Next page (swipe or tap the screen for the previous one) |
| Power | Short press locks the screen (choose light sleep, deep sleep or power off in Settings → Power & device → Sleep & lock; the auto-lock time and the 4-digit lock passcode are on the same page). If it won't wake, hold for 10 seconds to force power off, then hold about 1 second to power on | Same as left |

On the Reading home, a short press on the middle key does a full-screen refresh; on the System update and device self-test pages a short press also only refreshes, so it never interrupts an operation in progress.

## Network troubleshooting

The device goes online only for online updates, time sync and Wi-Fi tests. When going online fails, the text in parentheses after the message tells you which step failed:

| Reason in the message | Meaning | What to do |
| --- | --- | --- |
| Wi-Fi not set up | No network configured yet | Settings → Wi-Fi |
| Wrong password or weak signal | Cannot join the Wi-Fi | Check the password; the device supports 2.4 GHz only |
| Connected but no IP | The router did not assign an address | Restart the router or try another network |
| Transfer is still using Wi-Fi | The Transfer page is still open | Leave the Transfer page and try again |
| DNS lookup failed | Neither the router nor public DNS resolved it | Check the network; after a failure the device retries once with the Alibaba / Tencent public DNS |
| HTTPS handshake failed | Certificate not trusted or the connection was interfered with | Try another network or later; or go through a LAN proxy in Settings → Proxy |
| Server connection timed out / cannot reach server errno N | Got an address but cannot connect | GitHub can be unreliable from mainland China; go through a LAN proxy in Settings → Proxy |
| HTTP 403 / 404 and similar | GitHub refused or could not find it | Try again later |

Wi-Fi uses the Chinese channel plan (1 to 13). The device uses IPv4 only; when a computer can open an address but the device cannot, the usual cause is that the computer is going through IPv6, a proxy or an accelerator; to send the device through the same proxy, enter its address in Settings → Proxy.

## Flash partitions

| Partition | Address | Size | Purpose |
| --- | --- | --- | --- |
| nvs | 0x9000 | 20 KB | Settings, Wi-Fi |
| phy_init | 0xE000 | 4 KB | RF calibration |
| ota_0 | 0x10000 | 7 MB | App slot 1 (the firmware is currently about 3.5 MB) |
| ota_1 | 0x710000 | 7 MB | App slot 2, written by online or SD card updates; the two slots take turns |
| otadata | 0xE10000 | 8 KB | Records which slot to boot |
| unallocated | 0xE12000 | about 1.9 MB | Reserved |

Compared with the official firmware, NVS has not moved, so settings can be kept when switching to this partition table from the official firmware or an older Treader, but you must use "Full install" (which writes the new partition table), not just "Upgrade". Books and images are never stored in the internal flash.

## Documentation

| Document | Contents |
| --- | --- |
| [docs/TREADER.md](docs/TREADER.md) | Treader behavior details, SD card layout, module responsibilities, known limits (Chinese) |
| [sdcard/README.md](sdcard/README.md) | SD card template and font licenses |
| [docs/CHANGELOG.md](docs/CHANGELOG.md) | Release changes |
| [AGENTS.md](AGENTS.md) | Code conventions: page contract, comment style, frozen product decisions |
| [docs/official/](docs/official/README.zh-CN.md) | Original README of the official demo firmware: hardware table, pinout, low-level components |

## Acknowledgements

| Project | Used for |
| --- | --- |
| [MindReset/read_pico_firmware](https://github.com/MindReset/read_pico_firmware) | Official demo firmware, the foundation of Treader (Apache-2.0) |
| [RickyOS](https://dot.mindreset.tech/docs/read_0/start/rickyos) (Ricky AI Studio, [GitHub](https://github.com/chinoryunqin/RickyOS)) | Reference for the system UI style: status bar, bottom tabs, hairlines and whitespace in the layout |
| [Take Easy](https://take-easy.pages.dev/) ([GitHub](https://github.com/takeeasy-cui/take-easy-firmware)) | Reference for feature ideas: lock screen wallpapers, image covers, web flashing, SD card updates |
| [vroland/epdiy](https://github.com/vroland/epdiy) | E-ink driver (LGPL-3.0) |
| [XH View OS For Pico](https://github.com/XHFO/XH-View-OS-For-Pico) | Pinyin input engine and dictionary format (Apache-2.0) |
| jieba, pypinyin | Pinyin dictionary data (MIT) |
| Resource Han Rounded (源样圆体) | Default font, Chinese, English and Korean (SIL OFL-1.1) |
| ChillDuanSans (寒蝉端黑体) | Chinese font and built-in UI font (SIL OFL-1.1) |
| Resource Han Rounded (Cyano Hao, based on Adobe Source Han Sans) | Built-in Hangul subset `main/assets/builtin_ko.ttf` (SIL OFL-1.1, terms in `main/assets/builtin_ko-OFL.txt`) |
| [JPEGDEC](https://github.com/bitbank2/JPEGDEC) (BitBank Software) | Fast decoding of ordinary baseline JPGs, converting to grayscale and downscaling while decoding (Apache-2.0) |
| stb_truetype, stb_image, TJpgDec, cJSON | Font rendering, image decoding (other JPGs and PNG), JSON parsing |

RickyOS and Take Easy are both excellent systems from the Read Pico community. Treader only took inspiration from their design and feature ideas and uses none of their code.

## License

The code follows upstream's [Apache-2.0](LICENSE); `drivers/epdiy` is LGPL-3.0; the font is SIL OFL-1.1; third-party components follow their own licenses.

This project is for personal study and non-commercial use only.
