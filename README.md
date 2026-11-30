<p align="center"><img src="assets/icon.png" alt="" width="128"></p>

# DOAXBV for iPhone / iPad (macos-on-ios)

[Dead or Alive Xtreme Beach Volleyball 네이티브 포트](https://github.com/NoRain211/doaxvb-re)(정적 재컴파일)의
**macOS arm64 빌드를 [macos-on-ios](https://github.com/zorrobyte/macos-on-ios-public)로 iOS 앱으로 바꿔**
iPhone과 iPad에서 실행해요. 서명하지 않은 `.ipa`를 만들기 때문에 **LiveContainer**로 설치해요.

> **실험 단계예요.** 빌드 과정은 CI에서 확인하지만, 아직 실제 기기에서 게임을 돌려 보지 않았어요.
> 먼저 게임 없이 만드는 **check 빌드**(아래)로 기기에서 화면·터치·패드·소리가 되는지 확인하는 걸 권해요.

> 이 저장소에는 **게임 파일도, 게임 코드도 없어요.** 직접 가진 **북미(USA)판** 디스크가 필요해요.
> 게임 IPA에는 `default.xbe`에서 만든 코드가 들어가니 **절대 공개된 곳에 올리지 마세요.**

## 어떻게 만들어지나요

| 단계 | 하는 일 |
|---|---|
| 1 | 업스트림(NoRain211/doaxvb-re, 고정 커밋)의 **macOS 빌드를 그대로** 써요: `build_game.sh --imported`가 `default.xbe`에서 게임 코드를 lift하고(레시피와 바이트 단위로 일치 확인) arm64 runner를 컴파일해요. 이 포트가 바꾸는 건 `runner.cpp`의 `main` 이름과 `port/mac_entry.cpp` 한 파일 추가뿐이에요 (`CMAKE_TOOLCHAIN_FILE` 훅, 업스트림 파일은 수정하지 않아요). |
| 2 | macos-on-ios `convert_app.py`가 Mac 앱을 iOS 앱으로 바꿔요: Mach-O를 iOS로 다시 태그하고, `libSystem` 심(경로 리다이렉트, 대소문자 무시, 크래시 위치 로그)을 붙여요. |
| 3 | runner가 쓰는 SDL3는 **같은 릴리스(3.4.16)의 iOS 빌드로 교체**해요. runner는 Cocoa를 직접 쓰지 않고 SDL3 + libSystem + libc++만 링크하므로, macOS SDL3 대신 iOS SDL3(UIKit, Metal, GameController, AVAudioSession)를 넣으면 AppKit 심 없이 네이티브로 돌아가요. 빌드할 때 runner가 부르는 SDL 함수가 iOS SDL3에 모두 있는지 검사해요. |
| 4 | `libDOAXBVPort.dylib`(iOS SDK로 빌드)가 첫 실행 준비(디스크 이미지 풀기·검사), 설정, 로그, 터치 버튼(가상 SDL 게임패드), 백그라운드 정지를 맡아요. |

렌더러는 업스트림의 SDL GPU(Metal) 경로 그대로예요. 게스트 메모리는 64MB라 iOS 메모리 한도에 여유가 있어요.

## GitHub에서 빌드 (Mac 없이)

이 저장소에는 소스만 있어서 공개해도 돼요. `default.xbe`와 만든 게임 앱은 **비공개 저장소**
(이 저장소 이름 + `-private`, 예: `doaxbv-macos-ios-private`)에만 둬요.

1. **비공개 저장소 (한 번만)**: README 하나로 만들고, 태그 `xbe` 릴리스에 `default.xbe`를 첨부해요.
   북미판만 돼요: SHA-256이 `053d44e885fa33c1d15d909a533f39dfbd976e97eeaf67e4fdef8438ea7e5c54`여야 해요.
   앱 아이콘을 바꾸고 싶으면 같은 릴리스에 `icon.png`(정사각형)를 넣거나, 비공개 저장소에 `assets/icon.png`로
   커밋해요. 없으면 기본 아이콘을 그려요. (게임 아트로 만든 아이콘은 공개 저장소에 두지 마세요.)
2. **토큰 (한 번만)**: Fine-grained 토큰을 그 비공개 저장소에만, **Contents: Read and write** 권한으로 만들어
   이 저장소의 Actions 시크릿 `PRIVATE_REPO_TOKEN`에 넣어요.
3. **빌드**: Actions → **iOS build** → Run workflow → `ipa`. 첫 빌드는 SDL3까지 만드느라 오래 걸려요
   (게임 코드 컴파일이 가장 길어요).
4. **받기**: 비공개 저장소의 릴리스 `latest`에 `DOAXBV-LiveContainer.ipa`가 올라와요.
   빌드가 실패하면 전체 로그는 비공개 저장소의 릴리스 `logs`에 올라가요 (컴파일러 메시지에 게임 코드가 보일 수 있어서
   공개 로그에는 요약만 남겨요).

**check 빌드**: `check`를 고르면 `default.xbe` 없이 같은 파이프라인을 게임 대신 작은 테스트 runner
(`port/check/stub_runner.cpp`)로 끝까지 돌려요. 결과 `DOAXBV-check.ipa`에는 게임 코드가 없어서 이 저장소의
Actions 아티팩트로 올라가요. 기기에 설치하면 패드·터치 입력에 따라 화면 색이 바뀌고(A 초록, B 빨강, X 파랑,
Y 노랑, RT 회색), START+BACK을 2초 누르면 끝나요. `main`에 push할 때마다 이 check 빌드가 돌아요.

### default.xbe 꺼내기

디스크 이미지(.iso)에서 `default.xbe` 하나만 있으면 돼요.

- PC판을 빌드한 적이 있으면 `private/setup-*/imported-disc/disc/default.xbe` (또는 `private/imported-disc/disc/`)
- [extract-xiso](https://github.com/XboxDev/extract-xiso/releases): `extract-xiso -x DOAXBV.iso -d out`

## 빌드 (Apple silicon Mac)

필요한 것: Xcode(한 번 실행해서 iOS SDK 설치), `brew install cmake ninja python`(Python 3.12 이상), `default.xbe`.

```sh
tools/build_ios.sh /경로/default.xbe        # → out/DOAXBV-LiveContainer.ipa
DOAXBV_IOS_CHECK=1 tools/build_ios.sh      # → out/DOAXBV-check.ipa (게임 없음)
```

사용할 수 있는 환경 변수: `DOAXBV_BUNDLE_ID`(기본 `io.github.doaxbv.ios`), `DOAXBV_ICON`(아이콘 PNG),
`DOAXBV_PORT_VERSION`. 받아 오는 모든 것(업스트림, macos-on-ios, SDL3, extract-xiso)은
[`tools/pins.env`](tools/pins.env)의 커밋으로 고정되어 있고 빌드가 커밋을 확인해요.

## 설치와 첫 실행 (LiveContainer)

1. `.ipa`를 AirDrop이나 파일 앱으로 기기에 옮기고, LiveContainer에서 **+**로 추가해요. 한 번 실행하면
   앱의 Documents 안에 `DOAXBV` 폴더가 생기고 안내 화면이 떠요 (화면에 실제 폴더 경로도 나와요).
   LiveContainer에서는 파일 앱 → LiveContainer → 그 앱의 데이터 폴더 → `Documents/DOAXBV`예요.
2. 둘 중 하나를 넣어요:
   - **디스크 이미지 하나**(`.iso` / `.xiso`)를 `DOAXBV`(또는 `Documents`)에. 앱이 그 자리에서
     `DOAXBV/disc`로 풀고 `default.xbe`를 검사해요. 검사가 끝나면 공간을 비우려고 이미지를 지워요
     (`settings.ini`의 `delete_iso_after_extract = 0`이면 남겨요). 푸는 동안 앱을 열어 두세요.
   - 이미 푼 파일을 **`DOAXBV/disc` 폴더**에 (`default.xbe`가 그 바로 안에 있어야 해요).
3. 파일이 맞으면 바로 게임이 시작돼요. 다음부터는 곧장 게임으로 들어가요.

이미 있던 `disc` 폴더를 새 이미지로 바꿀 때는 지우지 않고 `disc.replaced-<시각>`으로 옮겨 둬요.

### 폴더 (`Documents/DOAXBV`)

| 경로 | 내용 |
|---|---|
| `disc/` | 디스크 파일. 업스트림처럼 **세이브도 여기**(`default.xbe` 옆)에 생겨요 — 백업은 이 폴더째로 |
| `settings.ini` | 설정 (아래). 첫 실행 때 주석 달린 기본값으로 만들어져요 |
| `UserMusic/` | 커스텀 사운드트랙 (MP3, WAV, FLAC — 업스트림 `docs/custom-soundtracks.md`) |
| `Screenshots/` | 스크린샷 |
| `logs/` | 최근 5번 실행의 로그. 버그 리포트에 첨부해 주세요 |

### settings.ini

업스트림 런처(`launcher.json`)와 같은 선택지예요. 바꾼 뒤 앱을 다시 실행하면 적용돼요.

| 키 | 기본값 | 뜻 |
|---|---|---|
| `aspect` | `screen` | `screen`: 기기 화면비로 꽉 채워요 (아이폰 18 프로맥스 2868×1320 = 2.17:1, 3D가 옆으로 더 보이는 Hor+). `16:9`, `4:3`: 원래 비율 (남는 곳은 검게) |
| `resolution` | `native` | 렌더 높이. `native`는 화면 픽셀과 1:1 (18 프로맥스: 2868×1320). 무거우면 `960`, `720` 등 |
| `hud` | `center` | `center`: HUD·메뉴를 가운데 16:9에 원래 비율로. `stretch`: 화면 폭으로 펴기 |
| `msaa` | `1` | 1(끔), 2, 4, 8 |
| `fog` | `1` | 안개 |
| `volume` | `100` | 0..100 |
| `ignore_silent_switch` | `0` | 1이면 무음 스위치를 켜도 소리가 나요 |
| `music_shuffle`, `unlock_swimsuits`, `short_demo_cuts`, `free_camera` | `0` | 업스트림 런처의 같은 옵션 |
| `title_idle` | `default` | `default`, `no-cutscene`, `cpu-exhibition` |
| `touch_controls` | `auto` | `auto`(게임패드가 없을 때만), `always`, `off` |
| `touch_opacity`, `touch_size` | `40`, `100` | 터치 버튼 투명도·크기 (%) |
| `delete_iso_after_extract` | `1` | 이미지를 푼 뒤 지우기 |
| `env.이름` | | 그 밖의 런타임 변수 (예: `env.RECOMP_INPUT_TRACE = 1`). `env.RECOMP_IOS_HUD_TRACE = 1`이면 화면비 보정이 만난 그리기 종류와 처리 결과를 로그에 남겨요(화면 문제 보고용) |

## 조작

- **게임패드**(Xbox, PlayStation, MFi)는 업스트림과 같은 배치예요: A/B/X/Y, LB = BLACK, RB = WHITE, LT/RT, START, BACK.
- **터치 버튼**은 가상 SDL 게임패드라서 게임은 일반 패드로 봐요:
  왼쪽 절반 = 떠 있는 스틱, 오른쪽 아래 A B X Y(손가락을 미끄러뜨려 옮길 수 있어요), 그 위 W(WHITE) / BK(BLACK),
  위 모서리 LT / RT, 왼쪽 위 십자키, 아래 가운데 BACK / START.
- `auto`에서는 게임패드를 연결하면 터치 버튼이 사라지고 가상 패드를 빼서, 실제 패드가 1P 자리를 가져요.
- 화면 가장자리 스와이프는 두 번 밀어야 시스템 제스처가 돼요 (버튼을 잘못 누르지 않게).

## 화면 (Hor+)

`aspect = screen`(기본)이면 그림이 기기 화면비가 되고 해상도도 화면 픽셀과 1:1이에요. 오르타 iOS판처럼 3D는 세로
시야는 그대로, 가로로 더 보여요. 게임의 16:9 상수(`0x281468`)는 게임의 카메라 함수 다섯 곳(투영 행렬과 컬링용
가로 시야)만 읽어서, 그 값 하나를 화면비로 바꾸면 3D와 컬링이 같이 넓어져요(`tools/patch_upstream_ios.py`).
2D(HUD, 메뉴)는 게임이 720폭 화면에 배치해요. `hud = center`(기본)이면 2D를 그리는 게임 작업(`0x0008A970`: 글자,
초상화, 메뉴)이 백버퍼에 그리는 화면 좌표 사각형·선을 가운데 16:9로 모아 원래 비율로 보여요. 화면 폭 전체를 덮는 배경과
페이드는 꽉 채우고, 3D 장면 작업이 그리는 화면 좌표 효과(3D 위치를 따라가는 것)는 그대로 둬요. 메뉴 안의 3D 미리보기
(고정 기능)는 모양은 게임이 그린 그대로 두고 위치만 가운데로 옮겨요(버텍스 프로그램은 같은 비율로 모아요). 상점·메뉴의 아이템 미리보기처럼 텍스처에 먼저 그리는 3D는 16:9 기준 비율로 되돌려 그려요. 그리고 이 2D 작업이 백버퍼를 읽을 때(반투명 유리, 블러 배경)는
렌더러가 가운데 16:9 부분을 텍스처 전체로 늘려서 줘요. 그래서 게임이 화면 복사본을 어떤 텍스처 단계나 중간 타깃을
거쳐 쓰든 2D가 보는 화면과 맞아요(메뉴마다 따로 맞출 필요가 없어요). 화면 전체를 읽는 경우(화면 전체에 까는 흐린
배경)는 화면 전체를 그대로 줘서 잘리거나 늘어나지 않아요.

## 백그라운드와 진동

- 앱이 비활성(제어 센터, 앱 전환기)이나 백그라운드가 되면 게임을 멈추고 **소리도 멈춰요.** 돌아오면 이어서 해요.
  LiveContainer 안에서는 SDL이 이 소식을 못 받아서(Sega Rally 2 포트와 같은 문제) iOS 알림을 직접 받아요.
- 진동은 iOS SDL3의 MFi 진동 코드를 바꾼 것을 써요(`tools/sdl/mfi_rumble.m`, Sega Rally 2·Lost World·HOTD
  포트에서 겪은 문제들): 패드를 열 때와 앱에 돌아올 때 햅틱 엔진을 미리 준비해서 **첫 진동에 끊기지 않고**,
  백그라운드 뒤에도 진동이 살아 있고, iOS가 30초 뒤 끊는 진동은 15초마다 새로 시작해요. 모든 햅틱 작업은
  게임 스레드가 아닌 전용 큐에서 해요.
- 화면은 60Hz예요 (iPhone에서 120Hz를 켜지 않아요: 오르타에서 60fps 게임이 120Hz에서 떨렸어요).
- 기기 온도 상태 변화와 메모리 경고는 로그에 남아요.

## 코드 구조

| 경로 | 내용 |
|---|---|
| `port/mac_entry.cpp` | Mac runner의 새 `main`: `SDL_RunApp`(iOS에서는 UIApplicationMain)으로 시작해 `Frameworks/libDOAXBVPort.dylib`가 있으면 그쪽에 넘겨요. 없으면(macOS) 업스트림 runner 그대로 |
| `port/cmake/` | 업스트림 configure에 붙는 툴체인·훅 (arm64, 이 포트의 SDL3, `main` 이름 바꾸기) |
| `port/ios/` | 포트 라이브러리: `port_main.m`(폴더·로그·실행), `disc_setup.c`(안내 화면, 이미지 풀기, SHA-256), `xiso_wrapper.c`(extract-xiso), `settings.c`, `touch_overlay.m`(터치, 가상 패드, 백그라운드 정지) |
| `port/check/stub_runner.cpp` | check 빌드의 테스트 runner |
| `tools/build_ios.sh` | 전체 빌드 (단계는 파일 머리말) |
| `tools/patch_sdl_ios.py` | iOS SDL3: 모든 창을 고해상도(네이티브 픽셀)로 (업스트림 presenter가 데스크톱용으로 `HIGH_PIXEL_DENSITY` 없이 창을 만들어서, 그대로면 Metal 화면이 포인트 해상도(1/3)가 돼요), 그리고 진동 코드 교체(`tools/sdl/mfi_rumble.m`) |
| `tools/patch_upstream_ios.py` | 업스트림 런타임 두 곳: 게임의 16:9 상수를 화면비로, 백버퍼 폭을 화면비로 (생성 코드는 그대로) |
| `tools/package.py` | iOS SDL3·포트 라이브러리 넣기, Info.plist(SDL 씬 델리게이트, 가로 화면, 파일 공유, 게임패드), 아이콘, 라이선스, ad-hoc 서명, IPA 검사 |
| `tools/test_host.sh` | 첫 실행 코드(이미지 풀기·검사·설정)를 Mac/Linux에서 SDL dummy으로 시험해요 (빌드마다 실행) |

## 아직 모르는 것

- **실제 기기 확인 전이에요.** 특히 macos-on-ios로 바꾼 runner가 LiveContainer 안에서 iOS SDL3와 함께 뜨는지,
  메인 스레드 스택(iOS 1MB)과 게스트 fiber가 충분한지, 성능이 어떤지는 기기에서 봐야 해요. 문제가 생기면
  `logs/`의 로그(그리고 `SHIM FAULT` 줄)가 단서예요.
- 셰이더는 업스트림처럼 실행 중에 MSL로 컴파일돼서, 처음 보는 장면에서 잠깐 끊길 수 있어요.
- 프리렌더 동영상은 디코더가 쓴 프레임을 텍스처로 그리는 사각형을 찾아 가운데 16:9로 그려요(양옆 검은 띠).
- 경기 중 점수처럼 2D 작업이 아닌 장면 작업이 그리는 2D는 아직 화면 폭으로 펴져 보여요. 어긋나는 2D가 있으면 스크린샷과
  함께 알려 주세요. `hud = stretch`는 모두 펴고, `aspect = 16:9`는 원래 화면으로 돌아가요.
- 화면 밖에서 그리던 것(컬링 경계)이 넓어진 가장자리에서 늦게 나타나는 곳이 있을 수 있어요.
- 온라인 Exhibition(넷코드), 커스텀 사운드트랙, 스크린샷은 iOS에서 확인 전이에요.

## 라이선스

GPL-3.0-or-later (`LICENSE`). 앱에는 SDL3(zlib), extract-xiso(BSD 계열), macos-on-ios의 심(MIT),
업스트림 DOAXBV 포트(GPL-3.0-or-later)가 들어가고, 각 고지는 앱의 `Licenses/`에 있어요.
*Dead or Alive Xtreme Beach Volleyball*은 Koei Tecmo의 상표예요. 이 프로젝트는 Koei Tecmo, Microsoft, Apple과
관계가 없어요.

### 사운드 확인용 덤프

`settings.ini`에 `env.RECOMP_IOS_AUDIO_DUMP = 1`을 넣으면 게임이 각 음원에 넘겨준 소리를 볼륨·리샘플링 전 그대로
`Documents/DOAXBV/audio-dump/<슬롯>-<시각ms>-<샘플레이트>hz-<채널>ch.wav`로 저장해요(총 1GB까지). 잡음이 게임 데이터에
있는지 출력 쪽에서 생기는지 가릴 때 써요. 로그의 `[audio-output] click` 줄은 데이터 안에서 크게 튀는 지점이에요.

### 세이브

게임 세이브는 `Documents/DOAXBV/disc/.recomp-storage/partition1/UDATA/54430007/`에 있어요. 점으로 시작하는 폴더라 파일 앱에서
안 보여서, 앱이 시작할 때마다 `Documents/DOAXBV/Saves`에 복사본(백업)을 만들어요. 다른 세이브를 넣으려면
`Documents/DOAXBV/SaveImport`에 넣고 앱을 켜세요: `doaxuser.dat`가 든 폴더마다 세이브 하나로 들여오고(폴더 구조는 상관없음),
원래 있던 세이브는 `Saves-before-import-<날짜>`에 남긴 뒤 `SaveImport`를 `SaveImport.imported-<날짜>`로 바꿔요.

다른 Xbox에서 만든 세이브는 그 Xbox의 키로 서명돼 있어서 게임이 "손상"으로 봐요. 앱은 시작할 때 이런 세이브를 이
런타임의 키로 다시 서명해요(`doaxuser.dat` 두 레코드: XOR 체크섬 + HMAC-SHA1(HDD 키, HMAC-SHA1(타이틀 키, 데이터))).
키 계산이 맞는지는 이 런타임이 직접 만든 세이브가 그대로 통과하는지로 먼저 확인하고, 그런 세이브가 하나도 없으면
손대지 않아요(게임에서 한 번 저장한 뒤 다시 켜면 돼요).
