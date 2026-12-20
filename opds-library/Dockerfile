# SPDX-FileCopyrightText: 2026 Treader contributors
# SPDX-License-Identifier: Apache-2.0
#
# 中文：OPDS Library 镜像：Python 面板 + Calibre 命令行（只当后端）+ bsdtar（RAR/7Z）+ cloudflared。amd64 / arm64。
# English: The OPDS Library image: the Python panel, Calibre's command-line tools (backend only), bsdtar (RAR/7Z) and
# cloudflared. amd64 / arm64.
FROM cloudflare/cloudflared:latest AS cloudflared

FROM python:3.12-slim-trixie

ENV PYTHONDONTWRITEBYTECODE=1 PYTHONUNBUFFERED=1 PIP_NO_CACHE_DIR=1 PIP_DISABLE_PIP_VERSION_CHECK=1 \
    QT_QPA_PLATFORM=offscreen OPDS_LIBRARY_DATA=/data CALIBRE_CONFIG_DIRECTORY=/tmp/calibre-config

# calibre：ebook-meta / ebook-convert；libarchive-tools：bsdtar；libgl1、libglib2.0-0：OCR 用的 OpenCV。
# / calibre: ebook-meta / ebook-convert; libarchive-tools: bsdtar; libgl1 and libglib2.0-0: OpenCV for OCR.
RUN apt-get update \
 && apt-get install -y --no-install-recommends calibre libarchive-tools tini libgl1 libglib2.0-0 ca-certificates \
 && rm -rf /var/lib/apt/lists/*

COPY --from=cloudflared /usr/local/bin/cloudflared /usr/local/bin/cloudflared

WORKDIR /srv
COPY requirements.txt .
RUN pip install -r requirements.txt \
 && python -c "from rapidocr_onnxruntime import RapidOCR; RapidOCR()"

COPY VERSION .
COPY app ./app

VOLUME /data
EXPOSE 8080
HEALTHCHECK --interval=60s --timeout=5s --start-period=20s CMD python -c "import urllib.request; urllib.request.urlopen('http://127.0.0.1:8080/healthz', timeout=4)"
ENTRYPOINT ["/usr/bin/tini", "--"]
CMD ["uvicorn", "app.main:app", "--host", "0.0.0.0", "--port", "8080", "--proxy-headers", "--forwarded-allow-ips", "*", "--no-server-header"]
