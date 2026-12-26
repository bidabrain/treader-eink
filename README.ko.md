[中文](README.md) | [English](README.en.md) | **한국어**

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

**Treader는 Read Pico와 Metalio E-Ink4-Plus용 전자잉크 로컬 독서 펌웨어입니다**: TXT / EPUB / MOBI 서재, CBZ 만화, Wi-Fi와 USB 책 전송, 잠금 화면 배경화면과 오늘의 타로, 온라인 업데이트까지 모두 4.7인치 16단계 그레이 전자잉크 화면에 맞춰 새로 설계했습니다.

MindReset 공식 [Read Pico 예제 펌웨어](https://github.com/MindReset/read_pico_firmware)를 바탕으로, 데모 페이지를 완전한 독서 시스템으로 바꿨습니다.

> 펌웨어 하나에 중국어, English, 한국어 세 가지 화면 언어가 들어 있습니다.

> **Treader 2.0은 로컬 독서만 다룹니다.** 1.x에 있던 토마토 소설, 서점, WeRead(微信读书), RedNote(小红书), 웨이보, X, Hupu, WEBTOON, 인증기, WebDAV 동기화는 2.0에서 모두 빠졌고, 온라인 콘텐츠는 별도 프로젝트인 TreaderOS가 맡습니다. 1.x는 [`treader-1.x`](https://github.com/bidabrain/treader-eink/tree/treader-1.x) 브랜치에 보관되어 있습니다(마지막 릴리스 1.2.21). 1.x 기기의 온라인 업데이트는 1.2.21에 머물며 2.0으로 자동으로 넘어가지 않습니다.

> ⚠️ 비공식 펌웨어이며 MindReset과 관계가 없습니다. 플래싱 전에 원래 펌웨어를 백업하세요.

## 기능

**독서**
- 서재: SD 카드 `books/`의 TXT, EPUB, MOBI, AZW3를 목록 또는 표지 그리드로 보여 주고(오른쪽 위에서 전환), 제목순이나 최근 읽은 순으로 정렬하며, 병음 첫 글자나 한글 초성으로 검색하고 여러 권을 한꺼번에 관리할 수 있습니다. TXT는 UTF-8, GBK, CP949(한국어), UTF-16을 인식합니다
- 이미지 표지: EPUB, MOBI / AZW3에 들어 있는 표지를 서재와 잠금 화면에 표시합니다
- MOBI / AZW3: 구형 MOBI와 KF8 모두 열리며, 목차, 삽화, 각주, 스타일은 EPUB과 같습니다. DRM이 걸린 책은 열리지 않습니다
- 리더: 목차, 글자 크기, 책마다 진도 기억. 레이아웃에서 줄 간격, 문단 간격, 여백, 첫 줄 들여쓰기, 줄마다 밑줄, 빈 줄 건너뛰기를 조정할 수 있습니다. 본문은 언어에 맞게 줄을 나누고(중국어는 행두·행말 금칙, 영어와 한국어는 공백에서 나눔) 양쪽 정렬합니다. EPUB은 책의 스타일을 따릅니다: 제목, 굵게, 기울임, 위·아래 첨자, 가운데·오른쪽 정렬, 인용과 목록 들여쓰기, 구분선, 페이지 나눔, 문장 속 작은 그림은 글자와 함께, 옆으로 붙은 그림은 글이 둘러 가도록 배치하고, 각주는 눌러서 팝업으로 보고, 그림은 확대해서 볼 수 있습니다. 화면을 눌러 넘기는 영역은 좌우, 가운데·아래, 아무 곳 중에서 고를 수 있습니다. 툴바에서 이전 / 다음 장으로 바로 이동합니다. 페이지 넘김은 부분 DU 빠른 새로고침, 주기적인 GC16으로 회색 배경을 정리하고, 가운데 키를 길게 누르면 전체 화면을 새로고침합니다
- 자동 페이지 넘김: 독서와 만화 툴바에서 켤 수 있으며 3~30초, 3초 단위입니다. 화면을 건드리면 시간을 다시 재고, 마지막 페이지에서 멈추며, 그동안 자동 잠금은 하지 않습니다
- 독서 홈: 부팅하면 먼저 여기로 옵니다. 큰 시계와 이번 주 요일, “이어 읽기” 카드(누르면 읽던 곳부터), 독서 통계(이번 주 7일 막대), 최근 읽은 책 표지가 있습니다. 통계를 누르면 상세 페이지에서 오늘 읽은 분, 연속 일수, 이번 달 시간, 이번 달 완독 권수, 누적 시간, 올해 히트맵, 가장 오래 읽은 책을 볼 수 있습니다. 아래 탭은 독서, 서재, 만화, 설정 네 칸으로 고정입니다
- 독서 통계는 책이나 만화 리더가 열려 있고 페이지를 넘기거나 화면을 누를 때만 셉니다. 3분 동안 조작이 없으면 세지 않고, 잠금 화면과 절전도 세지 않습니다. SD 카드 `.treader/stats.bin`에 기록하며 카드가 없으면 기록하지 않습니다. 시계가 맞춰지지 않았을 때는 누적 시간만 늘고 날짜별로는 기록하지 않습니다
- 온라인 소스(OPDS): 서재 오른쪽 위나 “설정 → 콘텐츠 소스”에서 Calibre, Kavita, Komga, Project Gutenberg 등 OPDS 카탈로그를 추가하고, 단계별로 둘러보고 검색해 EPUB, AZW3, MOBI, TXT를 서재로 내려받습니다. 계정은 SD 카드에 암호화해 저장합니다
- 판체 소설(판체판 펌웨어): 검색, 순위 보기, TXT를 서재로 받기, 업데이트 확인. 직접 설치한 Tomato-Novel-Downloader나 기본 서버를 씁니다. 판체판은 일반판과 함께 배포되고 파일 이름에 `fanqie-`가 붙으며, 온라인 업데이트는 같은 에디션끼리만 됩니다
- 길게 눌러 단어 찾기: “설정 → 콘텐츠 소스 → 사전”에서 켜면 읽다가 단어를 길게 눌러 뜻을 바로 볼 수 있습니다. 인터넷 없이 작동하고 중국어·영어·한국어 책을 지원하며, 사전은 StarDict 형식입니다. SD 카드 템플릿에 영중, 영한, 중영, 한영 사전 네 개가 들어 있습니다
- 1.x에서 토마토나 WeRead로 받은 책이 `books/`에 남아 있으면 일반 TXT / EPUB으로 열립니다

**만화**

- 서재와 따로 관리합니다: SD 카드 `comics/`의 CBZ로, 하위 폴더 하나가 한 시리즈(화는 파일 이름의 자연 정렬), CBZ 하나는 단권입니다
- 표지 그리드, “이어 보기”, 시리즈의 화 목록. 한 화면에 한 페이지, 좌우를 누르거나 밀어서 넘기고, 한 화가 끝나면 다음 화로 자동으로 이어지며, 오른쪽에서 왼쪽으로 읽기로 바꿀 수 있습니다
- 책 전송 웹 페이지로 올릴 때 휴대폰 브라우저가 먼저 각 페이지를 화면 크기의 그레이스케일 JPEG로 바꿉니다(WebP, PNG도 가능, 긴 세로 스크롤 만화는 화면 단위로 자름). 크기가 원본의 약 1/5이 되어 기기에서 빠르게 넘어갑니다
- 만화마다 읽은 페이지와 넘김 방향을 기억하며, 길게 누르면 진도를 지우거나 삭제할 수 있습니다

**책 전송**
- Wi-Fi 전송: 기기 핫스팟이나 기존 Wi-Fi로 브라우저에서 책, 글꼴, 만화를 올립니다
- USB 전송: 케이블로 컴퓨터에 연결하면 SD 카드를 USB 드라이브처럼 바로 복사할 수 있습니다. 전송 중에는 기기가 멈추고 끝나면 재시작합니다. 평소에는 케이블이 그대로 시리얼 포트라서 플래싱도 평소처럼 됩니다
- 책 전송과 만화 업로드는 SD 카드에 여유 공간(100 MB와 카드 용량의 5% 중 큰 쪽)을 남겨 카드가 가득 차지 않게 합니다

**잠금 화면**
- 책 카드(읽고 있는 책과 진도) 또는 SD 카드 `wallpapers/`의 배경화면. 설정에서 이미지를 고르고, 전체 화면으로 미리 보고, 삭제할 수 있으며, 휴대폰 브라우저로 올릴 수도 있습니다(화면 크기의 그레이스케일 이미지로 자동 축소)
- 오늘의 타로: 배경화면을 설정하면 잠금 화면 아래쪽에 오늘의 타로 카드가 떠 있습니다(카드 그림, 이름, 정·역방향, 키워드, 오늘의 메시지와 조언). 카드 의미는 내장되어 있어 네트워크가 필요 없고, 같은 기기에서는 하루 종일 같은 카드이며, 설정에서 끌 수 있습니다
- 자동 잠금: 1, 2, 5, 10분 또는 안 함. 잠금 비밀번호: 숫자 4자리, 기본은 꺼짐이며, 켜면 부팅할 때와 잠금을 풀 때마다 입력해야 합니다

**시스템**
- 설정 홈은 한 줄에 한 항목입니다: 디스플레이 및 읽기, 언어, 배경화면, 책 전송, 온라인 업데이트, Wi-Fi, 프록시, 콘텐츠 소스, 저장 공간, 전원 및 기기
- Wi-Fi는 여러 네트워크를 저장해 휴대폰처럼 한 번 눌러 연결합니다. 지금 네트워크에 연결이 안 되면 저장된 다른 네트워크를 차례로 시도합니다
- 랜 프록시(설정 → 프록시): 켜면 온라인 업데이트 등 네트워크 연결이 랜의 SOCKS5 또는 HTTP 프록시를 거칩니다. 랜 주소는 직접 연결하고 시간 동기화는 프록시를 거치지 않습니다. 자세한 내용은 [docs/TREADER.md](docs/TREADER.md#局域网代理--lan-proxy)를 보세요
- 화면 크기: 보통 / 크게 / 아주 크게(100% / 115% / 130%), 안드로이드처럼 글자, 아이콘, 버튼을 키웁니다. 독서 본문 글자 크기는 따로 정하며, 글자 진하기도 조정할 수 있습니다
- 입력기는 화면 언어를 따릅니다: 중국어 화면은 전체 병음(오프라인 사전은 SD 카드에)과 영어, 한국어 화면은 한글 두벌식과 영어, 영어 화면은 영어만입니다. 모두 숫자·기호로 전환할 수 있습니다
- SD 카드 관리: 상태, 다시 마운트, 두 번 확인하는 포맷(포맷 뒤 폴더를 자동으로 만듦)
- 카드를 빼도 기기가 멈추지 않고, 다시 꽂으면 자동으로 마운트합니다. **책, 이미지, 캐시는 SD 카드에만 저장**하며 시스템 flash에는 펌웨어와 설정만 둡니다
- 온라인 업데이트: “Treader 정보 → 시스템 업데이트”에서 GitHub의 최신 버전을 확인합니다. 먼저 SD 카드에 내려받고(끊겨도 이어받기 가능) 검증을 통과해야 씁니다
- SD 카드 업데이트: 새 펌웨어를 `update/`에 넣고 “Treader 정보”에서 업데이트합니다. 7 MB 앱 슬롯이 두 개 있어 새 펌웨어가 부팅하지 못하면 이전 버전으로 자동 복귀합니다
- 시간과 시간대: 기본은 자동 시간 설정(온라인일 때 SNTP로 동기화), 베이징 시간입니다. 자동 시간 설정을 끄고 직접 맞추거나, 도쿄, 런던, 뉴욕 등 십여 개 시간대로 바꿀 수 있습니다. 시간은 전원 관리 칩의 RTC에 저장되어 전원이 끊겨도 유지됩니다
- 네트워크 연결이 실패하면 구체적인 원인(Wi-Fi, DNS, HTTPS, 시간 초과, HTTP 상태)을 알려 줍니다. [네트워크 문제 해결](#네트워크-문제-해결)을 보세요

## 화면 미리 보기

펌웨어의 실제 화면 코드로 컴퓨터에서 기기 픽셀 크기(684×1216)로 그린 스크린샷입니다(`tools/page_render`). 내용은 데모 데이터이며, 이미지 표지와 사진은 회색 그러데이션으로 표시했습니다.

**서재와 독서**

![서재와 독서](docs/images/ko/screens-reading.png)

**만화와 책 전송**

![만화와 책 전송](docs/images/ko/screens-comics.png)

**설정과 화면 크기**

![설정과 화면 크기](docs/images/ko/screens-settings.png)

**자동 잠금과 잠금 비밀번호**

![자동 잠금과 잠금 비밀번호](docs/images/ko/screens-lock.png)

더 많은 화면은 [프로젝트 페이지](https://bidabrain.github.io/treader-eink/ko/#highlights)에서 볼 수 있습니다. Read Pico와 Metalio 모두 있습니다.

## 하드웨어

| 항목 | Read Pico | Metalio E-Ink4-Plus |
| --- | --- | --- |
| 기기 | Read Pico (RDP-G01-W) | Metalio E-Ink4-Plus |
| SoC | ESP32-S3, 16 MB flash, 8 MB PSRAM | ESP32-S31, 16 MB flash, 16 MB PSRAM |
| 화면 | 4.7인치 전자잉크, 1216 × 684, 16단계 그레이, 터치 | 같음, 냉온 두 채널 프런트라이트 추가 |
| 키 | 화면 아래 세 키, 전원 키 | 베젤의 터치 키 셋, 전원 키, 볼륨 키(페이지 넘김), BOOT 키(프런트라이트) |
| 저장소 | SD 카드(FAT32, 책과 리소스를 모두 여기에 둠) | 같음 |
| 배포 파일 | `treader-<버전>-…` | `treader-metalio-<버전>-…`(SD 카드 파일 공통) |

전체 하드웨어 표, 핀 배치, 하위 구성 요소는 공식 펌웨어의 원본 설명서를 보세요: [docs/official/README.zh-CN.md](docs/official/README.zh-CN.md).

**Metalio E-Ink4-Plus**: Treader에는 Metalio E-Ink4-Plus(ESP32-S31, 같은 4.7인치 684×1216 화면)용 펌웨어도 있습니다. 화면은 Read Pico와 같고 프런트라이트와 볼륨 키 넘김이 더해집니다. 보드 코드는 Metalio 실기기에서 검증된 TreaderOS에서 가져왔고, Treader 자체도 Metalio 실기기에서 설치해 시험했습니다. 배포 파일은 `treader-metalio-<버전>-full.bin` / `-upgrade.bin`(SD 카드 파일은 공통)이고, 온라인 업데이트는 자기 보드의 패키지만 받습니다. 설치 페이지에서 기기를 고른 뒤 설치하세요. **처음 설치하기 전에 그 페이지의 “플래시 백업”을 먼저** 하세요. 순정 펌웨어로 돌아가는 유일한 방법이며, 플래시 전체 지우기는 하지 마세요(순정 보정 데이터가 지워집니다). 직접 빌드: `python tools/build_board.py metalio-e-ink4-plus`, [docs/BOARDS.md](docs/BOARDS.md) 참고.

## 빠른 시작

### 1. SD 카드 준비

FAT32로 포맷하고 저장소의 [`sdcard/`](sdcard/README.md) 폴더 안 **모든 내용**을 카드 루트에 복사하면 구성이 끝납니다. 저장소 전체를 내려받기 싫다면 [Releases](https://github.com/bidabrain/treader-eink/releases/tag/treader2-latest)의 `treader-<version>-sdcard.zip`이 같은 내용입니다. 압축을 풀고 안의 내용을 모두 복사하세요(플래싱 웹 페이지에도 “SD card files” 버튼이 있습니다):

| 카드 경로 | 출처 | 설명 |
| --- | --- | --- |
| `fonts/` | 저장소 `sdcard/fonts/` | 기본 글꼴 Resource Han Rounded(중국어·영어·한국어 전체, 29 MB), **필수**. 없으면 책 제목과 본문에 빠진 글자가 생깁니다. ChillDuanSans와 Noto Sans CJK도 골라 쓸 수 있습니다. 내 TTF 글꼴도 여기에 넣습니다 |
| `ime/` | 저장소 `sdcard/ime/` | 병음 사전(약 1 MB), 중국어를 입력하려면 필수 |
| `dict/` | 저장소 `sdcard/dict/` | StarDict 사전(약 50 MB), 단어 찾기를 쓸 때만 필요. 다른 사전은 압축을 풀어 하나씩 폴더로 넣으세요 |
| `books/` | 직접 넣거나 웹 업로드 | TXT, EPUB, MOBI, AZW3 |
| `comics/` | 직접 넣거나 웹 업로드 | CBZ 만화. 한 작품의 여러 화는 같은 하위 폴더에 넣습니다. 웹 업로드는 자동 변환되고, 직접 복사하는 파일은 JPEG / PNG 이미지여야 합니다 |
| `wallpapers/` | 직접 넣거나 웹 업로드 | 잠금 화면 배경화면, JPG/PNG, 한 장에 2 MB 이하, 684×1216 세로 이미지 권장 |
| `update/` | 직접 넣기 | SD 카드 업데이트용 펌웨어. 온라인 업데이트 패키지도 먼저 여기로 내려받습니다 |

`.treader/`(책 읽기 진도, 표지, 배경화면, 페이지 캐시. 지우면 책 진도가 사라짐), `comics/.treader/`(만화 진도와 표지), `treader/wifi/`(저장된 Wi-Fi, 암호화), `treader/opds/`(온라인 소스, 암호화), 판체판의 `treader/fanqie/`(서버 설정, 암호화)는 기기가 직접 만듭니다. Treader가 이미 설치되어 있다면 “설정 → 전원 및 기기 → SD 카드”에서 포맷해도 위 폴더를 만들어 줍니다.

1.x에서 쓰던 카드에는 `tomato/`, `hupu/`, `rednote/`, `weibo/`, `x/`, `webtoon/`, `weixin/`, `treader/totp/`, `.treader/cache/`, `.treader/trash/`가 남아 있을 수 있습니다. 2.0은 더 이상 쓰지 않으므로 컴퓨터에서 통째로 지워도 됩니다.

### 2. 빌드

[ESP-IDF v6.1](https://docs.espressif.com/projects/esp-idf/)이 필요합니다:

```bash
idf.py set-target esp32s3
idf.py build
```

**직접 빌드하기 싫다면**: GitHub Actions가 펌웨어가 바뀔 때마다 자동으로 빌드해 [Releases](https://github.com/bidabrain/treader-eink/releases)에 올립니다. “최신 빌드”(`treader2-latest`)는 언제나 최신이고, 새 버전 번호마다 `treader-v<version>`도 따로 생깁니다. 실제 기기와 같은 설정이라 바로 플래싱할 수 있습니다. `treader-<version>-full.bin`은 처음 플래싱하거나 파티션 테이블이 바뀔 때, `treader-<version>-upgrade.bin`은 업그레이드할 때 쓰고, `treader-<version>-sdcard.zip`은 처음 플래싱할 때 SD 카드에 넣을 글꼴과 병음 사전입니다. 플래싱 웹 페이지에도 다운로드 버튼이 있습니다.

**화면 언어**: 2.0부터 펌웨어 하나에 중국어, English, 한국어 세 가지 화면이 들어 있습니다. 첫 부팅 때 고르고 나중에 설정 › 언어에서 바꿀 수 있으며, 책 전송과 배경화면 업로드 웹 페이지도 함께 바뀝니다. 화면 문구 대조표는 `i18n/ui.tsv`이고, 한글 글자 모양은 내장 한글 글꼴(`main/assets/builtin_ko.ttf`, Resource Han Rounded, SIL OFL 1.1)에서 옵니다. 1.x의 `-en` 영어판은 더 이상 따로 배포하지 않습니다.

### 3. 플래싱

**방법 A: 웹으로 플래싱(도구 설치 불필요)**

컴퓨터의 Chrome이나 Edge로 [설치 페이지](https://bidabrain.github.io/treader-eink/flash.html)를 열고, 직접 빌드한 `build/treader-full.bin`(또는 내려받은 `treader-<version>-full.bin`)을 끌어다 놓은 뒤 “Upgrade” 또는 “Full install”을 고르고 기기를 연결해 시작합니다. 펌웨어는 컴퓨터에서만 읽고 업로드하지 않습니다. 웹 페이지는 주소별로 나눠 쓰고 기본적으로 설정 영역을 건드리지 않아 Wi-Fi 등 설정이 유지됩니다. 웹 페이지 소스는 [`site/`](site/flash.html)에 있고, 소개 페이지의 기기 그림은 `tools/page_render/compose_site.py`가 데모 렌더에서 만듭니다.

**방법 B: 명령줄**

USB-C로 기기를 연결합니다. 처음 플래싱하기 전에 원래 펌웨어를 백업하세요(전체 16 MB):

```bash
python -m esptool --port COM5 read-flash 0 0x1000000 pico-backup.bin
```

플래싱하고 로그 보기(`Ctrl+]`로 종료):

```bash
idf.py -p COM5 flash monitor
```

- 공식 출고 펌웨어에서 업그레이드할 때는 지울 필요가 없고 Wi-Fi 등 설정이 유지됩니다. 다른 서드파티 펌웨어에서 바꿀 때는 먼저 칩 전체를 지우세요: `idf.py -p COM5 erase-flash flash monitor`.
- **esptool로 병합 이미지(`merge-bin`으로 만든 단일 파일)를 0x0부터 통째로 쓰지 마세요**: 중간의 빈 공간이 설정 파티션(NVS)을 덮어써 Wi-Fi 등 설정(1.2.21 이전 버전은 읽기 진도까지)이 지워지고, 부팅 선택 영역도 초기화되지 않습니다. 명령줄에서는 `idf.py flash`를 쓰세요(`ota_data_initial.bin`도 함께 씁니다). 병합 이미지는 나눠서 쓰는 웹 플래싱에 맡기세요.
- Read Pico에는 **BOOT 버튼이 없고**, 아무 키도 누를 필요가 없습니다: 플래싱 도구가 USB로 기기를 다운로드 모드로 자동 전환합니다. Metalio도 플래싱 도구가 USB로 다운로드 모드로 전환합니다. 처음 설치하기 전에 플래시 전체를 백업하고, 플래시 전체 지우기는 하지 마세요(위 하드웨어 절 참고). 기기는 먼저 켜져 있어야 합니다(잠금 화면에서 “전원 끄기”를 고르면 USB가 동작하지 않습니다).
- 연결이 안 되면 차례로 시도하세요: 데이터 전송이 되는 다른 케이블(공식 권장은 USB-A to C), 시리얼 포트를 쓰는 프로그램 닫기(시리얼 모니터, 다른 플래싱 페이지), USB 뽑았다 다시 꽂기, 기기를 절전시켰다 한 번 깨우거나 껐다 켜기. Windows에서는 포트를 `\\.\COM5`가 아니라 `COM5`로 쓰세요.

병합 이미지는 이렇게 만듭니다(웹 플래싱용):

```bash
cd build
python -m esptool --chip esp32s3 merge-bin -o treader-full.bin --flash-mode dio --flash-freq 80m --flash-size 16MB 0x0 bootloader/bootloader.bin 0x8000 partition_table/partition-table.bin 0x10000 Read_Pico.bin
```

### 이후 업데이트: 온라인 또는 SD 카드

Treader를 설치한 뒤에는 컴퓨터가 필요 없습니다. 두 방법 모두 시스템 업데이트 페이지에 있습니다. 설정 첫 화면의 “온라인 업데이트”를 누르거나, 설정 → 전원 및 기기 → Treader 정보 → “버전” 줄을 누르세요.

**온라인 업데이트**(GitHub의 공개 릴리스):

1. “업데이트 확인”을 누릅니다. 기기가 저장된 Wi-Fi에 연결해 GitHub “최신 빌드”(`treader2-latest`)의 버전 번호를 읽습니다.
2. 온라인 버전이 더 새로우면 “새 버전 x.y.z”가 보이고, “받고 업데이트”를 누릅니다. 같은 버전이면 “최신 버전이에요”가 보이며 필요하면 “다시 설치”를 누를 수 있습니다. 현재 버전이 더 새로우면(직접 빌드한 경우) 아무것도 제안하지 않습니다.
3. 업데이트 패키지는 진행 막대와 함께 먼저 SD 카드 `update/`로 내려받습니다. 네트워크가 끊기면 자동으로 이어받고, 페이지를 나갔다 돌아오면 버튼이 “다운로드 계속”으로 바뀝니다. 크기와 SHA-256이 모두 맞아야 쓰고 자동으로 재시작하며, 새 버전이 뜨면 내려받은 패키지는 자동으로 지웁니다.

SD 카드가 꽂혀 있어야 합니다(패키지를 둘 여유 공간 필요).

**SD 카드 업데이트**(직접 빌드한 펌웨어):

1. `CMakeLists.txt`의 `PROJECT_VER`를 바꾸고(기기에서 새것과 옛것을 구분하기 위해) 빌드합니다.
2. `build/Read_Pico.bin`(또는 `treader-full.bin`)을 SD 카드의 `update/` 폴더에 복사합니다.
3. 시스템 업데이트 페이지의 “SD 카드 업데이트” 목록에서 파일을 고르고 → 업데이트 시작.

쓰기는 약 1분 걸리고 끝나면 자동으로 재시작합니다. 설정, 진도, 책은 모두 유지됩니다. 배터리가 30% 미만이고 충전 중이 아니면 업데이트할 수 없습니다. 새 펌웨어는 다른 앱 슬롯에 쓰며, 부팅하지 못하면 현재 버전으로 자동 복귀합니다.

### 4. 첫 부팅

1. SD 카드를 꽂고 전원을 켜서 화면 언어를 고르고 사용 안내를 따라갑니다(건너뛸 수 있고, 나중에 설정 → 전원 및 기기 → 사용 안내에서 다시 볼 수 있습니다). 끝나면 독서 홈으로 들어갑니다.
2. 본문은 기본으로 카드의 Resource Han Rounded를 씁니다. 바꾸려면 설정 → 디스플레이 및 읽기 → 글꼴로 갑니다.
3. 설정 → Wi-Fi에서 2.4 GHz 네트워크에 연결합니다(온라인 업데이트와 자동 시간 설정에 필요). 처음 온라인이 될 때 시계도 맞춥니다.
4. 설정 → 책 전송 → Wi-Fi 전송으로 휴대폰이나 컴퓨터 브라우저에서 기기로 책을 보냅니다. 또는 USB 전송으로 SD 카드를 USB 드라이브처럼 바로 복사합니다.

### SD 카드 교체

이전 카드의 내용을 그대로 새 카드로 옮기면 책, 읽기 진도, 만화 진도, 저장된 Wi-Fi가 모두 따라옵니다. 아래는 Mac 기준입니다.

**1. 새 카드를 FAT32로 포맷**(펌웨어는 exFAT를 읽지 못합니다. 64 GB 이상 새 카드는 대개 exFAT로 출고되므로 다시 포맷해야 합니다). 가장 쉬운 방법은 새 카드를 기기에 꽂고 설정 › 저장 공간에서 포맷하는 것입니다. 할당 단위를 32 KB로 하려면(큰 파일 읽기·쓰기가 빠름) 컴퓨터에서 포맷합니다:

```
diskutil list                                              # find the new card by its size, e.g. /dev/disk4; make sure it is the right one
diskutil eraseDisk FAT32 PICO MBRFormat /dev/disk4         # whole card as FAT32, volume name PICO
diskutil unmount /dev/disk4s1
sudo newfs_msdos -F 32 -c 64 -v PICO /dev/rdisk4s1         # 64 sectors per cluster = 32 KB
diskutil mount /dev/disk4s1
```

> ⚠️ 디스크 번호를 잘못 넣으면 그 디스크가 지워지고 되돌릴 수 없습니다. 확실하지 않으면 디스크 유틸리티나 [SD Card Formatter](https://www.sdcard.org/downloads/formatter/)(FAT32 선택)를 쓰세요. Windows 기본 포맷으로는 32 GB 넘는 카드를 FAT32로 만들 수 없으니 SD Card Formatter를 쓰세요.

**2. 숨김 폴더까지 모두 복사**(`.treader/` 등은 숨김이라 Finder에서 전체 선택하면 빠집니다):

```
rsync -a --exclude='.Spotlight-V100' --exclude='.fseventsd' --exclude='.Trashes' /Volumes/OLD_CARD/ /Volumes/PICO/
```

**3. macOS가 만든 `._` 파일 지우기**(Mac이 FAT 카드에 쓰면 `._book.txt` 같은 부속 파일이 생기는데, 서재가 이를 책으로 보여 줍니다):

```
dot_clean -m /Volumes/PICO
```

그다음 새 카드를 꺼내 기기에 꽂습니다.

저장된 Wi-Fi는 카드에 암호화되어 있고 키는 **기기 자체**에 있어서, 카드를 바꿔도 같은 기기에서는 그대로 쓸 수 있습니다. 다른 기기에서는 열 수 없습니다. 앱 영역만 쓰는 펌웨어 업그레이드는 이 키를 건드리지 않지만, 웹 플래싱의 “full install / erase all”은 키를 지우므로 그 뒤에는 Wi-Fi에 다시 연결해야 합니다.

## 키

화면 아래 터치 키 세 개와 옆면의 전원 키가 있습니다:

| 키 | 대부분의 페이지 | 읽는 중 |
| --- | --- | --- |
| 왼쪽 | 한 단계 뒤로(네 탭의 첫 화면에서는 동작 없음) | 읽기를 끝내고 서재나 만화 목록으로. 툴바가 열려 있으면 먼저 닫기 |
| 가운데(home) | 짧게 누르면 독서 홈으로. **0.5초 길게 누르면 전체 화면 새로고침**(잔상 제거) | 같음(진행 위치를 먼저 저장). 툴바는 화면 가운데를 눌러 열기 |
| 오른쪽 | 독서 홈, 서재, 만화 서재, 설정 첫 화면에서 네 탭을 차례로 이동(독서 → 서재 → 만화 → 설정 → 독서). 목차와 화 목록에서는 다음 화면 | 다음 페이지(이전 페이지는 밀거나 화면 누르기) |
| 전원 | 짧게 누르면 화면 잠금(설정 → 전원 및 기기 → 절전 및 잠금에서 얕은 절전, 깊은 절전, 전원 끄기 중 선택. 자동 잠금 시간과 4자리 잠금 비밀번호도 같은 페이지). 깨어나지 않으면 10초 눌러 강제로 끄고, 약 1초 길게 눌러 켭니다 | 왼쪽과 같음 |

독서 홈에서 가운데 키를 짧게 누르면 전체 화면을 새로고침합니다. 시스템 업데이트와 자가 점검 페이지에서도 짧게 누르면 새로고침만 해서 진행 중인 작업을 끊지 않습니다.

## 네트워크 문제 해결

기기는 온라인 업데이트, 시간 동기화, Wi-Fi 연결 테스트 때만 네트워크에 연결합니다. 연결에 실패하면 메시지 뒤 괄호 안에 어느 단계에서 막혔는지 나옵니다:

| 메시지의 원인 | 뜻 | 해결 방법 |
| --- | --- | --- |
| Wi-Fi 설정 안 됨 | 아직 네트워크를 설정하지 않음 | 설정 → Wi-Fi |
| 비밀번호가 틀렸거나 신호가 약해요 | Wi-Fi에 연결할 수 없음 | 비밀번호를 확인하세요. 기기는 2.4 GHz만 지원합니다 |
| 연결됐지만 IP를 받지 못했어요 | 라우터가 주소를 주지 않음 | 라우터를 재시작하거나 다른 네트워크를 쓰세요 |
| 전송이 Wi-Fi를 쓰고 있어요 | 책 전송 페이지가 아직 열려 있음 | 책 전송 페이지를 나간 뒤 다시 시도하세요 |
| DNS 조회에 실패했어요 | 라우터와 공용 DNS 모두 주소를 찾지 못함 | 네트워크를 확인하세요. 실패하면 기기가 알리바바 / 텐센트 공용 DNS로 한 번 더 시도합니다 |
| HTTPS 핸드셰이크에 실패했어요 | 인증서를 신뢰할 수 없거나 연결이 방해받음 | 다른 네트워크를 쓰거나 나중에 다시 시도하세요. 설정 → 프록시에서 랜 프록시를 거칠 수도 있습니다 |
| 서버 연결 시간 초과 / 서버에 연결할 수 없어요 errno N | 주소는 받았지만 연결되지 않음 | 중국 본토에서는 GitHub 접속이 불안정할 수 있습니다. 설정 → 프록시에서 랜 프록시를 거치세요 |
| HTTP 403 / 404 등 | GitHub가 거부했거나 찾지 못함 | 나중에 다시 시도하세요 |

Wi-Fi는 중국 채널 규격(1~13)으로 동작합니다. 기기는 IPv4만 씁니다. 컴퓨터에서는 열리는데 기기에서 안 열린다면 컴퓨터가 IPv6, 프록시, 가속 도구를 거치는 경우가 많습니다. 기기도 같은 프록시를 거치게 하려면 설정 → 프록시에 그 주소를 넣으세요.

## Flash 파티션

| 파티션 | 주소 | 크기 | 용도 |
| --- | --- | --- | --- |
| nvs | 0x9000 | 20 KB | 설정, Wi-Fi |
| phy_init | 0xE000 | 4 KB | RF 보정 |
| ota_0 | 0x10000 | 7 MB | 앱 슬롯 1(현재 펌웨어 약 3.5 MB) |
| ota_1 | 0x710000 | 7 MB | 앱 슬롯 2, 온라인 또는 SD 카드 업데이트 때 여기에 씀. 두 슬롯을 번갈아 사용 |
| otadata | 0xE10000 | 8 KB | 어느 슬롯으로 부팅할지 기록 |
| 미할당 | 0xE12000 | 약 1.9 MB | 예비 |

공식 펌웨어와 비교해 NVS 위치는 그대로이므로, 공식 펌웨어나 이전 Treader에서 이 파티션 테이블로 바꿀 때 설정을 유지할 수 있습니다. 다만 “Upgrade”만 해서는 안 되고 “Full install”(새 파티션 테이블을 씀)을 써야 합니다. 책과 이미지는 내장 flash에 두지 않습니다.

## 문서

| 문서 | 내용 |
| --- | --- |
| [docs/TREADER.md](docs/TREADER.md) | Treader 동작 세부, SD 카드 구조, 모듈별 역할, 알려진 제한(중국어) |
| [sdcard/README.md](sdcard/README.md) | SD 카드 템플릿과 글꼴 라이선스 |
| [docs/CHANGELOG.md](docs/CHANGELOG.md) | 버전별 변경 사항 |
| [AGENTS.md](AGENTS.md) | 코드 규칙: 페이지 계약, 주석 스타일, 고정된 제품 결정 |
| [docs/official/](docs/official/README.zh-CN.md) | 공식 예제 펌웨어의 원본 설명서: 하드웨어 표, 핀 배치, 하위 구성 요소 |

## 감사의 말

| 프로젝트 | 용도 |
| --- | --- |
| [MindReset/read_pico_firmware](https://github.com/MindReset/read_pico_firmware) | 공식 예제 펌웨어, Treader의 기반(Apache-2.0) |
| [RickyOS](https://dot.mindreset.tech/docs/read_0/start/rickyos) (Ricky AI Studio, [GitHub](https://github.com/chinoryunqin/RickyOS)) | 시스템 화면 스타일 참고: 상태 표시줄, 아래 탭, 가는 선과 여백의 레이아웃 |
| [Take Easy](https://take-easy.pages.dev/) ([GitHub](https://github.com/takeeasy-cui/take-easy-firmware)) | 기능 아이디어 참고: 잠금 화면 배경화면, 이미지 표지, 웹 플래싱, SD 카드 업데이트 |
| [vroland/epdiy](https://github.com/vroland/epdiy) | 전자잉크 드라이버(LGPL-3.0) |
| [XH View OS For Pico](https://github.com/XHFO/XH-View-OS-For-Pico) | 병음 입력 엔진과 사전 형식(Apache-2.0) |
| jieba, pypinyin | 병음 사전 데이터(MIT) |
| Resource Han Rounded (源样圆体) | 기본 글꼴, 중국어·영어·한국어(SIL OFL-1.1) |
| ChillDuanSans (寒蝉端黑体) | 중국어 글꼴, 내장 화면 글꼴(SIL OFL-1.1) |
| Resource Han Rounded (Cyano Hao, Adobe Source Han Sans 기반) | 내장 한글 서브셋 `main/assets/builtin_ko.ttf`(SIL OFL-1.1, 조건은 `main/assets/builtin_ko-OFL.txt`) |
| [JPEGDEC](https://github.com/bitbank2/JPEGDEC) (BitBank Software) | 일반 베이스라인 JPG 빠른 디코딩, 디코딩하면서 그레이스케일 변환과 축소(Apache-2.0) |
| stb_truetype, stb_image, TJpgDec, cJSON | 글꼴 렌더링, 이미지 디코딩(그 밖의 JPG와 PNG), JSON 파싱 |

RickyOS와 Take Easy는 모두 Read Pico 커뮤니티의 훌륭한 시스템입니다. Treader는 그 디자인과 기능 아이디어만 참고했으며 코드는 전혀 쓰지 않았습니다.

## 라이선스

코드는 업스트림의 [Apache-2.0](LICENSE)을 따릅니다. `drivers/epdiy`는 LGPL-3.0, 글꼴은 SIL OFL-1.1이며, 서드파티 구성 요소는 각자의 라이선스를 따릅니다.

이 프로젝트는 개인 학습과 비상업적 용도로만 사용할 수 있습니다.
