#!/usr/bin/env bash
# The unit tests with the sanitizers of GCC, on Linux: sanitize.sh address|thread [BUILD_FOLDER [PART/PARTS | notes | changes]]
# address: also undefined behaviour and leaks. Every allocation gets its exact size, so that one byte too far is seen.
# PART/PARTS, like 1/3: also so many of the tiny models, see tiny/run.py, and the unit tests only with the first part; needs numpy and gguf. notes: instead of all that, what the chat writes into notes by itself; changes: what it changes in them when told to.
set -e; here=$(cd "$(dirname "$0")" && pwd); build=${2:-$here/../../build-$1}; mkdir -p "$build/src"; build=$(cd "$build" && pwd)
case $1 in address) flags='-fsanitize=address,undefined,float-cast-overflow -fno-sanitize=vptr';; thread) flags=-fsanitize=thread;; *) sed -n 2p "$0"; exit 1;; esac
rm -rf "$build/src"; mkdir "$build/src"; cp -r "$here/../../engine" "$here/../../web" "$build/src/"; cd "$build/src/engine"
change() { grep -qF -- "$2" "$1" || { echo "$1 has no longer: $2"; exit 1; }; sed -i "s|$2|$3|" "$1"; }
change src/platform.cpp 'kHuge = size_t(2) << 20' 'kHuge = size_t(1) << 60'
change src/platform.cpp 'posix_memalign(&p, kPage, align_up(n, kPage))' 'posix_memalign(\&p, kPage, n)'
change CMakeLists.txt '-O3 ' '-O1 -g1 '
cmake -S . -B "$build" -DCMAKE_BUILD_TYPE=None -DCMAKE_CXX_FLAGS="$flags -fno-omit-frame-pointer" -DCMAKE_EXE_LINKER_FLAGS="$flags"
cmake --build "$build" --parallel "${JOBS:-$(nproc)}"
export RUN_LIMIT=600 UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 TSAN_OPTIONS=history_size=4
case $3 in notes|changes) exec "${PYTHON:-python3}" "$here/notes.py" "$build/modelkaizo" $([ $3 = notes ] && echo writing || echo changing);; esac
case $3 in ''|1/*) ctest --test-dir "$build" --output-on-failure --exclude-regex '^speed$';; esac  # code that checks itself is slow
[ -z "$3" ] || "${PYTHON:-python3}" "$here/tiny/run.py" "$build/modelkaizo" "$3"
