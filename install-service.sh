#!/usr/bin/env bash
set +x
set -euo pipefail

cd "$(dirname "$0")"
dir=$(pwd -P)
owner=$(stat -c %U "$dir")
group=$(id -gn "$owner")
conf=/etc/apod.conf
key=/etc/credstore.encrypted/apod.discord_token
[[ $EUID == 0 ]] || { echo "Run with sudo." >&2; exit 1; }
[[ $owner != root && $dir =~ ^/[a-zA-Z0-9_./-]+$ ]] || { echo "Use a non-root checkout without spaces." >&2; exit 1; }
[[ $# == 0 || $1 == --configure || $1 == --token ]] || { echo "usage: $0 [--configure|--token]" >&2; exit 1; }

pkg-config --exists 'concord = 2.4.0' libcurl libcjson || { echo "Install Concord 2.4.0, libcurl and libcjson development files." >&2; exit 1; }
runuser -u "$owner" -- make -s release
umask 077
if [[ ! -f $conf || ${1:-} == --configure ]]; then
    read -rp "Discord channel ID for daily posts: " channel
    read -rp "Time of day, HH:MM [08:00]: " at
    read -rp "Time zone [America/Chicago]: " zone
    at=${at:-08:00}
    zone=${zone:-America/Chicago}
    [[ $channel =~ ^[1-9][0-9]{16,19}$ ]] || { echo "Copy the channel ID from Discord." >&2; exit 1; }
    [[ $at =~ ^([01][0-9]|2[0-3]):[0-5][0-9]$ ]] || { echo "Use a 24-hour time like 08:00." >&2; exit 1; }
    [[ $zone =~ ^[A-Za-z0-9_+/-]+$ && -f /usr/share/zoneinfo/$zone ]] || { echo "Unknown time zone." >&2; exit 1; }
    printf 'APOD_CHANNEL=%s\nAPOD_TIME=%s\nTZ=%s\n' "$channel" "$at" "$zone" > "$conf"
fi

if [[ ! -s $key || ${1:-} == --token ]]; then
    install -d -m 700 /etc/credstore.encrypted
    read -rsp "Discord bot token (hidden): " token
    echo
    [[ -n $token && $token != *[[:space:]]* ]] || { echo "Invalid token." >&2; exit 1; }
    tmp=$(mktemp /etc/credstore.encrypted/.apod.XXXXXXXX)
    trap 'rm -f -- "$tmp"' EXIT
    printf '%s' "$token" | systemd-creds encrypt --with-key=host --name=apod.discord_token - - > "$tmp"
    unset token
    mv -f "$tmp" "$key"
    trap - EXIT
fi

umask 022
sed -e "s|__DIR__|$dir|g" -e "s|__USER__|$owner|g" -e "s|__GROUP__|$group|g" \
    systemd/apod.service > /etc/systemd/system/apod.service
systemctl daemon-reload
systemctl enable apod.service
systemctl restart apod.service
echo "Started apod. Check the connection with journalctl -u apod -n 15 --no-pager."
