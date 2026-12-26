#!/bin/bash
# Cross-build for Windows with mingw (g++-mingw-w64-x86-64-posix): win.sh BUILD-FOLDER, from the root of the repository
cmake -S engine -B "$1" -DCMAKE_BUILD_TYPE=Release -DCMAKE_SYSTEM_NAME=Windows -DCMAKE_SYSTEM_PROCESSOR=x86_64 -DCMAKE_CXX_COMPILER=x86_64-w64-mingw32-g++-posix -DCMAKE_EXE_LINKER_FLAGS=-static -DCMAKE_CXX_STANDARD_LIBRARIES="-lws2_32 -lpsapi -lshell32" -DCMAKE_CXX_FLAGS=-DNOMINMAX || exit
cmake --build "$1" -j2 --target modelkaizo
