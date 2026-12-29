#!/usr/bin/env bash
# Prompt only for missing credentials unless explicitly rotating one.
set +x
set -euo pipefail
umask 077
store=/etc/credstore.encrypted
[[ $EUID == 0 ]] || { echo "Run with sudo." >&2; exit 1; }

save() {
    local name=$1 prompt=$2 action=${3:-create} value
    if [[ $action == create && -s $store/$name ]]; then return; fi
    read -rsp "$prompt (hidden): " value
    echo
    [[ -n $value ]] || { echo "Empty credential. No change." >&2; exit 1; }
    if [[ $name == *.discord_token && ! $value =~ ^[A-Za-z0-9_-]+\.[A-Za-z0-9_-]+\.[A-Za-z0-9_-]+$ ]]; then
        echo "Expected a complete Discord bot token. No change." >&2
        exit 1
    fi
    install -d -m 700 "$store"
    tmp=$(mktemp "$store/.$name.XXXXXXXX")
    trap 'rm -f -- "$tmp"' EXIT
    printf '%s' "$value" | systemd-creds encrypt --with-key=host --name="$name" - - > "$tmp"
    unset value
    mv -fT "$tmp" "$store/$name"
    trap - EXIT
}

if [[ $# == 0 ]]; then
    save apod.discord_token "Discord bot token"
elif [[ $# == 1 && $1 == --token ]]; then
    save apod.discord_token "Discord bot token" replace
else
    echo "usage: $0 [--token]" >&2
    exit 1
fi
