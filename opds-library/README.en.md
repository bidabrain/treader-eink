# OPDS Library

[中文](README.md) · [English](README.en.md) · [한국어](README.ko.md)

A library panel you deploy with Docker: upload books and comics, convert them for 4.7-inch 16-gray e-ink screens, organize them, and serve them as an OPDS catalog. Treader (Online sources at the top right of the library, or Settings › Content sources), KOReader and other readers can browse and download straight from it. cloudflared is built in, so it works outside your home network too. Without Docker, there is also a [Windows app](#windows-app-no-docker) you just unzip and run.

![Library](../docs/images/opds-library/en-library.webp)

## What it does

| | |
| --- | --- |
| Books | EPUB, MOBI, AZW3 and TXT go in as they are; PDF becomes EPUB first |
| TXT | Encoding detected (GBK, GB18030, Big5, UTF-16 and more) and stored as UTF-8; chapters split at heading lines such as 第…章 and Chapter N (as in Treader, plus your own regexes); optional conversion to EPUB with an uploaded cover |
| Book images | When EPUB, MOBI and AZW3 books are added, large images are fitted inside 684×1216 and turned gray, so books shrink; MOBI and AZW3 make one round trip through Calibre and keep the original when it saves little |
| PDF | Text PDFs: text extracted, running heads, footers and page numbers dropped, lines rejoined into paragraphs, chapters split by bookmarks or headings, EPUB built. Scanned PDFs (no text) wait for you and can become comics |
| Comics | CBZ, CBR, ZIP, RAR, 7Z, PDF, image folders, and MOBI / AZW3 marked as comics at upload (needs Calibre) all become CBZ: spreads split, white borders trimmed, fitted to the screen, levels and gamma, 16-gray dithering, baseline gray JPEG (the same processing as [pdf2cbz](https://github.com/bidabrain/pdf2cbz)); volume PDFs are split into episodes by bookmarks or the contents page |
| Library | Edit title, author, cover, series and episode; edits are written back into the file (EPUB, MOBI and AZW3 through Calibre, CBZ through ComicInfo.xml); rename or delete a whole series |
| OPDS 1.2 | Recently added, books (by title, by author), comics (by series), search; 50 entries a page (Treader takes at most 60), short links, covers and thumbnails |
| Access | One password for the panel, a separate optional one for OPDS; Cloudflare Tunnel built in, with the panel and `/opds` on one domain |
| Comic downloads (optional) | Search WEBTOON (and E-Hentai), download picked episodes, subscribe to new ones; finished episodes go through the comic pipeline above and are filed by series |
| Languages | 中文, English, 한국어 |

Calibre runs only as a command-line backend; you never open its interface.

## Deploy

You need Docker. The image is built for amd64 and arm64 (Synology, QNAP, Raspberry Pi and so on).

```yaml
# compose.yaml
services:
  opds-library:
    image: ghcr.io/bidabrain/opds-library:latest
    container_name: opds-library
    restart: unless-stopped
    ports:
      - "8080:8080"
    volumes:
      - ./data:/data
    environment:
      # Optional comic download sources, see "Comic downloads" below
      - OPDS_LIBRARY_SOURCES=${OPDS_LIBRARY_SOURCES:-}
```

```sh
docker compose up -d
```

Or in one line:

```sh
docker run -d --name opds-library --restart unless-stopped -p 8080:8080 -v "$PWD/data:/data" ghcr.io/bidabrain/opds-library:latest
```

To pin a version, replace `latest` with a version number such as `0.1.0`. To upgrade: `docker compose pull && docker compose up -d`. The library and settings live in `data/` and are kept.

## Windows app (no Docker)

**Treader OPDS书库** is the same panel as a Windows program: unzip and run, with no Docker, Python or Calibre to
install.

1. Download [the newest Windows zip](https://github.com/bidabrain/treader-eink/releases/download/opds-library-windows-latest/treader-opds-library-windows-x64.zip) (this link always has the newest version; older ones are in [Releases](https://github.com/bidabrain/treader-eink/releases?q=opds-library)), unzip it into a folder of its own
   and double-click `Treader OPDS书库.exe`. If Windows Firewall asks on first run, allow it on private networks. It is
   not code-signed; when SmartScreen says "unknown publisher", choose More info › Run anyway.
2. It opens a window of its own that works like the web panel, with no sign-in. The LAN catalog address
   (`http://<this PC's LAN IP>:8080/opds`) stays at the top of the window; click it to copy, then enter it in Treader.
3. Closing the window only hides it in the tray and the catalog keeps working; choose Quit on the tray icon to stop.
   Running the exe again brings the window back.
4. Settings › Startup: "Start when I sign in to Windows" and "Start in the tray without opening the window".

How it differs from the Docker image:

- Same features (upload, conversion, OPDS, WEBTOON downloads and subscriptions); no E-Hentai and no Cloudflare tunnel.
- All data is in `data\` beside the exe; move the folder to move the library. When the folder is not writable (for
  example under `C:\Program Files`) it goes to `%LOCALAPPDATA%\Treader OPDS书库`.
- The panel password is optional. Without one only the window on this PC can manage the library and other computers
  on the LAN cannot open the panel (the OPDS catalog is not affected). Set one in Settings › Panel password to manage
  it from elsewhere.
- `calibre\` holds the command-line part of Calibre (GPLv3; only `ebook-meta`, `ebook-convert` and what they need),
  used for MOBI and AZW3.

## First use

1. Open `http://<NAS address>:8080` and set a panel password.
2. On the Upload page, drop files or whole folders. Put comic image folders as `Series/Episode 1/images` and the series and episode are picked up. With a comic series name filled in, every comic in that upload goes into that series (a single file too); the episode number comes from the file name, or follows the series' last episode.
   MOBI and AZW3 are books by default; tick "Treat MOBI and AZW3 as comics" to take their images into a CBZ. If such a file has hardly any images and a lot of text, the job stops and says it looks like a book; choose "Add as a book" or "Convert to comic anyway".
3. Settings › OPDS catalog shows the address `http://<address>:8080/opds`; set an OPDS user name and password if you want one.
4. In Treader: Online sources at the top right of the library (or Settings › Content sources) › Add, then enter a name, the address and the user name and password. Books download into the library, comics into `comics/` on the TF card.

## Comic downloads (optional)

The panel can download comics from websites. Downloaded episodes go through the same processing as uploads: converted to CBZ (tall strips are first cut at screen height in the gaps between panels, then levels and 16-gray dithering), ComicInfo written (series, episode, author, address), filed by series in the comic library and shown in OPDS right away. It is off by default; while off the panel has no entry for it and never contacts these sites.

### WEBTOON

To turn it on, create a `.env` file next to `compose.yaml`:

```sh
OPDS_LIBRARY_SOURCES=webtoon
```

then run `docker compose up -d` (with `docker run`, add `-e OPDS_LIBRARY_SOURCES=webtoon`). A "Comic downloads" entry appears in the top bar. To turn it off, remove the line and run `docker compose up -d` again; downloaded comics stay in the library.

Usage:

1. Comic downloads › WEBTOON: pick a language and search, or paste a title link (`https://www.webtoons.com/…/list?title_no=…`). Without a search, browse by Rankings (Trending, Popular, Originals), By day (Monday to Sunday), Completed and Genres.
2. Open a title: tick episodes and press "Download selected", or "Download all"; "Select not downloaded" ticks every episode not downloaded yet.
3. "Subscribe to new episodes": the title is checked every few hours (Settings › Comic downloads, 6 by default) and new episodes download into the library on their own. Tick "Also download all existing episodes" to queue the current ones too.
4. Comic downloads › Download queue shows progress: queued and running episodes can be cancelled (a running one stops before its next image) and failed ones retried. Finished episodes are under Library › Comics with the title name as the series and "<title> 第001话" as each episode's name; ComicInfo also carries the episode's own title.

Notes:

- Only episodes that are free and public on the website are downloaded: no sign-in, no paid or early-access episodes. One request at a time, with a random 0.4–1.2 s pause between images; the image server requires a `Referer`, which the panel sends.
- Settings › Comic processing applies to downloaded episodes too; tall strips are not trimmed or split as spreads and read left to right.
- For personal use only; follow WEBTOON's terms of use.

### E-Hentai

For adults' personal use only. To turn it on, put `OPDS_LIBRARY_SOURCES=ehentai` in `.env` (`webtoon,ehentai` for both) and run `docker compose up -d`.

- Comic downloads › E-Hentai: search by keyword (empty lists the latest uploads) or paste a gallery link (`https://e-hentai.org/g/<gid>/<token>/`), open the gallery and download. A gallery is split into episodes of "Images per episode" (80 by default); a gallery with one episode goes in as a single volume. Galleries of tall strips are recognised (median height/width ratio above 2) and cut into pages like WEBTOON instead of shrinking each image into one screen.
- Sign-in is optional: in Settings › Comic downloads enter the `ipb_member_id` and `ipb_pass_hash` cookies of e-hentai.org from your browser, or add `- EH_MEMBER_ID=…` and `- EH_PASS_HASH=…` under `environment` in `compose.yaml` (the environment wins). Signed in, the image quota is larger; choose exhentai.org as the site (or `EH_SITE=ex`) to download from ExHentai. The cookies are sent only to e-hentai.org / exhentai.org and never shown back in the panel.
- When the image quota runs out (509), the server's IP is temporarily banned or ExHentai is not signed in, the episode fails and the E-Hentai queue pauses for 10 minutes while WEBTOON carries on. Retry from the download queue once the quota recovers.
- One request at a time with a random 1–2.5 s pause between images; please do not shorten it. Follow the site's terms and your local laws.

## Access from outside (Cloudflare Tunnel)

1. In Cloudflare Zero Trust › Networks › Tunnels, create a tunnel (type cloudflared) and copy the token from its install command.
2. Add a public hostname to the tunnel, such as `books.example.com`, with the service `http://localhost:8080`.
3. Paste the token in the panel under Settings › Cloudflare Tunnel and save, or set `TUNNEL_TOKEN=...` in the compose file.
4. The panel is then at `https://books.example.com` and the catalog at `https://books.example.com/opds`.

Notes:

- Do not turn on Cloudflare Access or Bot Fight Mode for this domain, or readers will be blocked. The panel has its own password and OPDS has its own account.
- Set an OPDS password when the catalog is on the internet. Treader sources support a user name and password (HTTP Basic), sent over HTTPS.
- Cloudflare's free plan caps a request at 100 MB. The panel uploads in 32 MB chunks, so large files still go through the tunnel.

## Data directory

```
data/
  library/books/<author>/<title>.<format>
  library/comics/<series>/<series> 第001话.cbz
  covers/                covers and thumbnails
  db.sqlite              the library
  config.json            settings (passwords as hashes only)
  tmp/                   uploads and work in progress
```

`library/` is a plain folder: back it up directly, or mount it read-only for other programs.

## Environment variables

| Variable | Meaning |
| --- | --- |
| `TUNNEL_TOKEN` | Cloudflare tunnel token; when set, the panel cannot change it |
| `OPDS_LIBRARY_WORKERS` | Processes for comic pages; defaults to CPU cores minus one |
| `TZ` | Time zone |
| `OPDS_LIBRARY_SOURCES` | Comic download sources to turn on, comma separated: `webtoon`, `ehentai`; none by default |
| `EH_MEMBER_ID`, `EH_PASS_HASH`, `EH_SITE` | Optional E-Hentai sign-in cookies and site (`e` or `ex`); when set they override the panel's settings |

## Limits

- Books with DRM cannot be processed.
- AZW3 and MOBI files cannot hold a series; the series lives in the library only (OPDS still groups by it).
- Scanned PDFs get no text recognition; they can only become comics.
- Comic settings apply to later uploads only; items already in the library are not reprocessed.
- One user; no accounts.

## Development

```sh
cd opds-library
docker build -t opds-library:dev .
# Run the tests in the image; OPDS_FEED_DIR keeps each kind of OPDS page
docker run --rm -v "$PWD:/src" -v "$PWD/../feeds:/feeds" -w /src -e OPDS_FEED_DIR=/feeds \
  --entrypoint sh opds-library:dev -c "pip install -q pytest && python -m pytest -q tests"
# Check those pages with the Treader firmware's own OPDS parser (needs gcc)
tools/treader_check.sh ../feeds
# English and Korean UI strings
python tools/i18n_check.py
```

UI text is written `t("中文")`, with English and Korean in `app/i18n/en.json` and `ko.json`. `app/convert/autosplit.py` is copied from pdf2cbz.

CI (`.github/workflows/opds-library.yml`) runs these checks on changes under `opds-library/`. On pushes to `main` it also builds amd64 and arm64 images and pushes them to `ghcr.io/<owner>/opds-library`, tagged `latest`, the version in `VERSION` (a published version is never overwritten) and the short commit hash. Bump `VERSION` for a release.

## License

Apache-2.0. Calibre (GPL-3.0) and cloudflared (Apache-2.0) in the image are separate programs called on the command line.
