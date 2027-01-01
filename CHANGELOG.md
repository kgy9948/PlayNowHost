# 변경 내역 · Changelog

## 0.1.11

- **안전 업데이트입니다. 꼭 업데이트해 주세요.** 설정 페이지를 같은 네트워크의 다른 사람이 열 수 있던 문제를 막았습니다.
- 설정 페이지는 기본으로 이 PC 에서만 열립니다. 다른 기기에서도 열려면 이 PC 에서 비밀번호를 정한 뒤 `네트워크 → 이 페이지를 열 수 있는 곳` 을 바꾸세요. 이미 직접 고른 값은 그대로입니다.
- 비밀번호를 여러 번 틀리면 잠시 기다려야 다시 시도할 수 있습니다.
- 기기 연결(PIN): 두 기기가 동시에 연결을 요청하면 둘 다 거절합니다. 한 기기씩 다시 시도하세요. 연결해 둔 기기는 그대로 쓸 수 있습니다.

---

- **Security update, please install it.** The settings page could be opened by others in the same network.
- The settings page now opens only on this PC by default. To open it from other devices, set a password on this PC first, then change `Network → Who can open this page`. A value you chose yourself is kept.
- After several wrong passwords you have to wait before trying again.
- Pairing (PIN): if two devices ask at the same moment, both are refused. Try again one at a time. Devices you already paired keep working.

## 0.1.10

- **설정 화면의 모양을 고를 수 있습니다.** 자동 · 심플 라이트 · 심플 다크에 라이트 플러스 · 다크 플러스(팔레트 24가지, 직접 만들기, 공유 코드)와 배치까지 다른 클로드 에디션이 생겼습니다. `스트리밍 설정 → 화면 모양` 에 있고, 고른 모양은 그 브라우저에만 저장됩니다.
- **휴대폰과 태블릿에서 편해졌습니다.** 폭에 맞춰 메뉴가 옆이나 아래로 옮겨 가고, 저장 막대가 늘 손 닿는 곳에 있으며, 누르는 곳이 넉넉해졌습니다.
- 테마를 바꿔도 적고 있던 내용이 지워지지 않습니다.
- Windows 와 Linux 파일을 같은 코드에서 함께 냅니다.

---

- **Choose how the settings page looks.** Next to auto, simple light and simple dark there are Light Plus and Dark Plus (24 palettes, your own, share codes) and Claude Edition, which also has its own layout. Find it under Streaming settings → Look; the choice stays in that browser.
- **Comfortable on phones and tablets.** The menu moves to the side or the bottom to fit the width, the save bar stays within reach and touch targets are larger.
- Changing the theme no longer clears what you were typing.
- Windows and Linux files now come from the same code.

## 0.1.9

- **Linux 에서도 됩니다.** Ubuntu · Debian · Fedora · Arch · SteamOS 등 대부분의 배포판에서 AppImage, deb, rpm, tar.gz 로 설치합니다 (x64 · arm64).
  - `playnowhost setup` 이 입력 장치, 화면 읽기, 방화벽, 로그인 계정, 자동 시작을 하나씩 물어보고 준비합니다. 되돌리기도 됩니다.
  - 화면은 Wayland(wlroots), 데스크톱 포털(GNOME · KDE), X11, KMS 로 읽고, 영상은 AMD · Intel(VAAPI), NVIDIA(NVENC), CPU 로 만듭니다.
  - 마우스 · 키보드 · 터치 · 펜과 가상 게임패드(Xbox One · DualSense · Switch Pro)를 지원합니다.
  - 로그인할 때 시작하고, 문제가 생기면 저절로 다시 시작합니다.
  - 연결 코드(P2P)가 호스트에 들어 있어, 집 밖의 PlayNow 안드로이드 · PlayNow Stream 에서 바로 연결합니다.
  - 설정 화면이 Linux 에 맞게 바뀌고, 없는 기능은 보이지 않습니다. 새 버전 확인과 설치도 설정 화면에서 합니다.
- 설정 화면이 3초마다 다시 그려지면서 선택한 글이 풀리던 문제와, 바꾼 것이 없는데도 저장 막대가 보이던 문제를 고쳤습니다.

---

- **Now for Linux too.** AppImage, deb, rpm and tar.gz for most distributions: Ubuntu, Debian, Fedora, Arch, SteamOS and more (x64, arm64).
  - `playnowhost setup` prepares input devices, screen capture, firewall, sign-in and autostart, one question at a time, and can undo it.
  - Captures Wayland (wlroots), the desktop portal (GNOME, KDE), X11 and KMS; encodes with AMD / Intel (VAAPI), NVIDIA (NVENC) or the CPU.
  - Mouse, keyboard, touch, pen and virtual gamepads (Xbox One, DualSense, Switch Pro).
  - Starts when you sign in and starts again after a crash.
  - The connection code (P2P) is built in, so PlayNow for Android and PlayNow Stream connect from outside right away.
  - The settings page fits Linux, hides what does not exist there, and looks for and installs new versions.
- The settings page no longer drops selected text every three seconds, and the save bar only shows when something changed.

## 0.1.8

- **PlayNow Stream 과 함께 동작합니다.** 새 앱 PlayNow Stream 폴더 안에 설치되어 있으면 접속한 기기에 해상도를 맞추고 끝나면 되돌립니다. 콘솔 홈이 없는 PC 에서는 앱 목록의 'PlayNow' 가 보이지 않습니다.
- PIN 을 한 번 틀리면 다음에 맞는 PIN 을 넣어도 연결이 멈추던 문제를 고쳤습니다.
- 같은 기기를 다시 연결하면 목록에 또 생기고 예전 권한이 그대로 쓰이던 문제를 고쳤습니다.

---

- **Works with PlayNow Stream.** When installed inside the new PlayNow Stream app it matches the resolution to the device and restores it afterwards. On PCs without the console home, the "PlayNow" entry no longer appears in the app list.
- After one wrong PIN, the next attempt with the right PIN no longer hangs.
- Pairing the same device again updates it instead of adding a second entry that kept the old permissions.

이전 버전 · Older versions: https://github.com/kgy9948/PlayNowHost/releases
