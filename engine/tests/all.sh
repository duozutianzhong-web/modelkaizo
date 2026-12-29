#!/usr/bin/env bash
# Builds everything and runs all tests, one line for each group: all.sh [BUILD_FOLDER [GROUP...]], such as all.sh build models sweep:1/2
# Needs numpy and gguf for Python: PYTHON names one that has them, otherwise they are installed into the build folder. A group whose
# tools are missing is left out, and its line says so: older processors need qemu-x86_64, the page needs node with playwright.
# JOBS = how many cores to use. BUILD_FOLDER/tests has what the groups wrote; what went wrong is shown at the end.
here=$(cd "$(dirname "$0")" && pwd); build=${1:-$here/../../build}; mkdir -p "$build/tests" && build=$(cd "$build" && pwd) || exit 1
only=${*:2}; export NODE_PATH=${NODE_PATH:-$(npm root -g 2> /dev/null)} JOBS=${JOBS:-${CMAKE_BUILD_PARALLEL_LEVEL:-$(nproc)}} PYTHONDONTWRITEBYTECODE=1 PYTHONUTF8=1; waiting=() failed=()
ours=$build/venv/bin/python; [ "$OS" = Windows_NT ] && ours=$build/venv/Scripts/python.exe
python=${PYTHON:-python3}; [ -z "$PYTHON" ] && [ -f "$ours" ] && python=$ours

group() {  # NAME COMMAND...; exit code 77 = cannot run here, for the reason in the last line
    local name=$1 from=$SECONDS code out; out=$build/tests/$1.txt; shift; "$@" > "$out" 2>&1; code=$?
    case $code in 0) printf '%-12s ok     %3d s\n' "$name" $((SECONDS - from));; 77) printf '%-12s left out: %s\n' "$name" "$(tail -n 1 "$out")"; code=0;;
    *) printf '%-12s FAILED %3d s\n' "$name" $((SECONDS - from));; esac; return $code
}
wanted() { known+=" $1 "; [[ " modules build ${only:-$1} " = *" $1"[\ :]* ]]; }
part() { local g; for g in $only; do [[ $g != $1:* ]] || echo "${g#*:}"; done; }
alone() { ! wanted "$1" || group "$@" || failed+=("$1"); }  # what keeps all cores busy
aside() { ! wanted "$1" || { group "$@" & waiting+=("$!:$1"); }; }  # what mostly waits
finish() {
    local w; for w in "${waiting[@]}"; do wait "${w%%:*}" || failed+=("${w#*:}"); done; waiting=()
    for w in "${failed[@]}"; do printf '\n== %s\n' "$w"; grep -av '^ok\| ok$' "$build/tests/$w.txt" | tail -n 100; done; [ ${#failed[@]} = 0 ]
}
compile() {  # the unit tests only for the groups that run them
    local what=--target\ modelkaizo; [[ " $only " = *" update "* || " $only " = *" server "* ]] && what+=' modelkaizo_trial'; [[ " $only " = *" workshop "* ]] && what+=' test_workshop'; [[ " ${only:-parts} " = *" parts "* || " $only " = *" older "* || " $only " = *" fetch "* ]] && what=
    cmake -S "$here/.." -B "$build" -DCMAKE_BUILD_TYPE=Release && cmake --build "$build" --config Release --parallel "$JOBS" $what || return 1
    [ "$OS" = Windows_NT ] || ! wanted coding || cmake --build "$build" --parallel "$JOBS" --target modelkaizo_bench
}
modules() { "$python" -c 'import numpy, gguf' || { "$python" -m venv "$build/venv" && "$ours" -m pip install -q numpy gguf; }; }
start() { "$python" "$here/start/run.py" "$program" && "$python" "$here/start/cards.py" "$program" && { [[ $program != *.exe ]] || "$python" "$here/start/bat.py" "$here/../../start.bat"; }; }
server() { "$python" "$here/server.py" "$program" && "$python" "$here/workshop/serve.py" "$program" "$trial"; }  # the second: files, runs and permissions of the small PC
workshop() {  # the small PC: made with programs from Alpine, then its host side and its guest
    local at=$build/tests/pc; rm -rf "$at"; mkdir -p "$at"; "$bin/test_workshop${program#$bin/modelkaizo}" "$at" "$program" machine --translate 0 && "$python" "$here/workshop/guest.py" "$at/pc/kernel" "$at/pc/disk.img" "$program" machine --translate 0
}
older() {
    command -v qemu-x86_64 || { echo 'needs qemu-x86_64'; return 77; }
    local cpu; for cpu in Nehalem Haswell; do echo "$cpu"; qemu-x86_64 -cpu $cpu "$bin/test_kernels" || return 1; qemu-x86_64 -cpu $cpu "$program" help; [ $? = 1 ] || return 1; done  # 1: no such command
}

aside modules modules; alone build compile; finish || exit 1
"$python" -c 'import numpy, gguf' 2> /dev/null || python=$ours
bin=$build; [ -d "$build/Release" ] && bin=$build/Release; program=$bin/modelkaizo; [ -f "$program.exe" ] && program=$program.exe; trial=$bin/modelkaizo_trial${program#$bin/modelkaizo}
alone parts ctest --test-dir "$build" -C Release --verbose; alone models "$python" "$here/tiny/run.py" "$program" $(part models); alone server server
aside older older; aside start start; aside update "$python" "$here/start/update.py" "$trial"; aside search "$python" "$here/search.py" "$program"; aside notes "$python" "$here/notes.py" "$program" $(part notes)
aside coding "$python" "$here/coding.py" "$bin/modelkaizo_bench"
aside fetch "$python" "$here/fetch.py" "$program"
alone workshop workshop
aside page node "$here/page/check.js"
alone sweep "$python" "$here/tiny/sweep.py" "$program" $(part sweep); alone kill "$python" "$here/tiny/kill.py" "$program"; alone files "$python" "$here/files.py" "$program"; alone places "$python" "$here/places.py" "$program"
for g in $only; do [[ $known = *" ${g%:*} "* ]] || { echo "no group $g, there are$known"; exit 1; }; done
finish; bad=$?; echo "$([ $bad = 0 ] && echo 'all passed' || echo 'NOT all passed') in $SECONDS s"; exit $bad
