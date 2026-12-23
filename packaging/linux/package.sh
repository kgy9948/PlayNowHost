#!/bin/bash
# Turns build-linux/stage into the files of a release: AppImage, .deb, .rpm and .tar.gz in build-linux/dist.
#   packaging/linux/package.sh <version>
set -euo pipefail
cd "$(dirname "$0")/../.."
root=$PWD
version=${1:?version, for example 0.1.10}
out=${OUT:-$root/build-linux}
stage=$out/stage dist=$out/dist work=$out/package
misc=$root/src_assets/linux/misc
case $(uname -m) in
  x86_64) arch=x64 deb_arch=amd64 rpm_arch=x86_64 ;;
  aarch64) arch=arm64 deb_arch=arm64 rpm_arch=aarch64 ;;
  *) echo "unknown machine"; exit 1 ;;
esac
name=PlayNowHost-$version-linux-$arch
export SOURCE_DATE_EPOCH=${SOURCE_DATE_EPOCH:-$(git log -1 --format=%ct 2>/dev/null || date +%s)}

rm -rf "$dist" "$work"
mkdir -p "$dist" "$work"
[ -x "$stage/bin/playnowhost" ] || { echo "build first"; exit 1; }

# ── files the system reads (deb and rpm) ──
system_tree() {
  local to=$1 kind=$2
  mkdir -p "$to/usr"
  cp -a "$stage/." "$to/usr/"
  echo "$kind" > "$to/usr/share/playnowhost/package"
  install -Dm644 "$misc/60-playnowhost.rules" "$to/usr/lib/udev/rules.d/60-playnowhost.rules"
  install -Dm644 "$misc/playnowhost-modules.conf" "$to/usr/lib/modules-load.d/playnowhost.conf"
  install -Dm644 packaging/linux/playnowhost.service "$to/usr/lib/systemd/user/playnowhost.service"
}

# after installing: allow the input devices now, and give direct capture back if it was turned on before the update
after_install='modprobe -a uinput uhid 2>/dev/null || true
if command -v udevadm >/dev/null 2>&1; then
  udevadm control --reload-rules 2>/dev/null || true
  udevadm trigger --property-match=DEVNAME=/dev/uinput 2>/dev/null || true
  udevadm trigger --property-match=DEVNAME=/dev/uhid 2>/dev/null || true
fi
if [ -e /var/lib/playnowhost/kms-capture ] && command -v setcap >/dev/null 2>&1; then
  setcap cap_sys_admin+p /usr/bin/playnowhost || true
fi'

make_deb() {
  local d=$work/deb
  system_tree "$d" deb
  mkdir -p "$d/DEBIAN"
  cat > "$d/usr/share/doc/playnowhost/copyright" <<TXT
Format: https://www.debian.org/doc/packaging-manuals/copyright-format/1.0/
Upstream-Name: PlayNow Host
Source: https://github.com/kgy9948/PlayNowHost

Files: *
Copyright: LizardByte (Sunshine), SudoMaker / ClassicOldSong (Apollo), 2026 NAMU.LABS
License: GPL-3
 The full text is in /usr/share/common-licenses/GPL-3. Licences of the libraries inside the program are in
 /usr/share/doc/playnowhost/third-party.
TXT
  cat > "$d/DEBIAN/control" <<TXT
Package: playnowhost
Version: $version
Architecture: $deb_arch
Maintainer: NAMU.LABS <kgy9948@naver.com>
Installed-Size: $(du -sk "$d/usr" | cut -f1)
Section: net
Priority: optional
Homepage: https://kgy9948.github.io/PlayNowHost/
Depends: libc6 (>= 2.35), libdrm2, libgbm1, libglib2.0-0 | libglib2.0-0t64, libpulse0, libva2, libva-drm2, libva-x11-2, libwayland-client0, libx11-6
Recommends: ca-certificates, libcap2-bin, libegl1, libgl1, libpipewire-0.3-0 | libpipewire-0.3-0t64, libxcb-shm0, libxcb-xfixes0, libxfixes3, libxrandr2, libxtst6, va-driver-all | mesa-va-drivers, xdg-utils
Suggests: xdg-desktop-portal, steam
Description: streams this computer to PlayNow and Moonlight
 PlayNow Host sends the picture and sound of this computer to PlayNow on a phone,
 tablet or PC, and to any Moonlight client. Video is encoded by AMD, Intel or
 NVIDIA graphics, or in software.
 .
 After installing, run: playnowhost setup
TXT
  printf '#!/bin/sh\nset -e\n%s\nexit 0\n' "$after_install" > "$d/DEBIAN/postinst"
  printf '#!/bin/sh\nset -e\nif [ "$1" = purge ]; then rm -rf /var/lib/playnowhost; fi\nudevadm control --reload-rules 2>/dev/null || true\nexit 0\n' > "$d/DEBIAN/postrm"
  chmod 755 "$d/DEBIAN/postinst" "$d/DEBIAN/postrm"
  find "$d" -type d -exec chmod 755 {} +
  fakeroot dpkg-deb -Zxz --build "$d" "$dist/$name.deb" >/dev/null
}

make_rpm() {
  local d=$work/rpm
  system_tree "$d/root" rpm
  (cd "$d/root" && find . -type f -o -type l | sed 's/^\.//' | sort) > "$d/files"
  cat > "$d/playnowhost.spec" <<TXT
%global _build_id_links none
%global debug_package %{nil}
%global __os_install_post %{nil}
Name: playnowhost
Version: $version
Release: 1
Summary: Streams this computer to PlayNow and Moonlight
License: GPL-3.0-only
URL: https://kgy9948.github.io/PlayNowHost/
Vendor: NAMU.LABS
Packager: NAMU.LABS <kgy9948@naver.com>
AutoReqProv: no
Requires: libc.so.6(GLIBC_2.35)(64bit) libdrm.so.2()(64bit) libgbm.so.1()(64bit) libgio-2.0.so.0()(64bit) libpulse.so.0()(64bit) libpulse-simple.so.0()(64bit)
Requires: libva.so.2()(64bit) libva-drm.so.2()(64bit) libva-x11.so.2()(64bit) libwayland-client.so.0()(64bit) libX11.so.6()(64bit)
Recommends: libEGL.so.1()(64bit) libpipewire-0.3.so.0()(64bit) libXfixes.so.3()(64bit) libXrandr.so.2()(64bit) libXtst.so.6()(64bit) xdg-utils

%description
PlayNow Host sends the picture and sound of this computer to PlayNow on a phone, tablet or PC, and to any Moonlight
client. Video is encoded by AMD, Intel or NVIDIA graphics, or in software. After installing, run: playnowhost setup

%install
mkdir -p %{buildroot}
cp -a $d/root/. %{buildroot}/

%post
$after_install

%postun
udevadm control --reload-rules 2>/dev/null || true

%files -f $d/files
%dir /usr/share/playnowhost
%dir /usr/share/doc/playnowhost
TXT
  rpmbuild -bb --quiet --target "$rpm_arch" --define "_topdir $d/build" --define "_rpmdir $d/out" --define '_binary_payload w9.xzdio' "$d/playnowhost.spec"
  mv "$d"/out/*/*.rpm "$dist/$name.rpm"
}

make_tar() {
  local d=$work/$name
  mkdir -p "$d"
  cp -a "$stage/." "$d/"
  cat > "$d/README.txt" <<TXT
PlayNow Host $version for Linux

  ./bin/playnowhost setup     first setup: input devices, capture, firewall, sign-in, start at sign-in
  ./bin/playnowhost           start the host in this terminal, then open https://localhost:47990
  ./bin/playnowhost help

Put this folder where it can stay before you turn on "start at sign-in".

처음 설정은 ./bin/playnowhost setup, 그냥 켜려면 ./bin/playnowhost 를 실행하고 https://localhost:47990 을 여세요.
로그인할 때 시작을 켜기 전에, 이 폴더를 계속 둘 곳으로 옮기세요.

Source code and licence (GPL-3.0): https://github.com/kgy9948/PlayNowHost
TXT
  tar -C "$work" --owner=0 --group=0 --sort=name -czf "$dist/$name.tar.gz" "$name"
}

fetch() {  # url sha256 file
  [ -f "$3" ] || curl -fsSL -o "$3" "$1"
  echo "$2  $3" | sha256sum -c - >/dev/null
}

make_appimage() {
  local d=$work/AppDir tools=$out/tools lib path
  mkdir -p "$d/usr" "$tools"
  cp -a "$stage/." "$d/usr/"
  install -m755 packaging/linux/AppRun "$d/AppRun"
  cp "$stage/share/applications/com.namulabs.PlayNowHost.desktop" "$d/"
  cp playnowhost.png "$d/playnowhost.png"
  ln -s playnowhost.png "$d/.DirIcon"

  # used only when the computer does not have them, see AppRun
  ldd "$stage/bin/playnowhost" | awk '$2 == "=>" && $3 ~ /^\// {print $1, $3}' | while read -r lib path; do
    case $lib in libc.so.*|libm.so.*|libmvec.so.*|libdl.so.*|libpthread.so.*|librt.so.*|libresolv.so.*|ld-linux*|libgcc_s.so.*) continue ;; esac
    install -Dm644 "$(readlink -f "$path")" "$d/usr/lib/fallback/$lib/$lib"
    mkdir -p "$d/usr/share/doc/playnowhost/third-party"
    local pkg; pkg=$(dpkg -S "$(readlink -f "$path")" 2>/dev/null | head -1 | cut -d: -f1) || true
    [ -n "$pkg" ] && cp -Ln "/usr/share/doc/$pkg/copyright" "$d/usr/share/doc/playnowhost/third-party/$pkg.txt" 2>/dev/null || true
  done

  if [ $arch = x64 ]; then
    fetch https://github.com/AppImage/appimagetool/releases/download/1.9.1/appimagetool-x86_64.AppImage ed4ce84f0d9caff66f50bcca6ff6f35aae54ce8135408b3fa33abfc3cb384eb0 "$tools/appimagetool"
    fetch https://github.com/AppImage/type2-runtime/releases/download/20251108/runtime-x86_64 2fca8b443c92510f1483a883f60061ad09b46b978b2631c807cd873a47ec260d "$tools/runtime"
  else
    fetch https://github.com/AppImage/appimagetool/releases/download/1.9.1/appimagetool-aarch64.AppImage f0837e7448a0c1e4e650a93bb3e85802546e60654ef287576f46c71c126a9158 "$tools/appimagetool"
    fetch https://github.com/AppImage/type2-runtime/releases/download/20251108/runtime-aarch64 00cbdfcf917cc6c0ff6d3347d59e0ca1f7f45a6df1a428a0d6d8a78664d87444 "$tools/runtime"
  fi
  chmod +x "$tools/appimagetool"
  VERSION=$version ARCH=$rpm_arch "$tools/appimagetool" --appimage-extract-and-run --no-appstream --runtime-file "$tools/runtime" "$d" "$dist/$name.AppImage" >"$work/appimage.log" 2>&1 || { cat "$work/appimage.log"; exit 1; }
}

make_tar
make_deb
make_rpm
make_appimage
(cd "$dist" && ls -l && sha256sum ./*)
