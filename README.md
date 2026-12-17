# PlayNow Host

**PlayNow Host** streams your Windows PC to **PlayNow Android** (and any Moonlight / Artemis client).
It is the host half of the PlayNow series by NAMU.LABS and works together with **PlayNow PC** (the console-style home).

> 한국어 요약: PlayNow Host 는 Windows PC 화면을 PlayNow 안드로이드(그리고 Moonlight/Artemis)로 스트리밍하는 호스트입니다.
> 부팅 시 자동 시작, 충돌 시 자동 재시작, 알아보기 쉬운 오류 설명, 새 설정 화면(다크/라이트/자동, 한국어/English)을 제공합니다.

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

## Build (Windows, MSYS2 UCRT64)

```bash
pacman -S mingw-w64-ucrt-x86_64-{toolchain,cmake,ninja,boost,cppwinrt,curl,MinHook,miniupnpc,nsis,onevpl,openssl,opus,nlohmann_json}
git clone --recurse-submodules https://github.com/kgy9948/PlayNowHost.git
cd PlayNowHost
PROCESSOR_ARCHITECTURE=AMD64 cmake -B build -G Ninja -S . -DCMAKE_BUILD_TYPE=Release
ninja -C build
cpack -G NSIS --config ./build/CPackConfig.cmake   # installer
```

Only the Windows build is maintained in this fork.

## License and credits

PlayNow Host is free software under the **GNU GPL v3** (see `LICENSE`). It is a modified version of
[Apollo](https://github.com/ClassicOldSong/Apollo) by SudoMaker / ClassicOldSong, which is a fork of
[Sunshine](https://github.com/LizardByte/Sunshine) by LizardByte. All original copyright notices are kept; see `NOTICE`
and the third-party folders for the licenses of bundled components.

Contact: kgy9948@naver.com · X [@daenamu_Labs](https://x.com/daenamu_Labs) · https://kgy9948.github.io/PlayNowHost/
