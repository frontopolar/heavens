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

Use a 64-bit Linux system with GCC, GNU make, pkg-config, Concord 2.4.0, libcurl, cJSON, SQLite 3 and tzdata. On Debian, install the development packages for each library. Our [Concord package](https://github.com/frontopolar/concord-debian) provides `libdiscord-dev`.

```sh
make test
make release
build/release/apod --preview
build/release/apod --preview 2014-09-18
```

Preview prints a NASA entry without connecting to Discord. The debug build uses address and undefined behavior sanitizers. Run `make check` for formatting, lint and tests (tested with clang-format 20 and clang-tidy 19).

## Discord

1. Create a dedicated application in the [Discord developer portal](https://discord.com/developers/applications). Keep the interactions endpoint blank. No privileged intents are needed.
2. Under Installation, enable Guild Install and select the `bot` and `applications.commands` scopes. Allow View Channels, Send Messages and Embed Links in the daily channel. Add View Audit Log for inviter tracking. Use the install link to add it to your server.
3. Open Bot in the developer portal and copy the bot token. Paste it only into the installer's hidden prompt.
4. Once online, run `/daily` in the desired channel. The bot registers server-only commands globally and needs no server or channel IDs on the host.

## Inviter tracking

When a server connects, Heavens looks for its own bot addition in [Discord's audit log](https://docs.discord.com/developers/resources/audit-log). It stores the user ID from the first verified match for each server. Changing the schedule, disabling posts or rejoining the server preserves that ID. It currently grants no special permissions.

Discord keeps these records for 45 days. If the invite lacked View Audit Log, temporarily grant that permission to the bot and run `/daily-status`. Check again after 10 seconds. Once it says the inviter was recorded, you can remove the permission. If the record is missing, the inviter stays unknown and all commands still work.

## Run it as a service

Use a checkout owned by the unprivileged account that will run the bot. Run the installer from that directory on a systemd host.

```sh
sudo bash install-service.sh
```

The installer prompts for the token once, starts the service and enables it on boot. The encrypted credential lives at `/etc/credstore.encrypted/apod.discord_token`. SQLite stores the server ID, inviter ID when known, daily channel, time, time zone and last successful daily date in `/var/lib/apod/servers.sqlite3`.

```sh
sudo systemctl status apod
sudo journalctl -u apod -f
sudo bash install-service.sh --token    # replace a rotated token
sudo bash install-service.sh            # rebuild and restart after an update
sudo bash uninstall-service.sh          # remove the service, keep data and token
```
