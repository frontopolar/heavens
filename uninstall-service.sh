#!/usr/bin/env bash
set -eu
[[ $EUID == 0 ]] || { echo "Run with sudo." >&2; exit 1; }
systemctl disable --now apod.service
rm -f /etc/systemd/system/apod.service
systemctl daemon-reload
echo "Removed apod.service. Kept the server database and encrypted token."
