#!/usr/bin/env bash
# Builds the static, PIC dependencies of libDirectXTexNetNative.so into $PREFIX.
# Usage: build_deps.sh <workdir> <prefix>   (CC/CXX may point at an old-glibc toolchain)
set -euo pipefail
W=${1:?workdir}; PREFIX=${2:?prefix}; mkdir -p "$W" "$PREFIX/include"
cd "$W"
clone() { [ -d "$2" ] || git clone -q --depth 1 --branch "$3" "$1" "$2"; }
clone https://github.com/microsoft/DirectX-Headers.git DirectX-Headers v1.618.2 || clone https://github.com/microsoft/DirectX-Headers.git DirectX-Headers main
clone https://github.com/microsoft/DirectXMath.git DirectXMath main
clone https://github.com/madler/zlib.git zlib v1.3.1
clone https://github.com/pnggroup/libpng.git libpng v1.6.47
clone https://github.com/libjpeg-turbo/libjpeg-turbo.git libjpeg-turbo 3.1.0
clone https://gitlab.com/libtiff/libtiff.git libtiff v4.7.0
C="-DCMAKE_BUILD_TYPE=Release -DCMAKE_POSITION_INDEPENDENT_CODE=ON -DCMAKE_INSTALL_PREFIX=$PREFIX -DCMAKE_PREFIX_PATH=$PREFIX -G Ninja"
cmake -S DirectX-Headers -B DirectX-Headers/b $C -DDXHEADERS_BUILD_TEST=OFF -DDXHEADERS_BUILD_GOOGLE_TEST=OFF >/dev/null && cmake --build DirectX-Headers/b >/dev/null && cmake --install DirectX-Headers/b >/dev/null
cmake -S DirectXMath -B DirectXMath/b $C >/dev/null && cmake --install DirectXMath/b >/dev/null
# sal.h for non-Windows, same file vcpkg's directxmath port uses
[ -f "$PREFIX/include/sal.h" ] || curl -sfL -o "$PREFIX/include/sal.h" https://raw.githubusercontent.com/dotnet/runtime/v8.0.1/src/coreclr/pal/inc/rt/sal.h
cmake -S zlib -B zlib/b $C -DZLIB_BUILD_EXAMPLES=OFF >/dev/null && cmake --build zlib/b >/dev/null && cmake --install zlib/b >/dev/null
rm -f "$PREFIX"/lib/libz.so*   # force static zlib
cmake -S libpng -B libpng/b $C -DPNG_SHARED=OFF -DPNG_TESTS=OFF -DPNG_TOOLS=OFF -DZLIB_ROOT=$PREFIX >/dev/null && cmake --build libpng/b >/dev/null && cmake --install libpng/b >/dev/null
cmake -S libjpeg-turbo -B libjpeg-turbo/b $C -DENABLE_SHARED=OFF -DWITH_TURBOJPEG=OFF -DCMAKE_INSTALL_LIBDIR=lib >/dev/null && cmake --build libjpeg-turbo/b >/dev/null && cmake --install libjpeg-turbo/b >/dev/null
cmake -S libtiff -B libtiff/b $C -DBUILD_SHARED_LIBS=OFF -Dtiff-tools=OFF -Dtiff-tests=OFF -Dtiff-contrib=OFF -Dtiff-docs=OFF \
  -Dzlib=ON -Djpeg=ON -Dlzma=OFF -Dzstd=OFF -Dwebp=OFF -Djbig=OFF -Dlerc=OFF -Dlibdeflate=OFF -Dold-jpeg=OFF -Dpixarlog=ON -Dcxx=OFF >/dev/null \
  && cmake --build libtiff/b >/dev/null && cmake --install libtiff/b >/dev/null
echo "deps ok in $PREFIX"; ls "$PREFIX/lib"
