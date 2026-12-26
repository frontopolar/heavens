#include "server.h"
#include "apod.h"

#include <cjson/cJSON.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct server* servers;

/* Concord returns PENDING while its event loop owns a queued request. */
int request_accepted(CCORDcode code)
{
    return code == CCORD_PENDING || code == CCORD_OK;
}

static struct server* find_server(uint64_t guild)
{
    struct server* s;
    for (s = servers; s; s = s->next)
        if (s->config.guild == guild) return s;
    s = calloc(1, sizeof *s);
    if (!s || !load_settings(&s->config, guild))
    {
        free(s);
        return NULL;
    }
    s->next = servers;
    servers = s;
    return s;
}

/* Keep addresses stable for asynchronous responses, including during outages. */
void forget_servers(void)
{
    while (servers)
    {
        struct server* s = servers;
        servers = s->next;
        free(s);
    }
}

static void lookup(struct discord* client, struct server* s, uint64_t before);

static void audited(struct discord* client, struct discord_response* response,
                    const struct discord_audit_log* log)
{
    struct server*                          s = response->data;
    const struct discord_audit_log_entries* entries = log ? log->audit_log_entries : NULL;
    uint64_t                                bot = discord_get_self(client)->id;
    int                                     i;
    s->looking = 0;
    if (!entries || !s->active || s->config.installer) return;
    for (i = 0; i < entries->size; i++)
    {
        const struct discord_audit_log_entry* e = &entries->array[i];
        if (e->action_type != DISCORD_AUDIT_LOG_BOT_ADD || e->target_id != bot) continue;
        if (!e->user_id) return;
        s->config.installer = e->user_id;
        if (!save_settings(&s->config))
        {
            s->config.installer = 0;
            (void)fprintf(stderr, "could not save installer\n");
        }
        return;
    }
    if (entries->size == 100)
    {
        uint64_t older = entries->array[99].id;
        if (older && (!s->before || older < s->before)) lookup(client, s, older);
    }
}

static void audit_failed(struct discord* client, struct discord_response* response)
{
    struct server* s = response->data;
    (void)client;
    s->looking = 0;
}

/* A missing audit permission must never prevent a server from using the bot. */
static void lookup(struct discord* client, struct server* s, uint64_t before)
{
    struct discord_get_guild_audit_log params = { 0 };
    struct discord_ret_audit_log       ret = { 0 };
    time_t                             now = time(NULL);
    if (s->config.installer || s->looking || (!before && now < s->audit_after)) return;
    params.action_type = DISCORD_AUDIT_LOG_BOT_ADD;
    params.limit = 100;
    params.before = before;
    ret.data = s;
    ret.done = audited;
    ret.fail = audit_failed;
    s->before = before;
    s->looking = 1;
    s->audit_after = now + 10;
    if (!request_accepted(discord_get_guild_audit_log(client, s->config.guild, &params, &ret)))
        s->looking = 0;
}

void joined(struct discord* client, const struct discord_guild* event)
{
    struct server* s = find_server(event->id);
    if (!s)
    {
        (void)fprintf(stderr, "could not load server settings\n");
        return;
    }
    s->active = !event->unavailable;
    if (s->active) lookup(client, s, 0);
}

void left(struct discord* client, const struct discord_guild* event)
{
    struct server* s = find_server(event->id);
    (void)client;
    if (!s) return;
    s->active = 0;
    s->revision++;
    if (!event->unavailable)
    {
        s->config.channel = 0;
        if (!save_settings(&s->config))
            (void)fprintf(stderr, "could not disable daily posts for removed server\n");
    }
}

struct server* next_daily(time_t now, char date[11])
{
    struct server* s;
    for (s = servers; s; s = s->next)
        if (s->active && now >= s->retry && daily_due(&s->config, now, date)) return s;
    return NULL;
}

static const char* set_daily(struct settings* config, const struct discord_interaction* event)
{
    const struct discord_application_command_interaction_data_options* opts = event->data->options;
    int                                                                i;
    if (!event->channel_id) return "Run /daily in the channel for daily posts.";
    config->channel = event->channel_id;
    for (i = 0; opts && i < opts->size; i++)
    {
        const char* name = opts->array[i].name;
        const char* raw = opts->array[i].value;
        cJSON*      value = raw ? cJSON_Parse(raw) : NULL;
        const char* arg = value && cJSON_IsString(value) ? value->valuestring : raw;
        const char* error = NULL;
        if (name && !strcmp(name, "time"))
        {
            config->minute = minute_of_day(arg);
            if (config->minute < 0) error = "Use a 24-hour time like 08:30.";
        }
        else if (name && !strcmp(name, "timezone"))
        {
            if (arg && valid_zone(arg))
                memcpy(config->zone, arg, strlen(arg) + 1);
            else
                error = "Use a time zone like America/Chicago or Europe/Paris.";
        }
        else
            error = "Unknown option for /daily.";
        cJSON_Delete(value);
        if (error) return error;
    }
    return NULL;
}

int configure(struct discord* client, const struct discord_interaction* event, char* text, size_t size)
{
    const char*    name = event->data->name;
    int            enable = !strcmp(name, "daily");
    int            disable = !strcmp(name, "daily-off");
    const char*    info;
    struct server* s;
    if (!enable && !disable && strcmp(name, "daily-status") != 0) return 0;
    s = find_server(event->guild_id);
    if (!s)
    {
        (void)snprintf(text, size, "Could not read this server's settings.");
        return 1;
    }
    s->active = 1;
    lookup(client, s, 0);
    if (enable || disable)
    {
        struct settings updated = s->config;
        const char*     error = NULL;
        if (enable)
            error = set_daily(&updated, event);
        else
            updated.channel = 0;
        if (error || !save_settings(&updated))
        {
            (void)snprintf(text, size, "%s", error ? error : "Could not save the schedule.");
            return 1;
        }
        s->config = updated;
        s->revision++;
        s->retry = 0;
    }
    if (s->config.installer)
        info = "Inviter recorded. Heavens no longer needs View Audit Log.";
    else
        info = "Inviter pending. Grant Heavens View Audit Log, then check /daily-status again in 10 seconds.";
    if (!s->config.channel)
        (void)snprintf(text, size, "Daily posts are off. Run /daily in the channel you want.\n%s", info);
    else
        (void)snprintf(text, size, "Daily APOD in <#%lu> at %02d:%02d %s. Use /daily-off to stop.\n%s",
                       (unsigned long)s->config.channel, s->config.minute / 60, s->config.minute % 60,
                       s->config.zone, info);
    return 1;
}

static int add_command(struct discord* client, u64snowflake app, char* name, char* description,
                       struct discord_application_command_option* array, int count)
{
    struct discord_create_global_application_command cmd = { 0 };
    struct discord_application_command_options       options = { 0 };
    struct discord_ret_application_command           ret = { 0 };
    options.size = count;
    options.array = array;
    cmd.type = DISCORD_APPLICATION_CHAT_INPUT;
    cmd.name = name;
    cmd.description = description;
    cmd.options = count ? &options : NULL;
    cmd.default_permission = 1;
    cmd.dm_permission = 0;
    ret.sync = DISCORD_SYNC_FLAG;
    return discord_create_global_application_command(client, app, &cmd, &ret) == CCORD_OK;
}

int register_commands(struct discord* client, u64snowflake application)
{
    struct discord_application_command_option options[3];
    memset(options, 0, sizeof options);
    options[0].type = DISCORD_APPLICATION_OPTION_STRING;
    options[0].name = "date";
    options[0].description = "YYYY-MM-DD (omit for the latest picture)";
    options[1].type = DISCORD_APPLICATION_OPTION_STRING;
    options[1].name = "time";
    options[1].description = "Local time in 24-hour HH:MM format (initially 08:00)";
    options[2].type = DISCORD_APPLICATION_OPTION_STRING;
    options[2].name = "timezone";
    options[2].description = "Time zone such as America/Chicago (default), Europe/Paris or UTC";
    return add_command(client, application, "apod", "NASA Astronomy Picture of the Day", options, 1) &&
           add_command(client, application, "daily", "Set this server's daily APOD channel here", options + 1, 2) &&
           add_command(client, application, "daily-status", "Check this server's daily schedule and inviter status", NULL, 0) &&
           add_command(client, application, "daily-off", "Turn off daily posts for this server", NULL, 0);
}
