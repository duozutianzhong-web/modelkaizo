#!/bin/bash
# wine.sh PROGRAM.exe ARGS...: a clean environment, so that proxy settings and the like do not leak in
D=${WINDOWS_DIR:-/tmp/windows}; mkdir -p $D
exec env -i HOME=$D PATH=/usr/bin:/bin WINEPREFIX=$D/prefix WINEDEBUG=${WINEDEBUG--all} LC_ALL=C.UTF-8 MK_ISA=${MK_ISA-} wine "$@"
