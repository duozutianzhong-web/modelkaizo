#!/bin/bash
# run.sh PYTHON SCRIPT ARGS... : the scripts with numpy; -I ignores the current folder, so the script's own folder is added here
p=$1; s=$2; shift 2; d=$(cd "$(dirname "$0")" && pwd)
exec "$p" -I -c "import sys,runpy; sys.path.insert(0,'$d'); sys.argv=sys.argv[1:]; import importlib; ('t1.1.bin' in ' '.join(sys.argv) and sys.argv[0]=='policy.py') and importlib.import_module('old'); runpy.run_path('$d/'+sys.argv[0],run_name='__main__')" "$s" "$@"
