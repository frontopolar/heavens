# Heavens

NASA's Astronomy Picture of the Day in Discord. Each server has its own schedule. Any member who can use the commands can change it.

- `/daily` starts daily posts in the current channel. The first schedule defaults to 08:00 America/Chicago.
- `/daily time:09:30 timezone:Europe/Paris` changes the time and channel. Use 24-hour time and an IANA time zone. Omitted options keep their previous values.
- `/daily-status` shows the schedule and whether the inviter has been recorded.
- `/daily-off` stops daily posts for this server.
- `/apod` posts the latest entry here. Try `/apod date:2014-09-18` for an archive entry. The archive starts at 1995-06-16.

Schedule replies are private. Pictures are posted in the channel. Click a title to open the original page, including videos. If the scheduled time has already passed, the bot tries to post today's entry when enabled or restarted. It retries failed daily posts after five minutes and skips dates already posted in that server. Manual lookups leave the schedule alone.

Uses NASA's [public feed](https://api.nasa.gov/assets/files/apod/APOD-APIs-and-RSS-info.pdf). No NASA key required. Media credits belong to the original contributors. See [APOD's usage notes](https://science.nasa.gov/apod/apod-faq/).

## Build

Use a 64-bit Linux system with a C90 compiler, GNU `make`, `pkg-config`, Concord 2.4.0, libcurl, cJSON, SQLite 3 and tzdata. On Debian, install the development packages for each library. Our [Concord package](https://github.com/frontopolar/concord-debian) provides `libdiscord-dev`.

```sh
make test
make release
build/release/apod --preview
build/release/apod --preview 2014-09-18
```

Preview prints a NASA entry without connecting to Discord.

Build as your normal user. `make` builds a debug binary in `build/debug/` with address and undefined behavior sanitizers. `make release` builds `build/release/apod`. Set `CC=clang` or `CC=gcc` to override `cc`. Run `make clean` when switching compilers. If the old service still runs from this checkout, migrate it before cleaning.

Run `make test` for offline tests, `make fmt` to format the code and `make check` to build, check formatting, lint and test. Formatting and linting use `clang-format` and `clang-tidy`.

## Discord

1. Create a dedicated application in the [Discord developer portal](https://discord.com/developers/applications). Keep the interactions endpoint blank. No privileged intents are needed.
2. Under Installation, enable Guild Install and select the `bot` and `applications.commands` scopes. Allow View Channels, Send Messages and Embed Links in the daily channel. Add View Audit Log for inviter tracking. Use the install link to add it to your server.
3. Open Bot in the developer portal and copy the bot token. Paste it only into the installer's hidden prompt.
4. Once online, run `/daily` in the desired channel. The bot registers server-only commands globally and needs no server or channel IDs on the host.

## Inviter tracking

When a server connects, Heavens looks for its own bot addition in [Discord's audit log](https://docs.discord.com/developers/resources/audit-log). It stores the user ID from the first verified match for each server. Changing the schedule, disabling posts or rejoining the server preserves that ID. It currently grants no special permissions.

Discord keeps these records for 45 days. If the invite lacked View Audit Log, temporarily grant that permission to the bot and run `/daily-status`. Check again after 10 seconds. Once it says the inviter was recorded, you can remove the permission. If the record is missing, the inviter stays unknown and all commands still work.

## Run it as a service

Build first, then install on a systemd host with Bash and `systemd-creds`. If you used the old shell installer, follow [the migration steps](#switch-from-the-old-installer) first.

```sh
make release
sudo make install-systemd
systemctl status apod.service
sudo journalctl -u apod.service -f
```

The first install prompts for the Discord bot token and stores it encrypted at `/etc/credstore.encrypted/apod.discord_token`. SQLite stores server settings, inviter IDs and the last successful daily post date in `/var/lib/apod/servers.sqlite3`.

The installer copies the binary to `/usr/local/libexec/apod` and the unit to `/etc/systemd/system/apod.service`. It reloads systemd, enables the service at boot and starts or restarts it. The service runs under a dynamic account and can write its state in `/var/lib/apod`.

### Service configuration

Edit `systemd/apod.service` in the checkout. Keep the first line so the install targets recognize the unit. `Wants=` and `After=` request `network-online.target` at startup. `Restart=on-failure` retries after `15s`. Each install refreshes boot links from `WantedBy=multi-user.target`. Keep any additional boot targets in `[Install]`.

Reapply unit changes with `sudo make install-systemd`. Rebuild first when the code changes.

```sh
git pull --ff-only && make release && sudo make install-systemd
```

To replace a credential, use the hidden prompt and restart the service.

```sh
sudo bash systemd/credentials.sh --token
sudo systemctl restart apod.service
```

`sudo make uninstall-systemd` stops and disables the service and removes the installed binary and unit. It keeps the database, encrypted credentials and systemd drop-ins. To stage files only, use `make install-systemd DESTDIR="$pkgdir"`. Both service targets skip credential setup and `systemctl` when `DESTDIR` is set.

### Switch from the old installer

An unmarked unit blocks installation. First use `systemctl cat apod.service` to confirm the old unit runs this checkout. Carry any custom settings into the new unit or a drop-in. Leave existing drop-ins in place.

For a unit created by `install-service.sh`, build the release and stop the old service. Back up `/var/lib/apod` while it is stopped. The new dynamic account can change the directory's ownership and move the data under `/var/lib/private` while keeping the original path available to the service.

```sh
make release
sudo systemctl disable --now apod.service
# Back up /var/lib/apod before continuing.
sudo mv -i /etc/systemd/system/apod.service /etc/systemd/system/apod.service.legacy
sudo systemctl daemon-reload
sudo make install-systemd
systemctl status apod.service
```
