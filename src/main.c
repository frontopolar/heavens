#include "apod.h"

#include <concord/discord.h>
#include <cjson/cJSON.h>
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

struct request
{
    char        date[11];
    char        token[512];
    struct body body;
    CURL*       curl;
};

/* All callbacks run on Concord's event loop. Slot zero is reserved for the daily post. */
static struct request        jobs[5];
static CURLM*                transfers;
static u64snowflake          guild, channel, application;
static int                   minute, ready, sending;
static time_t                retry;
static char                  last[11];
static volatile sig_atomic_t stopping;

static void stop(int sig)
{
    (void)sig;
    stopping = 1;
}

static int read_last(void)
{
    FILE* fp = fopen("last-post", "r");
    if (!fp) return errno == ENOENT;
    if (!fgets(last, sizeof last, fp)) last[0] = '\0';
    (void)fclose(fp);
    return valid_date(last);
}

static void posted(struct discord* client, struct discord_response* response, const struct discord_message* message)
{
    FILE* fp;
    int   ok;
    (void)client;
    (void)response;
    (void)message;
    memcpy(last, jobs[0].date, sizeof last);
    sending = 0;
    (void)fprintf(stderr, "posted %s\n", last);
    fp = fopen("last-post.tmp", "w");
    if (fp)
    {
        ok = fprintf(fp, "%s\n", last) == 11 && fflush(fp) == 0 && fsync(fileno(fp)) == 0;
        if (fclose(fp) == 0 && ok && rename("last-post.tmp", "last-post") == 0) return;
    }
    (void)fprintf(stderr, "could not save last-post, check state directory permissions\n");
}

static void post_failed(struct discord* client, struct discord_response* response)
{
    (void)client;
    (void)response;
    sending = 0;
    retry = time(NULL) + 300;
    (void)fprintf(stderr, "daily post failed, retrying in five minutes\n");
}

static void deliver(struct discord* client, struct request* job, struct picture* p, const char* error)
{
    struct discord_embed        embed = { 0 };
    struct discord_embed_image  image = { 0 };
    struct discord_embed_footer footer = { 0 };
    struct discord_embeds       embeds = { 0 };
    char                        caption[800];

    if (!error)
    {
        (void)snprintf(caption, sizeof caption, "NASA APOD  |  %s%s%s", p->date, *p->credit ? "  |  " : "", p->credit);
        footer.text = caption;
        embed.footer = &footer;
        embed.color = 0x315b99;
        embed.title = p->title;
        embed.url = p->page;
        if (*p->text) embed.description = p->text;
        if (*p->image)
        {
            image.url = p->image;
            embed.image = &image;
        }
        embeds.array = &embed;
        embeds.size = 1;
    }

    if (job != &jobs[0])
    {
        struct discord_edit_original_interaction_response edit = { 0 };
        if (error)
            edit.content = (char*)error;
        else
            edit.embeds = &embeds;
        if (discord_edit_original_interaction_response(client, application, job->token, &edit, NULL) != CCORD_OK)
            (void)fprintf(stderr, "could not answer /apod\n");
    }
    else if (error)
    {
        (void)fprintf(stderr, "daily lookup: %s\n", error);
        retry = time(NULL) + 300;
    }
    else
    {
        struct discord_create_message msg = { 0 };
        struct discord_ret_message    result = { 0 };
        msg.embeds = &embeds;
        result.done = posted;
        result.fail = post_failed;
        sending = 1;
        if (discord_create_message(client, channel, &msg, &result) != CCORD_OK)
            post_failed(client, NULL);
    }
}

static void finish(struct discord* client, struct request* job, const char* error, struct picture* p)
{
    if (job->curl) curl_easy_cleanup(job->curl);
    free(job->body.data);
    deliver(client, job, p, error);
    job->curl = NULL;
    job->body.data = NULL;
    job->body.len = 0;
    memset(job->token, 0, sizeof job->token);
}

static void start(struct discord* client, struct request* job)
{
    job->curl = fetch_picture(&job->body, *job->date ? job->date : NULL);
    if (job->curl && curl_easy_setopt(job->curl, CURLOPT_PRIVATE, job) == CURLE_OK &&
        curl_multi_add_handle(transfers, job->curl) == CURLM_OK) return;
    finish(client, job, "Could not start NASA lookup.", NULL);
}

static void tick(struct discord* client, struct discord_timer* timer)
{
    time_t    now = time(NULL);
    struct tm local;
    int       running, left;
    CURLMsg*  msg;
    (void)timer;
    if (stopping)
    {
        discord_shutdown(client);
        return;
    }
    if (ready && !sending && !jobs[0].curl && now >= retry && localtime_r(&now, &local) &&
        post_due(&local, minute, last, jobs[0].date))
        start(client, &jobs[0]);

    if (curl_multi_perform(transfers, &running) != CURLM_OK)
    {
        (void)fprintf(stderr, "NASA transfer loop failed\n");
        discord_shutdown(client);
        return;
    }
    while ((msg = curl_multi_info_read(transfers, &left)) != NULL)
    {
        struct picture  picture;
        struct request* job = NULL;
        const char*     error;
        if (msg->msg != CURLMSG_DONE) continue;
        curl_easy_getinfo(msg->easy_handle, CURLINFO_PRIVATE, &job);
        error = read_picture(job->curl, msg->data.result, &job->body, *job->date ? job->date : NULL, &picture);
        curl_multi_remove_handle(transfers, job->curl);
        finish(client, job, error, &picture);
    }
}

static void acknowledged(struct discord* client, struct discord_response* resp, const struct discord_interaction_response* data)
{
    (void)data;
    start(client, resp->data);
}

static void ack_failed(struct discord* client, struct discord_response* resp)
{
    struct request* job = resp->data;
    (void)client;
    memset(job, 0, sizeof *job);
    (void)fprintf(stderr, "could not acknowledge /apod\n");
}

static void reply(struct discord* client, const struct discord_interaction* event, char* text)
{
    struct discord_interaction_callback_data data = { 0 };
    struct discord_interaction_response      response = { DISCORD_INTERACTION_CHANNEL_MESSAGE_WITH_SOURCE, NULL };
    response.data = &data;
    data.flags = DISCORD_MESSAGE_EPHEMERAL;
    data.content = text;
    discord_create_interaction_response(client, event->id, event->token, &response, NULL);
}

static void command(struct discord* client, const struct discord_interaction* event)
{
    struct discord_interaction_response     response = { DISCORD_INTERACTION_DEFERRED_CHANNEL_MESSAGE_WITH_SOURCE, NULL };
    struct discord_ret_interaction_response result = { 0 };
    struct request*                         job;
    size_t                                  i;
    char                                    date[11] = "";

    if (event->guild_id != guild || event->type != DISCORD_INTERACTION_APPLICATION_COMMAND ||
        !event->data || !event->data->name || strcmp(event->data->name, "apod") != 0) return;

    if (event->data->options && event->data->options->size)
    {
        const char* raw = event->data->options->array[0].value;
        cJSON*      value = raw ? cJSON_Parse(raw) : NULL;
        const char* day = value && cJSON_IsString(value) ? value->valuestring : raw;
        if (day && valid_date(day)) memcpy(date, day, sizeof date);
        cJSON_Delete(value);
        if (!*date)
        {
            reply(client, event, "Use YYYY-MM-DD, starting at 1995-06-16.");
            return;
        }
    }
    for (i = 1; i < sizeof jobs / sizeof *jobs; i++)
    {
        job = &jobs[i];
        if (job->token[0]) continue;
        if (!event->token || strlen(event->token) >= sizeof job->token) break;
        memcpy(job->token, event->token, strlen(event->token) + 1);
        memcpy(job->date, date, sizeof date);
        result.high_priority = 1;
        result.data = job;
        result.done = acknowledged;
        result.fail = ack_failed;
        if (discord_create_interaction_response(client, event->id, event->token, &response, &result) != CCORD_OK)
            memset(job, 0, sizeof *job);
        return;
    }
    reply(client, event, "All APOD lookups are busy. Try again shortly.");
}

static int register_command(struct discord* client)
{
    struct discord_channel                          target = { 0 };
    struct discord_ret_channel                      lookup = { 0 };
    struct discord_create_guild_application_command cmd = { 0 };
    struct discord_application_command_option       option;
    struct discord_application_command_options      options = { 0 };
    struct discord_ret_application_command          ret = { 0 };

    lookup.sync = &target;
    if (discord_get_channel(client, channel, &lookup) != CCORD_OK) return 0;
    guild = target.guild_id;
    discord_channel_cleanup(&target);
    if (!guild) return 0;
    application = discord_get_self(client)->id;
    memset(&option, 0, sizeof option);
    option.type = DISCORD_APPLICATION_OPTION_STRING;
    option.name = "date";
    option.description = "YYYY-MM-DD (omit for the latest picture)";
    options.size = 1;
    options.array = &option;
    cmd.type = DISCORD_APPLICATION_CHAT_INPUT;
    cmd.name = "apod";
    cmd.description = "NASA Astronomy Picture of the Day";
    cmd.options = &options;
    cmd.default_permission = 1;
    ret.sync = DISCORD_SYNC_FLAG;
    return discord_create_guild_application_command(client, application, guild, &cmd, &ret) == CCORD_OK;
}

static void connected(struct discord* client, const struct discord_ready* event)
{
    (void)client;
    (void)event;
    ready = 1;
    (void)fprintf(stderr, "connected, /apod ready\n");
}

static int preview(const char* date)
{
    struct body    body = { 0 };
    struct picture p;
    const char*    error;
    CURL*          curl;
    if (date && !valid_date(date))
    {
        (void)fprintf(stderr, "expected YYYY-MM-DD, starting at 1995-06-16\n");
        return 1;
    }
    curl = fetch_picture(&body, date);
    if (!curl) return 1;
    error = read_picture(curl, curl_easy_perform(curl), &body, date, &p);
    if (error)
        (void)fprintf(stderr, "%s\n", error);
    else
        (void)printf("%s  %s\n%s\n%s\n%s\n%s\n", p.date, p.title, p.text, p.credit, p.page, p.image);
    curl_easy_cleanup(curl);
    free(body.data);
    return error != NULL;
}

static struct discord* login(void)
{
    const char*     dir = getenv("CREDENTIALS_DIRECTORY");
    char            path[4096], token[256];
    struct discord* client = NULL;
    FILE*           fp;
    if (!dir || strlen(dir) > sizeof path - 32) return NULL;
    (void)snprintf(path, sizeof path, "%s/apod.discord_token", dir);
    fp = fopen(path, "r");
    if (!fp) return NULL;
    if (fgets(token, sizeof token, fp))
    {
        token[strcspn(token, "\r\n")] = '\0';
        if (*token && strlen(token) < sizeof token - 1) client = discord_init(token);
    }
    memset(token, 0, sizeof token);
    (void)fclose(fp);
    return client;
}

static int run(void)
{
    struct discord* client;
    size_t          i;
    const char*     id = getenv("APOD_CHANNEL");
    const char*     clock = getenv("APOD_TIME");
    int             result = 1;

    minute = minute_of_day(clock);
    if (!id || !*id || strspn(id, "0123456789") != strlen(id) || minute < 0)
    {
        (void)fprintf(stderr, "set APOD_CHANNEL to a channel ID and APOD_TIME to HH:MM\n");
        return 1;
    }
    errno = 0;
    channel = strtoul(id, NULL, 10);
    if (!channel || errno == ERANGE) return 1;
    if (!read_last() || access(".", W_OK) != 0)
    {
        (void)fprintf(stderr, "check the state directory and last-post\n");
        return 1;
    }
    client = login();
    if (!client)
    {
        (void)fprintf(stderr, "could not load the Discord credential\n");
        return 1;
    }
    if (!register_command(client))
    {
        (void)fprintf(stderr, "check the channel ID and bot permissions\n");
        discord_cleanup(client);
        return 1;
    }

    transfers = curl_multi_init();
    if (transfers)
    {
        (void)signal(SIGTERM, stop);
        (void)signal(SIGINT, stop);
        discord_set_on_ready(client, connected);
        discord_set_on_interaction_create(client, command);
        discord_timer_interval(client, tick, NULL, NULL, 100, 200, -1);
        discord_run(client);
        result = stopping ? 0 : 1;

        for (i = 0; i < sizeof jobs / sizeof *jobs; i++)
        {
            if (jobs[i].curl)
            {
                curl_multi_remove_handle(transfers, jobs[i].curl);
                curl_easy_cleanup(jobs[i].curl);
                free(jobs[i].body.data);
            }
        }
        curl_multi_cleanup(transfers);
    }
    discord_cleanup(client);
    return result;
}

int main(int argc, char** argv)
{
    int result;
    if (ccord_global_init() != CCORD_OK) return 1;
    if (argc == 1)
        result = run();
    else if (argc <= 3 && !strcmp(argv[1], "--preview"))
        result = preview(argc == 3 ? argv[2] : NULL);
    else
    {
        (void)fprintf(stderr, "usage: apod [--preview [YYYY-MM-DD]]\n");
        result = 1;
    }
    ccord_global_cleanup();
    return result;
}
