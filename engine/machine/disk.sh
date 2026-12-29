# Runs in the small PC as root when its disk is made, in a root folder that lies in memory: puts the programs $PARTS there and writes all of it to the
# last disk. Not compressed, as unpacking would take the slow processor longer than reading does.
set -e
echo 'nameserver 127.0.0.1' > /etc/resolv.conf
printf 'http://dl-cdn.alpinelinux.org/alpine/v3.25/%s\n' main community > /etc/apk/repositories
apk add --no-cache --no-progress $PARTS
addgroup -g 1000 user; adduser -D -H -u 1000 -G user -h /home/user user
apk add -q --no-cache --no-progress -p /tmp/tools --initdb --keys-dir /etc/apk/keys --repositories-file /etc/apk/repositories squashfs-tools
LD_LIBRARY_PATH=/tmp/tools/usr/lib:/tmp/tools/lib /tmp/tools/usr/bin/mksquashfs / /dev/vdb -noappend -one-file-system -noI -noD -noF -noX -no-progress -quiet
sync; du -sxk / | cut -f1
