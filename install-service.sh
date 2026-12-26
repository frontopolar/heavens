#!/usr/bin/env bash
set +x
set -euo pipefail

cd "$(dirname "$0")"
dir=$(pwd -P)
owner=$(stat -c %U "$dir")
group=$(id -gn "$owner")
key=/etc/credstore.encrypted/apod.discord_token
[[ $EUID == 0 ]] || { echo "Run with sudo." >&2; exit 1; }
[[ $owner != root && $dir =~ ^/[a-zA-Z0-9_./-]+$ ]] || { echo "Use a non-root checkout without spaces." >&2; exit 1; }
[[ $# == 0 || $1 == --token ]] || { echo "usage: $0 [--token]" >&2; exit 1; }

pkg-config --exists 'concord = 2.4.0' libcurl libcjson sqlite3 || { echo "Install Concord 2.4.0, libcurl, libcjson and SQLite development files." >&2; exit 1; }
runuser -u "$owner" -- make -s release
umask 077
if [[ ! -s $key || ${1:-} == --token ]]; then
    install -d -m 700 /etc/credstore.encrypted
    read -rsp "Discord bot token (hidden): " token
    echo
    if [[ ! $token =~ ^[A-Za-z0-9_-]+\.[A-Za-z0-9_-]+\.[A-Za-z0-9_-]+$ ]]; then
        unset token
        echo "Expected the bot token from Discord Developer Portal > Bot > Reset Token. Check that you copied the entire token. No credentials changed." >&2
        exit 1
    fi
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
if systemctl is-failed --quiet apod.service; then systemctl reset-failed apod.service; fi
systemctl restart apod.service
echo "Started apod. Check the connection with journalctl -u apod -n 15 --no-pager."
