# 변경 내역 · Changelog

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
