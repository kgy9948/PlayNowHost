# PlayNow Host

**PlayNow Host** streams your Windows or Linux PC to **PlayNow Android**, **PlayNow Stream** and any Moonlight / Artemis client.
It is the host half of the PlayNow series by NAMU.LABS. On Windows it works together with **PlayNow PC** (the console-style home).

> 한국어 요약: PlayNow Host 는 Windows · Linux PC 화면을 PlayNow 안드로이드, PlayNow Stream(그리고 Moonlight/Artemis)으로 스트리밍하는 호스트입니다.
> 자동 시작, 충돌 시 자동 재시작, 알아보기 쉬운 오류 설명, 새 설정 화면(다크/라이트/자동, 한국어/English)을 제공합니다.
> Linux 는 아래 [Linux](#linux) 를 보세요. AppImage · deb · rpm · tar.gz 가 있고, 설치한 뒤 `playnowhost setup` 한 번이면 됩니다.

## What is different from Sunshine / Apollo

- **Starts at boot, recovers by itself.** The service is installed as *Automatic*, Windows restarts it after a crash
  (3 s / 5 s / 10 s), a boot + sign-in scheduled task starts it again if it was stopped, and the service wrapper backs
  off when the host crashes right after start instead of looping. Older Sunshine/Apollo services that fight over the
  same ports are stopped and set to manual during install.
- **Readable status and errors.** The overview shows whether the host starts at boot, whether recovery is on, how often it
  restarted and the last exit code. Log lines are matched to plain-language explanations with a fix (port in use,
  no encoder, capture lost, missing gamepad driver, audio device, virtual display driver, certificates, …).
- **New UI** (no npm/Vue build step): overview, pair & devices (per-device profiles: display mode, virtual display,
  permissions), apps, streaming settings (video, encoder tuning, display & HDR, audio, input, network, PlayNow, all keys),
  status & logs, account. Dark / light / auto and 한국어 / English.
- **PlayNow PC integration.** When a device connects, the host runs `PlayNow.exe res <W>x<H>@<fps>` (skipped with a
  virtual display, undone with `PlayNow.exe res restore`) and `PlayNow.exe --home`. Controlled by
  `playnow_home_mode` (`desktop` default · `always` · `never`), `playnow_match_resolution`, `playnow_exe_path`.
- **Machine-readable state** for other apps: `config\playnow-status.json` (stream state, device, resolution) and
  `config\service-state.json` (restarts, last exit code). The classic `CLIENT CONNECTED` / `CLIENT DISCONNECTED` log
  lines in `config\sunshine.log` are kept.
- `/serverinfo` advertises `<PlayNowHost>1</PlayNowHost>` and `<PlayNowAvailable>` so PlayNow Android can recognise it.

Install folder `C:\Program Files\PlayNow Host`, executable `playnowhost.exe`, service `PlayNowHostService`,
web UI `https://localhost:47990`.

## Linux

For 64-bit PCs (x64) and ARM (arm64) with glibc 2.35 or newer: Ubuntu 22.04+, Linux Mint 21+, Debian 12+, Fedora 36+,
openSUSE Tumbleweed, Arch, Bazzite, SteamOS 3.5+ and others.

| File | For | Install |
|---|---|---|
| `PlayNowHost-<version>-linux-x64.AppImage` | any distribution | make it executable and open it |
| `…-linux-x64.deb` | Debian, Ubuntu, Mint | `sudo apt install ./PlayNowHost-….deb` |
| `…-linux-x64.rpm` | Fedora, openSUSE | `sudo dnf install ./PlayNowHost-….rpm` |
| `…-linux-x64.tar.gz` | everything else | unpack, `./bin/playnowhost setup` |

Then run **`playnowhost setup`** (AppImage: `./PlayNowHost-….AppImage setup`). It explains each step, shows the commands it
will run and asks before every one: input devices (udev rule for `/dev/uinput` and `/dev/uhid`), direct screen capture
(optional), firewall ports, the sign-in for the settings page, and start at sign-in with restart after a crash (systemd user
service; without systemd it keeps itself running). `playnowhost setup --remove` undoes it.

```
playnowhost open                     settings page (starts the host when it is off)
playnowhost status [--json]          how it is doing and what is missing
playnowhost service install|remove|status|start|stop|restart
playnowhost pair 1234                enter the PIN a device shows
playnowhost p2p on|off|code|new      connection code for use away from home
playnowhost update [--check]         new version from the official release (checked with SHA-256)
```

- **Screen capture:** Sway, Hyprland and other wlroots desktops (wlr-screencopy), X11, GNOME / KDE and others through the
  desktop portal and PipeWire (asks once which display to share), or directly from the graphics card (KMS). KMS never asks and
  also shows the sign-in screen, but the program file needs the permission `cap_sys_admin`; `setup` offers it and explains it.
  A program inside an AppImage cannot have it, so `setup` copies it to `/opt/playnowhost` first.
- **Encoder:** AMD and Intel (VAAPI), NVIDIA (NVENC, needs only the driver) or the CPU (x264 / x265 / SVT-AV1).
- **Input:** mouse, keyboard, touch, pen, and virtual Xbox One, DualSense and Switch Pro gamepads (inputtino).
- **Connection code (P2P):** built into the host on Linux, with the same rules as PlayNow for Windows. PlayNow for Android and
  PlayNow Stream connect to it from anywhere; no router port is opened, and pairing with a PIN is still needed.
- **Not on Linux:** virtual displays, changing the display resolution for the device, HDR switching, the PlayNow console home and
  the PC Now apps list. The settings page hides what does not exist there.
- Settings, paired devices and the log: `~/.config/playnowhost`.

> Linux 에서는 `setup` 이 입력 장치 규칙(udev), 화면 직접 읽기(선택), 방화벽, 로그인 계정, 로그인할 때 시작(문제가 생기면 다시 시작)을
> 하나씩 설명하고 물어본 뒤에만 바꿉니다. 되돌리기는 `playnowhost setup --remove`. 화면은 wlroots · X11 · 데스크톱 포털(PipeWire) ·
> KMS 로 읽고, 인코더는 VAAPI · NVENC · CPU 를 씁니다. 연결 코드(P2P)가 호스트에 들어 있어 밖에서도 연결할 수 있습니다.
> 가상 디스플레이, 해상도 맞춤, HDR 전환, 콘솔 홈은 Windows 에서만 됩니다. 설정은 `~/.config/playnowhost` 에 저장합니다.

## Build (Windows, MSYS2 UCRT64)

```bash
pacman -S mingw-w64-ucrt-x86_64-{toolchain,cmake,ninja,boost,cppwinrt,curl,MinHook,miniupnpc,nsis,onevpl,openssl,opus,nlohmann_json}
git clone --recurse-submodules https://github.com/kgy9948/PlayNowHost.git
cd PlayNowHost
PROCESSOR_ARCHITECTURE=AMD64 cmake -B build -G Ninja -S . -DCMAKE_BUILD_TYPE=Release
ninja -C build
cpack -G NSIS --config ./build/CPackConfig.cmake   # installer
```

## Build (Linux, Ubuntu 22.04)

```bash
git clone https://github.com/kgy9948/PlayNowHost.git && cd PlayNowHost
packaging/linux/build.sh submodules
packaging/linux/build.sh deps              # apt packages and GCC 13 (asks for sudo)
packaging/linux/build.sh build 0.1.10      # → build-linux/stage
packaging/linux/package.sh 0.1.10          # → build-linux/dist: AppImage, deb, rpm, tar.gz
packaging/linux/smoke-test.sh
```

The workflow `.github/workflows/linux.yml` does the same for x64 and arm64. Windows and Linux are maintained in this fork; the
macOS, Flatpak and Arch files are upstream's and are not used.

## License and credits

PlayNow Host is free software under the **GNU GPL v3** (see `LICENSE`). It is a modified version of
[Apollo](https://github.com/ClassicOldSong/Apollo) by SudoMaker / ClassicOldSong, which is a fork of
[Sunshine](https://github.com/LizardByte/Sunshine) by LizardByte. All original copyright notices are kept; see `NOTICE`
and the third-party folders for the licenses of bundled components.

Contact: kgy9948@naver.com · X [@daenamu_Labs](https://x.com/daenamu_Labs) · https://kgy9948.github.io/PlayNowHost/
