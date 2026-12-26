#include "server.h"
#include "check.h"

#include <stdlib.h>
#include <string.h>

/* Hold an audit request until the test supplies Discord's response. */
static struct discord_ret_audit_log pending;
static uint64_t                     requested;

const struct discord_user* discord_get_self(struct discord* client)
{
    static struct discord_user bot;
    (void)client;
    bot.id = 10;
    return &bot;
}

CCORDcode discord_get_guild_audit_log(struct discord* client, u64snowflake guild,
                                      struct discord_get_guild_audit_log* params, struct discord_ret_audit_log* ret)
{
    (void)client;
    CHECK(params->action_type == DISCORD_AUDIT_LOG_BOT_ADD);
    CHECK(params->limit == 100);
    requested = guild;
    pending = *ret;
    return CCORD_PENDING;
}

static void respond(int permitted)
{
    struct discord_response          response = { 0 };
    struct discord_audit_log         log = { 0 };
    struct discord_audit_log_entries entries = { 0 };
    struct discord_audit_log_entry   e[3];
    response.data = pending.data;
    if (!permitted)
    {
        pending.fail(NULL, &response);
        return;
    }
    memset(e, 0, sizeof e);
    entries.size = 3;
    entries.array = e;
    log.audit_log_entries = &entries;
    e[0].action_type = DISCORD_AUDIT_LOG_BOT_ADD;
    e[0].target_id = 11;
    e[0].user_id = 31;
    e[1].action_type = DISCORD_AUDIT_LOG_GUILD_UPDATE;
    e[1].target_id = 10;
    e[1].user_id = 32;
    e[2].action_type = DISCORD_AUDIT_LOG_BOT_ADD;
    e[2].target_id = 10;
    e[2].user_id = 33;
    pending.done(NULL, &response, &log);
}

static void servers(void)
{
    struct discord_guild                                        guild = { 0 };
    struct discord_user                                         member = { 0 };
    struct discord_guild_member                                 caller = { 0 };
    struct discord_interaction                                  event;
    struct discord_interaction_data                             data;
    struct discord_application_command_interaction_data_options options = { 0 };
    struct discord_application_command_interaction_data_option  args[2];
    struct settings                                             s;
    char                                                        text[512], date[11];
    memset(&event, 0, sizeof event);
    memset(&data, 0, sizeof data);
    memset(args, 0, sizeof args);
    event.data = &data;
    event.member = &caller;
    caller.user = &member;
    member.id = 20;
    guild.id = 1;
    joined(NULL, &guild);
    CHECK(requested == 1);
    respond(0);
    event.guild_id = 1;
    event.channel_id = 100;
    data.name = "daily";
    CHECK(configure(NULL, &event, text, sizeof text));
    CHECK(load_settings(&s, 1) && s.channel == 100 && !s.installer);
    CHECK(s.minute == 480 && !strcmp(s.zone, "America/Chicago"));
    CHECK(!next_daily(1798207199, date));
    CHECK(next_daily(1798207200, date) && !strcmp(date, "2026-12-25"));

    /* After restart, status retries the lookup without changing the schedule. */
    forget_servers();
    requested = 0;
    data.name = "daily-status";
    CHECK(configure(NULL, &event, text, sizeof text));
    CHECK(requested == 1);
    member.id = 21;
    data.name = "daily";
    event.channel_id = 101;
    data.options = &options;
    options.size = 2;
    options.array = args;
    args[0].name = "timezone";
    args[0].value = "\"UTC\"";
    args[1].name = "time";
    args[1].value = "\"23:59\"";
    CHECK(configure(NULL, &event, text, sizeof text));
    respond(1);
    CHECK(load_settings(&s, 1) && s.channel == 101 && s.installer == 33);
    CHECK(!strcmp(s.zone, "UTC") && s.minute == 1439);
    args[1].value = "\"24:00\"";
    event.channel_id = 102;
    CHECK(configure(NULL, &event, text, sizeof text));
    CHECK(load_settings(&s, 1) && s.channel == 101 && s.minute == 1439);

    event.guild_id = 2;
    event.channel_id = 200;
    data.options = NULL;
    CHECK(configure(NULL, &event, text, sizeof text));
    CHECK(requested == 2);
    respond(0);
    CHECK(load_settings(&s, 2) && !s.installer && s.channel == 200);
    CHECK(next_daily(1798207200, date) && next_daily(1798207200, date)->config.guild == 2);
    guild.id = 2;
    guild.unavailable = 1;
    left(NULL, &guild);
    CHECK(!next_daily(1798207200, date));
    CHECK(load_settings(&s, 2) && s.channel == 200);
    guild.unavailable = 0;
    left(NULL, &guild);
    CHECK(load_settings(&s, 2) && !s.channel);

    event.guild_id = 1;
    member.id = 22;
    data.name = "daily-off";
    requested = 0;
    CHECK(configure(NULL, &event, text, sizeof text));
    CHECK(!requested && load_settings(&s, 1) && !s.channel && s.installer == 33);
    s.installer = 99;
    CHECK(save_settings(&s) && load_settings(&s, 1) && s.installer == 33);
    forget_servers();
}

static void zones(void)
{
    struct settings s;
    char            date[11];
    const char*     zone;
    CHECK(valid_zone("Asia/Kolkata"));
    CHECK(!valid_zone("../etc/passwd"));
    CHECK(!valid_zone("/etc/passwd"));
    CHECK(!valid_zone("Nowhere/Atlantis"));
    CHECK(!valid_zone("zone1970.tab"));
    CHECK(load_settings(&s, 3));
    s.channel = 401;
    CHECK(setenv("TZ", "UTC", 1) == 0);
    CHECK(!daily_due(&s, 1782392399, date));
    CHECK(daily_due(&s, 1782392400, date) && !strcmp(date, "2026-06-25"));
    zone = getenv("TZ");
    CHECK(zone && !strcmp(zone, "UTC"));
    memcpy(s.last, date, sizeof date);
    CHECK(save_settings(&s) && load_settings(&s, 3));
    CHECK(!daily_due(&s, 1782392500, date));
}

int main(void)
{
    if (!open_settings(":memory:")) return 1;
    servers();
    zones();
    close_settings();
    return CHECKS_RESULT;
}
