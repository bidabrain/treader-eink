# OPDS Library

[中文](README.md) · [English](README.en.md) · [한국어](README.ko.md)

Docker로 배포하는 서재 패널입니다. 책과 만화를 올리면 4.7인치 16단계 흑백 전자잉크 화면에 맞는 형식으로 바꾸고, 정리한 뒤 OPDS 카탈로그로 제공합니다. Treader(서재 오른쪽 위의 온라인 소스, 또는 설정 › 콘텐츠 소스), KOReader 같은 리더에서 바로 둘러보고 받을 수 있습니다. cloudflared가 들어 있어 집 밖에서도 쓸 수 있습니다.

![서재](../docs/images/opds-library/ko-library.webp)

## 하는 일

| | |
| --- | --- |
| 책 | EPUB, MOBI, AZW3, TXT는 그대로 추가하고, PDF는 EPUB로 바꾼 뒤 추가 |
| TXT | 인코딩 자동 인식(GBK, GB18030, Big5, UTF-16 등) 후 UTF-8로 저장; 第…章, Chapter N 같은 제목 줄로 장 나누기(Treader와 같으며 정규식 추가 가능); 표지를 올려 EPUB로 변환 선택 가능 |
| 책 속 이미지 | EPUB, MOBI, AZW3를 추가할 때 큰 이미지는 684×1216 안으로 줄이고 흑백으로 바꿔 책을 작게; MOBI, AZW3는 Calibre로 한 번 왕복하며 줄어드는 양이 적으면 원본 유지 |
| PDF | 텍스트 PDF: 텍스트를 뽑고 머리글, 바닥글, 쪽 번호를 지우고 줄을 문단으로 잇고 책갈피나 제목으로 장을 나눠 EPUB 생성. 스캔 PDF(텍스트 없음)는 확인을 기다리며 만화로 바꿀 수 있음 |
| 만화 | CBZ, CBR, ZIP, RAR, 7Z, PDF, 이미지 폴더를 모두 CBZ로: 펼침면 나누기, 흰 여백 자르기, 화면 맞춤, 레벨과 감마, 16단계 디더링, 기본 흑백 JPEG([pdf2cbz](https://github.com/bidabrain/pdf2cbz)와 같은 처리); 권 단위 PDF는 책갈피나 목차로 화별 자동 분할 |
| 서재 | 제목, 저자, 표지, 시리즈, 화 수정; 수정 내용은 파일에도 기록(EPUB, MOBI, AZW3는 Calibre, CBZ는 ComicInfo.xml); 시리즈 전체 이름 바꾸기와 삭제 |
| OPDS 1.2 | 최근 추가, 책(제목별, 저자별), 만화(시리즈별), 검색; 한 페이지 50개(Treader는 최대 60개), 짧은 링크, 표지와 썸네일 |
| 접근 | 패널 비밀번호 하나, OPDS용 별도 비밀번호(없어도 됨); Cloudflare Tunnel 내장, 패널과 `/opds`가 한 도메인 |
| 언어 | 中文, English, 한국어 |

Calibre는 명령줄 백엔드로만 쓰며 그 화면을 열 필요가 없습니다.

## 배포

Docker가 필요합니다. 이미지는 amd64와 arm64(Synology, QNAP, 라즈베리 파이 등)용입니다.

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
      - TZ=Asia/Seoul
```

```sh
docker compose up -d
```

한 줄로도 됩니다:

```sh
docker run -d --name opds-library --restart unless-stopped -p 8080:8080 -v "$PWD/data:/data" ghcr.io/bidabrain/opds-library:latest
```

버전을 고정하려면 `latest` 대신 `0.1.0` 같은 버전 번호를 쓰세요. 업그레이드: `docker compose pull && docker compose up -d`. 서재와 설정은 `data/`에 있어 그대로 남습니다.

## 처음 쓰기

1. `http://<NAS 주소>:8080`을 열고 패널 비밀번호를 정합니다.
2. 업로드 페이지에 파일이나 폴더를 통째로 끌어다 놓습니다. 만화 이미지 폴더를 `시리즈/1화/이미지`처럼 두면 시리즈와 화를 알아서 인식합니다.
3. 설정 › OPDS 카탈로그에 주소 `http://<주소>:8080/opds`가 나옵니다. 필요하면 OPDS 사용자 이름과 비밀번호를 정합니다.
4. Treader에서: 서재 오른쪽 위의 온라인 소스(또는 설정 › 콘텐츠 소스) › 추가에서 이름, 주소, 사용자 이름과 비밀번호를 넣습니다. 책은 서재로, 만화는 TF 카드의 `comics/`로 받습니다.

## 외부 접속 (Cloudflare Tunnel)

1. Cloudflare Zero Trust › Networks › Tunnels에서 터널(cloudflared 형식)을 만들고 설치 명령의 토큰을 복사합니다.
2. 터널에 `books.example.com` 같은 공개 호스트 이름을 추가하고 서비스를 `http://localhost:8080`으로 정합니다.
3. 패널의 설정 › Cloudflare Tunnel에 토큰을 넣고 저장합니다. compose에 `TUNNEL_TOKEN=...`을 넣어도 됩니다.
4. 그러면 패널은 `https://books.example.com`, 카탈로그는 `https://books.example.com/opds`입니다.

주의:

- 이 도메인에 Cloudflare Access와 Bot Fight Mode를 켜지 마세요. 리더가 차단됩니다. 패널에는 자체 비밀번호가, OPDS에는 별도 계정이 있습니다.
- 인터넷에 공개하면 OPDS 비밀번호를 정하세요. Treader 소스는 사용자 이름과 비밀번호(HTTP Basic)를 지원하며 HTTPS로 전송됩니다.
- Cloudflare 무료 요금제는 요청 하나가 최대 100 MB입니다. 패널은 32 MB씩 나눠 올리므로 큰 파일도 터널로 보낼 수 있습니다.

## 데이터 폴더

```
data/
  library/books/<저자>/<제목>.<형식>
  library/comics/<시리즈>/<시리즈> 第001话.cbz
  covers/                표지와 썸네일
  db.sqlite              서재
  config.json            설정 (비밀번호는 해시만)
  tmp/                   업로드와 처리 중 임시 파일
```

`library/`는 보통 폴더라 그대로 백업하거나 다른 프로그램에 읽기 전용으로 연결할 수 있습니다.

## 환경 변수

| 변수 | 뜻 |
| --- | --- |
| `TUNNEL_TOKEN` | Cloudflare 터널 토큰; 설정하면 패널에서 바꿀 수 없음 |
| `OPDS_LIBRARY_WORKERS` | 만화 페이지를 처리할 프로세스 수; 기본은 CPU 코어 수 빼기 1 |
| `TZ` | 시간대 |

## 제한

- DRM이 걸린 책은 처리할 수 없습니다.
- AZW3, MOBI 파일에는 시리즈를 저장할 수 없어 시리즈는 서재에만 기록됩니다(OPDS에서는 그대로 시리즈별로 보임).
- 스캔 PDF는 문자 인식을 하지 않으며 만화로만 바꿀 수 있습니다.
- 만화 설정은 이후 업로드에만 적용되며 이미 추가된 항목은 다시 처리하지 않습니다.
- 사용자 한 명; 계정 기능은 없습니다.

## 개발

```sh
cd opds-library
docker build -t opds-library:dev .
# 이미지 안에서 테스트; OPDS_FEED_DIR에 OPDS 페이지를 종류별로 저장
docker run --rm -v "$PWD:/src" -v "$PWD/../feeds:/feeds" -w /src -e OPDS_FEED_DIR=/feeds \
  --entrypoint sh opds-library:dev -c "pip install -q pytest httpx && python -m pytest -q tests"
# Treader 펌웨어의 OPDS 파서로 그 페이지들을 확인 (gcc 필요)
tools/treader_check.sh ../feeds
# 화면 문자열의 영어, 한국어 대응
python tools/i18n_check.py
```

화면 문자열은 `t("中文")`로 쓰고 영어와 한국어는 `app/i18n/en.json`, `ko.json`에 있습니다. `app/convert/autosplit.py`는 pdf2cbz에서 그대로 가져왔습니다.

CI(`.github/workflows/opds-library.yml`)는 `opds-library/`가 바뀌면 이 검사를 돌립니다. `main`에 푸시하면 amd64와 arm64 이미지를 만들어 `ghcr.io/<소유자>/opds-library`에 올리며, 태그는 `latest`, `VERSION`의 버전 번호(이미 올린 버전은 덮어쓰지 않음), 커밋 짧은 해시입니다. 새 버전은 `VERSION`을 올리면 됩니다.

## 라이선스

Apache-2.0. 이미지 안의 Calibre(GPL-3.0)와 cloudflared(Apache-2.0)는 명령줄로 호출하는 별도 프로그램입니다.
