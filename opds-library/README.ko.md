# OPDS Library

[中文](README.md) · [English](README.en.md) · [한국어](README.ko.md)

Docker로 배포하는 서재 패널입니다. 책과 만화를 올리면 4.7인치 16단계 흑백 전자잉크 화면에 맞는 형식으로 바꾸고, 정리한 뒤 OPDS 카탈로그로 제공합니다. Treader(서재 오른쪽 위의 온라인 소스, 또는 설정 › 콘텐츠 소스), KOReader 같은 리더에서 바로 둘러보고 받을 수 있습니다. cloudflared가 들어 있어 집 밖에서도 쓸 수 있습니다. Docker 없이 압축만 풀어 쓰는 [Windows 앱](#windows-앱-docker-없이)도 있습니다.

![서재](../docs/images/opds-library/ko-library.webp)

## 하는 일

| | |
| --- | --- |
| 책 | EPUB, MOBI, AZW3, TXT는 그대로 추가하고, PDF는 EPUB로 바꾼 뒤 추가 |
| TXT | 인코딩 자동 인식(GBK, GB18030, Big5, UTF-16 등) 후 UTF-8로 저장; 第…章, Chapter N 같은 제목 줄로 장 나누기(Treader와 같으며 정규식 추가 가능); 표지를 올려 EPUB로 변환 선택 가능 |
| 책 속 이미지 | EPUB, MOBI, AZW3를 추가할 때 큰 이미지는 684×1216 안으로 줄이고 흑백으로 바꿔 책을 작게; MOBI, AZW3는 Calibre로 한 번 왕복하며 줄어드는 양이 적으면 원본 유지 |
| PDF | 텍스트 PDF: 텍스트를 뽑고 머리글, 바닥글, 쪽 번호를 지우고 줄을 문단으로 잇고 책갈피나 제목으로 장을 나눠 EPUB 생성. 스캔 PDF(텍스트 없음)는 확인을 기다리며 만화로 바꿀 수 있음 |
| 만화 | CBZ, CBR, ZIP, RAR, 7Z, PDF, 이미지 폴더, 업로드 때 만화로 지정한 MOBI, AZW3(Calibre 필요)를 모두 CBZ로: 펼침면 나누기, 흰 여백 자르기, 화면 맞춤, 레벨과 감마, 16단계 디더링, 기본 흑백 JPEG([pdf2cbz](https://github.com/bidabrain/pdf2cbz)와 같은 처리); 권 단위 PDF는 책갈피나 목차로 화별 자동 분할 |
| 서재 | 제목, 저자, 표지, 시리즈, 화 수정; 수정 내용은 파일에도 기록(EPUB, MOBI, AZW3는 Calibre, CBZ는 ComicInfo.xml); 시리즈 전체 이름 바꾸기와 삭제 |
| OPDS 1.2 | 최근 추가, 책(제목별, 저자별), 만화(시리즈별), 검색; 한 페이지 50개(Treader는 최대 60개), 짧은 링크, 표지와 썸네일 |
| 접근 | 패널 비밀번호 하나, OPDS용 별도 비밀번호(없어도 됨); Cloudflare Tunnel 내장, 패널과 `/opds`가 한 도메인 |
| 만화 다운로드(선택) | WEBTOON(과 E-Hentai)에서 검색, 골라 받기, 새 화 구독; 받은 화는 위의 만화 처리를 거쳐 시리즈별로 추가 |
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
      # 선택: 만화 다운로드 소스, 아래 "만화 다운로드" 참고
      - OPDS_LIBRARY_SOURCES=${OPDS_LIBRARY_SOURCES:-}
```

```sh
docker compose up -d
```

한 줄로도 됩니다:

```sh
docker run -d --name opds-library --restart unless-stopped -p 8080:8080 -v "$PWD/data:/data" ghcr.io/bidabrain/opds-library:latest
```

버전을 고정하려면 `latest` 대신 `0.1.0` 같은 버전 번호를 쓰세요. 업그레이드: `docker compose pull && docker compose up -d`. 서재와 설정은 `data/`에 있어 그대로 남습니다.

## Windows 앱 (Docker 없이)

**Treader OPDS书库**는 같은 패널의 Windows 프로그램입니다. 압축만 풀면 되고 Docker, Python, Calibre를 따로 설치할 필요가
없습니다.

1. [최신 Windows용 zip](https://github.com/bidabrain/treader-eink/releases/download/opds-library-windows-latest/treader-opds-library-windows-x64.zip)을 받아(이 링크는 늘 최신 버전이고, 이전 버전은 [Releases](https://github.com/bidabrain/treader-eink/releases?q=opds-library)에 있습니다) 별도 폴더에 풀고 `Treader OPDS书库.exe`를
   더블클릭합니다. 처음 실행할 때 Windows 방화벽이 물으면 개인 네트워크에서 허용하세요. 코드 서명이 없어 SmartScreen이
   "알 수 없는 게시자"라고 하면 추가 정보 › 실행을 누릅니다.
2. 웹 패널과 똑같이 동작하는 별도 창이 열리며 로그인은 필요 없습니다. 창 위쪽에 LAN 서재 주소
   (`http://<이 PC의 LAN IP>:8080/opds`)가 늘 표시되고, 누르면 복사되니 Treader에 입력하세요.
3. 창을 닫으면 트레이로 숨을 뿐 서재는 계속 동작합니다. 멈추려면 트레이 아이콘에서 '종료'를 고르세요. exe를 다시 실행하면
   창이 다시 나타납니다.
4. 설정 › 시작: "Windows에 로그인하면 자동 시작", "시작할 때 창을 열지 않고 트레이에만 표시".

Docker 이미지와 다른 점:

- 기능은 같습니다(업로드, 변환, OPDS, WEBTOON 다운로드와 구독). E-Hentai와 Cloudflare 터널은 없습니다.
- 데이터는 모두 exe 옆 `data\`에 있어 폴더째 옮기면 됩니다. 폴더에 쓸 수 없으면(예: `C:\Program Files` 아래)
  `%LOCALAPPDATA%\Treader OPDS书库`에 저장합니다.
- 패널 비밀번호는 선택입니다. 없으면 이 PC의 창에서만 서재를 관리할 수 있고 LAN의 다른 컴퓨터는 패널을 열 수 없습니다(OPDS
  서재에는 영향 없음). 다른 곳에서 관리하려면 설정 › 패널 비밀번호에서 설정하세요.
- `calibre\`에는 Calibre의 명령줄 부분(GPLv3, `ebook-meta`, `ebook-convert`와 필요한 라이브러리만)이 들어 있어 MOBI,
  AZW3 처리에 씁니다.

## 처음 쓰기

1. `http://<NAS 주소>:8080`을 열고 패널 비밀번호를 정합니다.
2. 업로드 페이지에 파일이나 폴더를 통째로 끌어다 놓습니다. 만화 이미지 폴더를 `시리즈/1화/이미지`처럼 두면 시리즈와 화를 알아서 인식합니다. 만화 시리즈 이름을 적으면 이번에 올린 만화는 모두 그 시리즈로 들어가며(파일 하나만 올려도 같음), 화 번호는 파일 이름에서 찾고 없으면 시리즈의 마지막 화 다음으로 붙습니다.
   MOBI, AZW3는 기본으로 책입니다. "MOBI, AZW3를 만화로 보고 CBZ로 변환"을 체크하면 안의 이미지를 꺼내 CBZ로 만듭니다. 체크했는데 이미지가 거의 없고 글이 많으면 작업이 멈추고 책으로 보인다고 알려 주며, "책으로 추가"나 "그래도 만화로 변환"을 고를 수 있습니다.
3. 설정 › OPDS 카탈로그에 주소 `http://<주소>:8080/opds`가 나옵니다. 필요하면 OPDS 사용자 이름과 비밀번호를 정합니다.
4. Treader에서: 서재 오른쪽 위의 온라인 소스(또는 설정 › 콘텐츠 소스) › 추가에서 이름, 주소, 사용자 이름과 비밀번호를 넣습니다. 책은 서재로, 만화는 TF 카드의 `comics/`로 받습니다.

## 만화 다운로드(선택)

패널에서 웹사이트의 만화를 바로 받을 수 있습니다. 받은 화는 업로드한 만화와 같은 처리를 거칩니다. CBZ로 바꾸고(세로로 긴 스트립은 먼저 칸 사이 여백에서 화면 높이로 자른 뒤 레벨과 16단계 디더링), ComicInfo(시리즈, 화, 저자, 주소)를 쓰고, 시리즈별로 만화 서재에 넣어 OPDS에 바로 나타납니다. 기본은 꺼져 있고, 꺼져 있으면 패널에 메뉴가 없으며 이 사이트들에 접속하지 않습니다.

### WEBTOON

켜기: `compose.yaml`과 같은 폴더에 `.env` 파일을 만듭니다.

```sh
OPDS_LIBRARY_SOURCES=webtoon
```

그리고 `docker compose up -d`(`docker run`이면 `-e OPDS_LIBRARY_SOURCES=webtoon` 추가). 위쪽 메뉴에 "만화 다운로드"가 생깁니다. 끄려면 그 줄을 지우고 다시 `docker compose up -d`; 이미 받은 만화는 서재에 남습니다.

사용법:

1. 만화 다운로드 › WEBTOON: 언어를 고르고 작품을 검색하거나 작품 링크(`https://www.webtoons.com/…/list?title_no=…`)를 붙여 넣습니다. 검색하지 않으면 랭킹(트렌드, 인기, 오리지널), 요일(월~일 연재), 완결, 장르별로 둘러볼 수 있습니다.
2. 작품을 열고 받을 화를 체크해 "선택한 화 받기", 또는 "전체 받기"; "안 받은 화 선택"은 아직 받지 않은 화를 한 번에 체크합니다.
3. "새 화 구독": 몇 시간마다(설정 › 만화 다운로드, 기본 6시간) 확인해 새 화가 나오면 자동으로 받아 서재에 넣습니다. "이미 나온 화도 모두 받기"를 체크하면 지금 있는 화도 함께 대기열에 넣습니다.
4. 만화 다운로드 › 다운로드 대기열에서 진행 상황을 봅니다. 대기 중이거나 받는 중인 화는 취소할 수 있고(받는 중인 화는 다음 이미지 전에 멈춤), 실패한 화는 다시 시도할 수 있습니다. 받은 화는 서재 › 만화에 있으며 시리즈 이름은 작품 이름, 각 화 이름은 "작품 이름 第001话"이고 ComicInfo에 그 화의 제목도 들어갑니다.

참고:

- 웹에 공개된 무료 화만 받습니다. 로그인하지 않으며 유료나 미리 보기 화는 받지 않습니다. 요청은 한 번에 하나씩, 이미지 사이에 0.4~1.2초를 무작위로 쉽니다. 이미지 서버가 `Referer`를 요구하며 패널이 붙여 보냅니다.
- 설정 › 만화 처리의 값은 받은 화에도 적용됩니다. 세로 스트립은 흰 여백을 자르거나 펼침면으로 나누지 않고 왼쪽에서 오른쪽으로 읽습니다.
- 개인용으로만 쓰고 WEBTOON 이용 약관을 지켜 주세요.

### E-Hentai

성인의 개인용으로만 쓰세요. 켜기: `.env`에 `OPDS_LIBRARY_SOURCES=ehentai`(둘 다 쓰려면 `webtoon,ehentai`)를 쓰고 `docker compose up -d`.

- 만화 다운로드 › E-Hentai: 키워드로 검색(비워 두면 최신 업로드)하거나 갤러리 링크(`https://e-hentai.org/g/<gid>/<token>/`)를 붙여 넣고 갤러리를 열어 받습니다. 갤러리 하나는 "한 화당 이미지 수"(기본 80)씩 여러 화로 나눠 추가하며, 한 화뿐이면 단권으로 추가합니다. 갤러리가 세로 스트립이면(이미지 높이/너비 비율의 중앙값이 2 초과) 자동으로 알아보고 WEBTOON처럼 페이지로 자르며, 이미지를 한 화면에 통째로 줄이지 않습니다.
- 로그인은 선택입니다. 설정 › 만화 다운로드에 브라우저의 e-hentai.org 쿠키 `ipb_member_id`, `ipb_pass_hash`를 넣거나 `compose.yaml`의 `environment`에 `- EH_MEMBER_ID=…`, `- EH_PASS_HASH=…`를 추가합니다(환경 변수가 우선). 로그인하면 이미지 한도가 늘고, 사이트를 exhentai.org(또는 `EH_SITE=ex`)로 고르면 ExHentai에서 받습니다. 쿠키는 e-hentai.org / exhentai.org에만 보내며 패널에 다시 표시하지 않습니다.
- 이미지 한도를 다 쓰거나(509) 서버 IP가 잠시 차단되거나 ExHentai에 로그인되지 않으면 그 화는 실패로 표시되고 E-Hentai 대기열은 10분 동안 멈추며 WEBTOON은 계속 받습니다. 한도가 돌아오면 다운로드 대기열에서 다시 시도하세요.
- 요청은 한 번에 하나씩, 이미지 사이에 1~2.5초를 무작위로 쉽니다. 줄이지 마세요. 사이트 약관과 현지 법을 지켜 주세요.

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
| `OPDS_LIBRARY_SOURCES` | 켤 만화 다운로드 소스, 쉼표로 구분: `webtoon`, `ehentai`; 기본은 꺼짐 |
| `EH_MEMBER_ID`, `EH_PASS_HASH`, `EH_SITE` | E-Hentai 로그인 쿠키와 사이트(`e` 또는 `ex`), 선택; 설정하면 패널의 같은 설정보다 우선 |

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
  --entrypoint sh opds-library:dev -c "pip install -q pytest && python -m pytest -q tests"
# Treader 펌웨어의 OPDS 파서로 그 페이지들을 확인 (gcc 필요)
tools/treader_check.sh ../feeds
# 화면 문자열의 영어, 한국어 대응
python tools/i18n_check.py
```

화면 문자열은 `t("中文")`로 쓰고 영어와 한국어는 `app/i18n/en.json`, `ko.json`에 있습니다. `app/convert/autosplit.py`는 pdf2cbz에서 그대로 가져왔습니다.

CI(`.github/workflows/opds-library.yml`)는 `opds-library/`가 바뀌면 이 검사를 돌립니다. `main`에 푸시하면 amd64와 arm64 이미지를 만들어 `ghcr.io/<소유자>/opds-library`에 올리며, 태그는 `latest`, `VERSION`의 버전 번호(이미 올린 버전은 덮어쓰지 않음), 커밋 짧은 해시입니다. 새 버전은 `VERSION`을 올리면 됩니다.

## 라이선스

Apache-2.0. 이미지 안의 Calibre(GPL-3.0)와 cloudflared(Apache-2.0)는 명령줄로 호출하는 별도 프로그램입니다.
