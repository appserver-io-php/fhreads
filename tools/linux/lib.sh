# Shared by build.sh, test.sh and run.sh. Sets variables, defines functions.
here=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
root=$(cd "$here/../.." && pwd)
php_tag=php-8.6.1

check_variant() {
	case ${1:-} in debug|asan|tsan) ;; *) usage; exit 2 ;; esac
	variant=$1 image=fhreads-linux:$1
}

build_image() {
	# A clean export of the tag: the checkout itself contains macOS build files.
	local src=$root/build/linux/php-src
	if [ ! -f "$src/.tag-$php_tag" ]; then
		rm -rf "$src" && mkdir -p "$src"
		git -C "$root/php-src" archive "$php_tag" | tar -x -C "$src"
		touch "$src/.tag-$php_tag"
	fi
	docker build -t "$image" --build-context php="$src" \
		--build-arg VARIANT="$variant" --build-arg JOBS="${JOBS:-8}" "$here"
}

ensure_image() {
	docker image inspect "$image" >/dev/null 2>&1 || build_image
}

# in_container <ext dir> <docker args...> -- <container.sh args...>
# The project is mounted read-only. Object files live in a named volume, so
# later builds are incremental. seccomp/ptrace: TSan has to switch off ASLR,
# LeakSanitizer attaches to the process, gdb wants both.
in_container() {
	local ext=$1; shift
	local dargs=()
	while [ "$1" != -- ]; do dargs+=("$1"); shift; done; shift
	docker run --rm --init --security-opt seccomp=unconfined --cap-add SYS_PTRACE \
		-v "$root:/project:ro" -v "$ext:/ext:ro" -v "fhreads-linux-$variant:/work" \
		${dargs[@]+"${dargs[@]}"} "$image" bash /project/tools/linux/container.sh "$@"
}
