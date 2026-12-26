#include "apod.h"
#include "server.h"

#include <concord/discord.h>
#include <cjson/cJSON.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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
static u64snowflake          application;
static struct server*        daily;
static unsigned int          revision;
static int                   ready, sending;
static time_t                check_at;
static volatile sig_atomic_t stopping;

static void stop(int sig)
{
    (void)sig;
    stopping = 1;
}

static void posted(struct discord* client, struct discord_response* response, const struct discord_message* message)
{
    (void)client;
    (void)response;
    (void)message;
    memcpy(daily->config.last, jobs[0].date, sizeof daily->config.last);
    sending = 0;
    if (!save_settings(&daily->config))
        (void)fprintf(stderr, "could not save daily post date\n");
}

static void post_failed(struct discord* client, struct discord_response* response)
{
    (void)client;
    (void)response;
    sending = 0;
    if (daily->revision == revision) daily->retry = time(NULL) + 300;
    (void)fprintf(stderr, "daily post failed, retrying in five minutes\n");
}

static void answered(struct discord* client, struct discord_response* response, const struct discord_interaction_response* data)
{
    (void)client;
    (void)response;
    (void)data;
    (void)fprintf(stderr, "answered /apod\n");
}

static void reply_failed(struct discord* client, struct discord_response* response)
{
    (void)client;
    (void)fprintf(stderr, "Discord reply failed (code %d)\n", (int)response->code);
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
        struct discord_ret_interaction_response           result = { 0 };
        result.done = answered;
        result.fail = reply_failed;
        if (error)
            edit.content = (char*)error;
        else
            edit.embeds = &embeds;
        if (!request_accepted(discord_edit_original_interaction_response(client, application, job->token, &edit, &result)))
            (void)fprintf(stderr, "could not answer /apod\n");
    }
    else if (!daily->active || daily->revision != revision)
    {
        return;
    }
    else if (error)
    {
        (void)fprintf(stderr, "daily lookup: %s\n", error);
        daily->retry = time(NULL) + 300;
    }
    else
    {
        struct discord_create_message msg = { 0 };
        struct discord_ret_message    result = { 0 };
        msg.embeds = &embeds;
        result.done = posted;
        result.fail = post_failed;
        sending = 1;
        if (!request_accepted(discord_create_message(client, daily->config.channel, &msg, &result)))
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
    time_t   now = time(NULL);
    int      running, left;
    CURLMsg* msg;
    (void)timer;
    if (stopping)
    {
        discord_shutdown(client);
        return;
    }
    if (ready && !sending && !jobs[0].curl && now >= check_at)
    {
        daily = next_daily(now, jobs[0].date);
        if (daily)
        {
            revision = daily->revision;
            start(client, &jobs[0]);
        }
        else
            check_at = now + 10;
    }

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
    struct discord_ret_interaction_response  result = { 0 };
    result.fail = reply_failed;
    response.data = &data;
    data.flags = DISCORD_MESSAGE_EPHEMERAL;
    data.content = text;
    if (!request_accepted(discord_create_interaction_response(client, event->id, event->token, &response, &result)))
        (void)fprintf(stderr, "could not queue command reply\n");
}

static void command(struct discord* client, const struct discord_interaction* event)
{
    struct discord_interaction_response     response = { DISCORD_INTERACTION_DEFERRED_CHANNEL_MESSAGE_WITH_SOURCE, NULL };
    struct discord_ret_interaction_response result = { 0 };
    struct request*                         job;
    size_t                                  i;
    char                                    date[11] = "";

    if (!event->guild_id || event->type != DISCORD_INTERACTION_APPLICATION_COMMAND ||
        !event->data || !event->data->name) return;
    if (strcmp(event->data->name, "apod") != 0)
    {
        char text[512];
        if (configure(client, event, text, sizeof text))
        {
            reply(client, event, text);
            check_at = 0;
        }
        return;
    }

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
        if (!request_accepted(discord_create_interaction_response(client, event->id, event->token, &response, &result)))
            memset(job, 0, sizeof *job);
        return;
    }
    reply(client, event, "All APOD lookups are busy. Try again shortly.");
}

static void connected(struct discord* client, const struct discord_ready* event)
{
    (void)client;
    (void)event;
    ready = 1;
    (void)fprintf(stderr, "connected, commands ready\n");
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
    int             result = 1;

    if (!open_settings("servers.sqlite3"))
    {
        (void)fprintf(stderr, "could not open server settings\n");
        return 1;
    }
    client = login();
    if (!client)
    {
        close_settings();
        (void)fprintf(stderr, "could not load the Discord credential\n");
        return 1;
    }
    application = discord_get_self(client)->id;
    if (!application || !register_commands(client, application))
    {
        close_settings();
        (void)fprintf(stderr, "could not register Discord commands\n");
        discord_cleanup(client);
        return 1;
    }

    transfers = curl_multi_init();
    if (transfers)
    {
        (void)signal(SIGTERM, stop);
        (void)signal(SIGINT, stop);
        discord_add_intents(client, DISCORD_GATEWAY_GUILDS);
        discord_set_on_ready(client, connected);
        discord_set_on_guild_create(client, joined);
        discord_set_on_guild_delete(client, left);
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
    forget_servers();
    close_settings();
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
