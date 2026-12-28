#!/usr/bin/env bash
# Runs inside docker build: configures, builds and installs one PHP variant.
set -euo pipefail
variant=$1 jobs=$2

# debug: gcc -> HYBRID VM. asan/tsan: clang, as the sanitizers need it.
# --enable-debug-assertions = ZEND_DEBUG, but keeps the optimisation level.
case $variant in
	debug) cc=gcc cxx=g++ flags="-g" ld="" opts=(--enable-debug) ;;
	asan)  cc=clang cxx=clang++ flags="-g -O1 -fno-omit-frame-pointer" ld=""
	       opts=(--enable-debug-assertions --enable-address-sanitizer --enable-undefined-sanitizer) ;;
	# PHP has no --enable-thread-sanitizer.
	tsan)  cc=clang cxx=clang++ flags="-g -O1 -fno-omit-frame-pointer -fsanitize=thread" ld="-fsanitize=thread"
	       opts=(--enable-debug-assertions) ;;
	*) echo "unknown variant: $variant" >&2; exit 2 ;;
esac

# What an extension has to be compiled with to match this PHP.
case $variant in
	asan) ext="$flags -fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-sanitize=object-size,function" ;;
	*)    ext=$flags ;;
esac
printf 'export CC=%q CXX=%q CFLAGS=%q LDFLAGS=%q\n' "$cc" "$cxx" "$ext" "$ld" > /etc/fh-ext.env

export CC=$cc CXX=$cxx CFLAGS=$flags CXXFLAGS=$flags LDFLAGS=$ld
# No leak checks for the helper programs configure and make run.
export ASAN_OPTIONS=detect_leaks=0

cd /usr/src/php-src
./buildconf --force
mkdir /usr/src/obj && cd /usr/src/obj
/usr/src/php-src/configure --prefix=/opt/php --with-config-file-path=/opt/php/etc \
	--disable-all --enable-cli --enable-zts "${opts[@]}" \
	--enable-sockets --enable-pcntl --enable-posix --enable-tokenizer --enable-session
make -j"$jobs"
make install
rm -rf /usr/src/obj
