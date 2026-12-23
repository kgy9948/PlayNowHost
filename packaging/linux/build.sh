#!/bin/bash
# Builds PlayNow Host for Linux into a folder that works anywhere: bin/playnowhost + share/...
#
#   packaging/linux/build.sh deps              install what the build needs (Ubuntu 22.04, asks sudo)
#   packaging/linux/build.sh build <version>   compile, result in build-linux/stage
#
# Made on Ubuntu 22.04 so the program runs on every distribution with glibc 2.35 or newer (Ubuntu 22.04+, Debian 12+,
# Fedora 36+, openSUSE Leap 15.6+/Tumbleweed, Arch, Mint 21+, SteamOS 3.5+ ...). Libraries whose version differs between
# distributions are linked statically; what stays dynamic is checked at the end.
set -euo pipefail
cd "$(dirname "$0")/../.."
root=$PWD
out=${OUT:-$root/build-linux}
jobs=${JOBS:-$(nproc)}
gcc=${GCC_VERSION:-13}
sudo=sudo; [ "$(id -u)" = 0 ] && sudo=

curl_version=8.24.0
curl_sha256=fc2186817a3966cc99567da5d7284bcd5ed0538d654a634f666ebeeeebe4b174

deps() {
  $sudo apt-get update -q
  $sudo env DEBIAN_FRONTEND=noninteractive apt-get install -y -q --no-install-recommends software-properties-common gnupg gpg-agent ca-certificates curl
  # std::format needs GCC 13; Ubuntu's own toolchain test archive has it for 22.04
  [ -n "$(apt-cache madison "gcc-$gcc" 2>/dev/null)" ] || $sudo add-apt-repository -y ppa:ubuntu-toolchain-r/test
  $sudo env DEBIAN_FRONTEND=noninteractive apt-get install -y -q --no-install-recommends \
    "g++-$gcc" "gcc-$gcc" ninja-build pkg-config git xz-utils make patchelf file ccache \
    libcap-dev libdrm-dev libevdev-dev libgbm-dev libminiupnpc-dev libnuma-dev libopus-dev libpulse-dev libssl-dev \
    libva-dev libwayland-dev libx11-dev libxcb-shm0-dev libxcb-xfixes0-dev libxcb1-dev libxfixes-dev libxrandr-dev libxtst-dev \
    libglib2.0-dev libpipewire-0.3-dev \
    dpkg-dev fakeroot rpm squashfs-tools zsync desktop-file-utils appstream libcap2-bin fuse3 \
    xvfb libegl1 libgl1 libgl1-mesa-dri libxcb-shm0 libxfixes3 libxrandr2 libxtst6
}

submodules() {
  git submodule update --init --depth 1 third-party/{Simple-Web-Server,build-deps,libdisplaydevice,nv-codec-headers,tray,wayland-protocols,wlr-protocols}
  git submodule update --init --recursive --depth 1 third-party/{inputtino,moonlight-common-c,nanors}
}

# a small libcurl: HTTPS only, no other libraries than OpenSSL
static_curl() {
  local p=$out/curl
  [ -f "$p/lib/libcurl.a" ] && return
  mkdir -p "$out/src"
  curl -fsSL -o "$out/src/curl.tar.xz" "https://github.com/curl/curl/releases/download/curl-${curl_version//./_}/curl-$curl_version.tar.xz"
  echo "$curl_sha256  $out/src/curl.tar.xz" | sha256sum -c -
  tar -xf "$out/src/curl.tar.xz" -C "$out/src"
  (cd "$out/src/curl-$curl_version" && ./configure --prefix="$p" --disable-shared --enable-static --with-pic --with-openssl \
    --without-ca-bundle --without-ca-path --with-ca-fallback \
    --without-zlib --without-brotli --without-zstd --without-libpsl --without-libidn2 --without-nghttp2 --without-librtmp --without-libssh2 --without-libgsasl \
    --disable-ldap --disable-ldaps --disable-ftp --disable-file --disable-dict --disable-telnet --disable-tftp --disable-pop3 --disable-imap \
    --disable-smb --disable-smtp --disable-gopher --disable-mqtt --disable-rtsp --disable-manual --disable-docs --disable-ntlm --disable-unix-sockets \
    >"$out/src/curl.log" 2>&1 || { tail -30 "$out/src/curl.log"; exit 1; }
   make -j"$jobs" >>"$out/src/curl.log" 2>&1 && make install >>"$out/src/curl.log" 2>&1) || { tail -30 "$out/src/curl.log"; exit 1; }
}

build() {
  local version=${1:?version, for example 0.1.10}
  export CC=gcc-$gcc CXX=g++-$gcc
  mkdir -p "$out"
  static_curl

  # a folder with only the static libraries, searched first
  local s=$out/static lib
  rm -rf "$s" && mkdir -p "$s"
  for lib in opus miniupnpc numa cap evdev ssl crypto; do
    local a; a=$($CC -print-file-name=lib$lib.a)
    [ -f "$a" ] || { echo "lib$lib.a is missing"; exit 1; }
    ln -s "$a" "$s/"
  done
  ln -s "$out/curl/lib/libcurl.a" "$s/"

  local launcher=(); command -v ccache >/dev/null && launcher=(-DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache)
  PKG_CONFIG_PATH=$out/curl/lib/pkgconfig BRANCH=master BUILD_VERSION=v$version COMMIT=$(git rev-parse --short HEAD) \
  cmake -S . -B "$out/cmake" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr "${launcher[@]}" \
    -DCMAKE_EXE_LINKER_FLAGS="-L$s" -DOPENSSL_USE_STATIC_LIBS=TRUE \
    -DLIBCAP_LIBRARIES="$s/libcap.a" -DEVDEV_LIBRARY="$s/libevdev.a" \
    -DCMAKE_DISABLE_FIND_PACKAGE_ICU=TRUE -DBOOST_LOCALE_ENABLE_ICU=OFF -DBUILD_DOCS=OFF -DBUILD_TESTS=OFF
  nice ninja -C "$out/cmake" -j "$jobs" -k "${KEEP_GOING:-1}"

  rm -rf "$out/stage"
  DESTDIR=$out/stage.tmp cmake --install "$out/cmake" >/dev/null
  mv "$out/stage.tmp/usr" "$out/stage"; rm -rf "$out/stage.tmp"
  rm -rf "$out/stage/include" "$out/stage/lib" "$out/stage/share/cmake"   # headers of bundled projects
  cp "$out/stage/bin/playnowhost" "$out/playnowhost.debug"
  strip "$out/stage/bin/playnowhost"
  third_party_licences
  check
}

third_party_licences() {
  local d=$out/stage/share/doc/playnowhost/third-party lib
  mkdir -p "$d"
  for lib in libopus-dev libminiupnpc-dev libnuma-dev libcap-dev libevdev-dev libssl-dev "libstdc++-$gcc-dev"; do
    cp -L "/usr/share/doc/$lib/copyright" "$d/${lib%-dev}.txt"
  done
  cp "$out/src/curl-$curl_version/COPYING" "$d/curl.txt" 2>/dev/null || true
  cp third-party/inputtino/LICENSE "$d/inputtino.txt"
  cp third-party/libdisplaydevice/LICENSE "$d/libdisplaydevice.txt"
  cp third-party/Simple-Web-Server/LICENSE "$d/Simple-Web-Server.txt"
  cp third-party/moonlight-common-c/LICENSE.txt "$d/moonlight-common-c.txt"
  cp third-party/nanors/LICENSE "$d/nanors.txt" 2>/dev/null || true
  cp "$out"/cmake/_deps/boost-src/LICENSE_1_0.txt "$d/boost.txt" 2>/dev/null || true
  cat > "$d/README.txt" <<TXT
PlayNow Host contains the libraries in this folder. FFmpeg (LGPL/GPL), x264, x265 (GPL) and SVT-AV1 (BSD) come from
https://github.com/LizardByte/build-deps at the revision in third-party/build-deps of the source code:
https://github.com/kgy9948/PlayNowHost/tree/v$version
TXT
}

# what the program may expect from the computer it runs on
check() {
  local bin=$out/stage/bin/playnowhost bad
  bad=$(readelf -d "$bin" | sed -n 's/.*(NEEDED).*\[\(.*\)\]/\1/p' | grep -Ev '^(ld-linux.*|libc|libm|libmvec|libdl|libpthread|librt|libresolv|libpulse|libpulse-simple|libdrm|libgbm|libva|libva-drm|libva-x11|libX11|libwayland-client|libgio-2\.0|libgobject-2\.0|libglib-2\.0)\.so' || true)
  [ -z "$bad" ] || { echo "unexpected libraries: $bad"; exit 1; }
  local newest; newest=$(objdump -T "$bin" | grep -o 'GLIBC_[0-9.]*' | sort -Vu | tail -1)
  echo "newest glibc symbol: $newest"
  [ "$(printf '%s\nGLIBC_2.35\n' "$newest" | sort -V | tail -1)" = GLIBC_2.35 ] || { echo "needs a newer glibc than 2.35"; exit 1; }
  readelf -d "$bin" | grep NEEDED
  ls -la "$bin"
}

case ${1:-} in
  deps) deps ;;
  submodules) submodules ;;
  build) shift; build "$@" ;;
  check) check ;;
  *) sed -n '2,12p' "$0"; exit 2 ;;
esac
