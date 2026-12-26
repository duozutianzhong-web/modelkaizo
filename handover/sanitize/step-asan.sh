[ -f asan/build.ninja ] || cmake -G Ninja -S tree/engine -B asan -DCMAKE_BUILD_TYPE=None -DCMAKE_CXX_FLAGS="-fsanitize=address,undefined,float-cast-overflow -fno-sanitize=vptr -fno-omit-frame-pointer" -DCMAKE_EXE_LINKER_FLAGS="-fsanitize=address,undefined,float-cast-overflow -fno-sanitize=vptr -fno-omit-frame-pointer" >/dev/null || exit 1
exec ninja -k 0 -C asan -j2 modelkaizo test_web_search
