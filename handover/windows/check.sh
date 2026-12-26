#!/bin/bash
# check.sh REPOSITORY: cross-compiles the engine for Windows and runs the tests under Wine. python3 needs numpy and gguf.
H=$(cd "$(dirname "$0")" && pwd); R=$(cd "$1" && pwd); export WINDOWS_DIR=${WINDOWS_DIR:-/tmp/windows}; B=$WINDOWS_DIR/build; mkdir -p $B
cmake -S $R/engine -B $B -DCMAKE_TOOLCHAIN_FILE=$H/mingw.cmake -DCMAKE_EXE_LINKER_FLAGS=-s >/dev/null && cmake --build $B -j2 || exit 1
for t in test_platform "test_async_read 5" test_web_search test_chat_format test_answer test_system_load test_kernels; do echo "== $t"; set -- $t; timeout 120 $H/wine.sh $B/$1.exe ${2-} 2>&1 | tail -15; echo "exit ${PIPESTATUS[0]}"; done
printf '#!/bin/bash\nexec %s/wine.sh %s/modelkaizo.exe "$@"\n' $H $B > $WINDOWS_DIR/modelkaizo; chmod +x $WINDOWS_DIR/modelkaizo
for p in 1/3 2/3 3/3; do python3 $R/engine/tests/tiny/run.py $WINDOWS_DIR/modelkaizo $p; done
