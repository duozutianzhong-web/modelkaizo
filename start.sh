#!/bin/sh
# Starts modelkaizo from the folder of this file and downloads it first if it is missing: ./start.sh
set -eu
cd "$(dirname "$0")"
# Opened from a file manager there is no window to see or answer anything in: get one.
if [ ! -t 0 ] && [ ! -t 1 ] && [ -n "${DISPLAY:-}${WAYLAND_DISPLAY:-}" ] && [ -z "${MODELKAIZO_WINDOW:-}" ]; then
    export MODELKAIZO_WINDOW=1
    for t in "x-terminal-emulator -e" "gnome-terminal --" "ptyxis --" "konsole -e" "xfce4-terminal -x" "xterm -e"; do
        command -v "${t%% *}" > /dev/null && exec $t "$PWD/start.sh" "$@"
    done
fi
finish() { printf '%s\n' "$1"; [ ! -t 0 ] || { printf 'Enterを押すと閉じます。'; read -r _; }; exit 1; }
part=modelkaizo-linux.part; trap 'rm -f $part; exit 1' HUP INT TERM
program=./modelkaizo; [ -x $program ] || [ ! -x build/modelkaizo ] || program=build/modelkaizo
if [ ! -x $program ]; then
    [ "$(uname -m)" = x86_64 ] || finish 'このPCのCPUでは使えません(x86-64のPCが必要です)。'
    from=https://github.com/duozutianzhong-web/modelkaizo/releases/latest/download/modelkaizo-linux.tar.gz
    printf '本体の modelkaizo がこのフォルダにありません。次の場所から数MBをダウンロードします。\n  %s\nよろしいですか? はい → y、いいえ → n を入力してEnter: ' "$from"
    read -r answer || answer=; case $answer in y|Y|ｙ|yes|はい) ;; *) finish 'やめました。' ;; esac
    { if command -v curl > /dev/null; then curl --proto =https -fL -o $part "$from"; else wget --no-hsts -O $part "$from"; fi &&
      tar -xzf $part --strip-components=1 modelkaizo/modelkaizo && rm $part; } || { rm -f $part; finish 'ダウンロードできませんでした。インターネットのつながりを確かめて、もう一度試してください。'; }
fi
rm -f $part; trap - HUP INT TERM
$program start "$@" || finish ''
