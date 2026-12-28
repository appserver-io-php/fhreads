#!/usr/bin/env bash
# Fetches and builds the extensions that bench/run.sh compares with, all in build/.
# usage: bench/rivals.sh [parallel] [swoole]     (default: both)
# Needs build/php-release (PHP 8.6) and build/php85-release: Swoole and pmmpthread do
# not support PHP 8.6 yet. All of them with -O2, like fhreads.
set -euo pipefail
build=$(cd "$(dirname "$0")/.." && pwd)/build
export PATH=/opt/homebrew/bin:$PATH CFLAGS="-g -O2" CXXFLAGS="-g -O2"

make_ext() { # make_ext <dir> <php> <repository> <tag> <configure options...>
	local dir=$build/$1 php=$build/$2 repo=$3 tag=$4; shift 4
	rm -rf "$dir"
	git -c advice.detachedHead=false clone -q --depth 1 -b "$tag" "$repo" "$dir"
	(cd "$dir" && "$php/bin/phpize" && ./configure --with-php-config="$php/bin/php-config" "$@" && make -j8) > "$dir.log" 2>&1 \
		|| { grep -E 'error' "$dir.log" | head >&2; echo "$dir failed, see $dir.log" >&2; return 1; }
	ls "$dir"/modules/*.so
}
[ $# -gt 0 ] || set -- parallel swoole
for name; do case $name in
	parallel) make_ext parallel-1.2.16 php-release https://github.com/krakjoe/parallel v1.2.16 --enable-parallel ;;
	swoole) make_ext swoole-6.3.3 php85-release https://github.com/swoole/swoole-src v6.3.3 --enable-swoole --enable-swoole-thread \
		--disable-brotli --disable-zstd ;;
	*) echo "unknown: $name" >&2; exit 2 ;;
esac; done
