#!/bin/bash
# run.sh BUILD SMALL.mkp: which passage the search puts under which name. 21 requests with invented people, works and products; `curl` here stands in for the search service, nothing leaves the machine.
here=$(cd "$(dirname "$0")" && pwd); build=$(cd "$1" && pwd); model=$(realpath "$2"); export WHO; WHO=$(mktemp -d); trap 'rm -rf "$WHO"' EXIT; mkdir "$WHO/bin" "$WHO/chats"
cp "$here/a.json" "$WHO/"; cp "$here/curl" "$WHO/bin/"; chmod +x "$WHO/bin/curl"
g++ -std=c++20 -O1 -w -I"$here/../../src" "$here/who.cpp" "$build"/*.a -lpthread -o "$WHO/who" || exit 1
PATH="$WHO/bin:$PATH" "$WHO/who" "$model" "$WHO/chats" "$WHO/a.json" "$WHO/out-new-a.json" && python3 -I "$here/tally.py" a new
