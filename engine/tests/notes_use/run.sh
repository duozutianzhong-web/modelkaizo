#!/bin/bash
# run.sh BUILD MODEL.mkp [FROM TO]: 60 requests about a made-up Obsidian vault with the real model, each in a fresh vault and a conversation of its own; what the
# files look like afterwards decides. Says of 1 to 30 what was wrong; of 31 to 60 only that it was, for those must not be improved on.
exec python3 "$(dirname "$0")/sixty.py" "$1/modelkaizo" "$2" "${3:-1}" "${4:-60}"
