# apod

NASA's Astronomy Picture of the Day in Discord. One server, one daily channel.

- `/apod` posts the latest entry in the channel where you ask.
- `/apod date:2014-09-18` looks up a date in the archive, starting at 1995-06-16.
- The daily post uses your configured local date and time. Click the title for the original page, including videos.

Uses NASA's [public feed](https://api.nasa.gov/assets/files/apod/APOD-APIs-and-RSS-info.pdf). No NASA key required. Media credits belong to the original contributors. See [APOD's usage notes](https://science.nasa.gov/apod/apod-faq/).

## Build

Use a 64-bit Linux system with GCC, GNU make, pkg-config, Concord 2.4.0, libcurl and cJSON. On Debian, install the development packages for each library. Our [Concord package](https://github.com/frontopolar/concord-debian) provides `libdiscord-dev`.

```sh
make test
make release
build/release/apod --preview
build/release/apod --preview 2014-09-18
```

Preview prints a NASA entry without connecting to Discord. The debug build uses address and undefined behavior sanitizers. Run `make check` for formatting, lint and tests (tested with clang-format 20 and clang-tidy 19).

## Discord

1. Create a dedicated application in the [Discord developer portal](https://discord.com/developers/applications). Keep the interactions endpoint blank. No privileged intents are needed.
2. Under Installation, enable Guild Install and select the `bot` and `applications.commands` scopes. Allow View Channels, Send Messages and Embed Links. Use the install link to add it to your server.
3. Enable Developer Mode in Discord under Advanced, then copy the ID of the daily text channel. Check the channel permissions too.
4. In the developer portal, open Bot and get the bot token. Paste it only into the installer's hidden prompt. Anyone who has it can run the bot.

The bot looks up the server from the channel ID and registers the command there. Use Discord's integration settings to control who can run it and where.

## Run it as a service

Use a checkout owned by the unprivileged account that will run the bot. Run the installer from that directory on a systemd host.

```sh
sudo bash install-service.sh
```

Enter the channel ID, local time in 24-hour HH:MM format, time zone and bot token. Press Enter at the time and zone prompts for 08:00 America/Chicago. The installer enables the service at boot and starts it immediately.

If the time has already passed, the bot tries to post today's entry on startup. It retries failed daily lookups and sends after five minutes. On success it saves the date in `/var/lib/apod/last-post` so ordinary restarts skip that day. Manual lookups leave the schedule alone.

Settings live in `/etc/apod.conf`. The token is encrypted for this host at `/etc/credstore.encrypted/apod.discord_token` and passed via systemd credentials.

```sh
sudo systemctl status apod
sudo journalctl -u apod -f
sudo bash install-service.sh --configure  # change channel, time or zone
sudo bash install-service.sh --token      # replace a rotated token
git pull --ff-only && sudo bash install-service.sh
sudo bash uninstall-service.sh           # remove the service, keep data and settings
```
