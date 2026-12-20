# OPDS Library

[中文](README.md) · [English](README.en.md) · [한국어](README.ko.md)

A library panel you deploy with Docker: upload books and comics, convert them for 4.7-inch 16-gray e-ink screens, organize them, and serve them as an OPDS catalog. Treader (Online sources at the top right of the library, or Settings › Content sources), KOReader and other readers can browse and download straight from it. cloudflared is built in, so it works outside your home network too.

![Library](../docs/images/opds-library/en-library.webp)

## What it does

| | |
| --- | --- |
| Books | EPUB, MOBI, AZW3 and TXT go in as they are; PDF becomes EPUB first |
| TXT | Encoding detected (GBK, GB18030, Big5, UTF-16 and more) and stored as UTF-8; chapters split at heading lines such as 第…章 and Chapter N (as in Treader, plus your own regexes); optional conversion to EPUB with an uploaded cover |
| Book images | When EPUB, MOBI and AZW3 books are added, large images are fitted inside 684×1216 and turned gray, so books shrink; MOBI and AZW3 make one round trip through Calibre and keep the original when it saves little |
| PDF | Text PDFs: text extracted, running heads, footers and page numbers dropped, lines rejoined into paragraphs, chapters split by bookmarks or headings, EPUB built. Scanned PDFs (no text) wait for you and can become comics |
| Comics | CBZ, CBR, ZIP, RAR, 7Z, PDF and image folders all become CBZ: spreads split, white borders trimmed, fitted to the screen, levels and gamma, 16-gray dithering, baseline gray JPEG (the same processing as [pdf2cbz](https://github.com/bidabrain/pdf2cbz)); volume PDFs are split into episodes by bookmarks or the contents page |
| Library | Edit title, author, cover, series and episode; edits are written back into the file (EPUB, MOBI and AZW3 through Calibre, CBZ through ComicInfo.xml); rename or delete a whole series |
| OPDS 1.2 | Recently added, books (by title, by author), comics (by series), search; 50 entries a page (Treader takes at most 60), short links, covers and thumbnails |
| Access | One password for the panel, a separate optional one for OPDS; Cloudflare Tunnel built in, with the panel and `/opds` on one domain |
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
```

```sh
docker compose up -d
```

Or in one line:

```sh
docker run -d --name opds-library --restart unless-stopped -p 8080:8080 -v "$PWD/data:/data" ghcr.io/bidabrain/opds-library:latest
```

To pin a version, replace `latest` with a version number such as `0.1.0`. To upgrade: `docker compose pull && docker compose up -d`. The library and settings live in `data/` and are kept.

## First use

1. Open `http://<NAS address>:8080` and set a panel password.
2. On the Upload page, drop files or whole folders. Put comic image folders as `Series/Episode 1/images` and the series and episode are picked up.
3. Settings › OPDS catalog shows the address `http://<address>:8080/opds`; set an OPDS user name and password if you want one.
4. In Treader: Online sources at the top right of the library (or Settings › Content sources) › Add, then enter a name, the address and the user name and password. Books download into the library, comics into `comics/` on the TF card.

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
  --entrypoint sh opds-library:dev -c "pip install -q pytest httpx && python -m pytest -q tests"
# Check those pages with the Treader firmware's own OPDS parser (needs gcc)
tools/treader_check.sh ../feeds
# English and Korean UI strings
python tools/i18n_check.py
```

UI text is written `t("中文")`, with English and Korean in `app/i18n/en.json` and `ko.json`. `app/convert/autosplit.py` is copied from pdf2cbz.

CI (`.github/workflows/opds-library.yml`) runs these checks on changes under `opds-library/`. On pushes to `main` it also builds amd64 and arm64 images and pushes them to `ghcr.io/<owner>/opds-library`, tagged `latest`, the version in `VERSION` (a published version is never overwritten) and the short commit hash. Bump `VERSION` for a release.

## License

Apache-2.0. Calibre (GPL-3.0) and cloudflared (Apache-2.0) in the image are separate programs called on the command line.
