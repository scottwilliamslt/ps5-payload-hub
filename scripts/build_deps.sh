#!/usr/bin/env bash
# Build static mbedTLS + libcurl for ps5-payload-sdk
set -euo pipefail

SDK="${PS5_PAYLOAD_SDK:-/opt/ps5-payload-sdk}"
export PATH="$SDK/bin:$PATH"

export CC=prospero-clang
export CXX=prospero-clang++
export AR=prospero-ar
export NM=prospero-nm
export RANLIB=prospero-ranlib

TEMPDIR="$(mktemp -d)"
trap 'rm -rf -- "$TEMPDIR"' EXIT
cd "$TEMPDIR"

echo "=== 1. Building mbedTLS 3.6.0 ==="
curl -fsSL -o mbedtls.tar.gz https://github.com/Mbed-TLS/mbedtls/archive/refs/tags/v3.6.0.tar.gz
tar xf mbedtls.tar.gz
cd mbedtls-*
make CC=prospero-clang AR=prospero-ar RANLIB=prospero-ranlib CFLAGS="-Os" lib -j"$(nproc)"
mkdir -p "$SDK/target/include" "$SDK/target/lib"
cp -r include/mbedtls include/psa "$SDK/target/include/"
cp library/libmbedtls.a library/libmbedx509.a library/libmbedcrypto.a "$SDK/target/lib/"

cd "$TEMPDIR"

echo "=== 2. Building libcurl 8.12.1 ==="
curl -fsSL -o curl.tar.xz https://curl.se/download/curl-8.12.1.tar.xz
tar xf curl.tar.xz
cd curl-8.12.1
if [ -f src/tool_xattr.h ]; then
    sed -i 's|define USE_XATTR| |g' src/tool_xattr.h
fi
./configure --prefix="$SDK/target" \
            --host=x86_64-pc-freebsd \
            --enable-static --disable-shared \
            --with-mbedtls="$SDK/target" \
            --without-openssl \
            --without-libpsl \
            --without-zstd \
            --without-brotli \
            --without-nghttp2 \
            --disable-docs \
            --disable-manual \
            --disable-ftp --disable-ldap --disable-ldaps --disable-rtsp \
            --disable-proxy --disable-dict --disable-telnet --disable-tftp \
            --disable-pop3 --disable-imap --disable-smb --disable-smtp \
            --disable-gopher --disable-mqtt --disable-websockets
make -j"$(nproc)"
make install

echo "=== 3. Downloading Mozilla CA Bundle ==="
mkdir -p "$SDK/target/etc"
curl -fsSL -o "$SDK/target/etc/ca-bundle.crt" https://curl.se/ca/cacert.pem

echo "Done! Static mbedTLS + libcurl installed in $SDK/target"
