/* Exercise the real command callbacks with Discord requests held in a queue. */
int app_main(int argc, char** argv);
#define main app_main
/* NOLINTNEXTLINE(bugprone-suspicious-include) Access file-local callbacks without exporting them. */
#include "../src/main.c"
#undef main
#include "check.h"

static struct discord_ret_interaction_response queued[2];
static int                                     received, answered_count;
static struct discord_ret_message              message;

CCORDcode discord_create_interaction_response(struct discord* client, u64snowflake id, const char* token,
                                              struct discord_interaction_response* params, struct discord_ret_interaction_response* ret)
{
    (void)client;
    (void)id;
    (void)token;
    CHECK(params->type == DISCORD_INTERACTION_DEFERRED_CHANNEL_MESSAGE_WITH_SOURCE);
    if (received >= 2 || !ret) return CCORD_BAD_PARAMETER;
    queued[received++] = *ret;
    return CCORD_PENDING;
}

CCORDcode discord_edit_original_interaction_response(struct discord* client, u64snowflake app, const char* token,
                                                     struct discord_edit_original_interaction_response* params, struct discord_ret_interaction_response* ret)
{
    (void)client;
    (void)app;
    (void)ret;
    CHECK(!strcmp(token, answered_count ? "first" : "second"));
    CHECK(params->embeds != NULL);
    answered_count++;
    return CCORD_PENDING;
}

CCORDcode discord_create_message(struct discord* client, u64snowflake id, struct discord_create_message* params,
                                 struct discord_ret_message* ret)
{
    (void)client;
    CHECK(id == 20 && params->embeds);
    message = *ret;
    return CCORD_PENDING;
}

static void complete(int index)
{
    struct discord_response response = { 0 };
    struct picture          picture;
    struct request*         job = queued[index].data;
    memset(&picture, 0, sizeof picture);
    response.data = job;
    queued[index].done(NULL, &response, NULL);
    CHECK(job->curl != NULL);
    if (job->curl)
    {
        /* Complete the lookup locally before libcurl sends a request. */
        curl_multi_remove_handle(transfers, job->curl);
        finish(NULL, job, NULL, &picture);
    }
}

static void manual(void)
{
    struct discord_interaction      event;
    struct discord_interaction_data data;
    memset(&event, 0, sizeof event);
    memset(&data, 0, sizeof data);
    event.guild_id = 1;
    event.type = DISCORD_INTERACTION_APPLICATION_COMMAND;
    event.data = &data;
    data.name = "apod";
    event.token = "first";
    command(NULL, &event);
    event.token = "second";
    command(NULL, &event);
    CHECK(received == 2 && queued[0].data != queued[1].data);
    CHECK(!strcmp(jobs[1].token, "first") && !strcmp(jobs[2].token, "second"));
    if (queued[0].done && queued[1].done)
    {
        complete(1);
        complete(0);
    }
    CHECK(answered_count == 2 && !jobs[1].token[0] && !jobs[2].token[0]);
}

static void scheduled(void)
{
    struct server  server;
    struct picture picture;
    memset(&server, 0, sizeof server);
    memset(&picture, 0, sizeof picture);
    daily = &server;
    server.active = 1;
    server.config.guild = 1;
    server.config.channel = 20;
    memcpy(server.config.zone, "UTC", 4);
    memcpy(jobs[0].date, "2026-12-25", 11);
    deliver(NULL, &jobs[0], &picture, NULL);
    CHECK(sending && !server.retry && !server.config.last[0]);
    if (message.done) message.done(NULL, NULL, NULL);
    CHECK(!sending && !strcmp(server.config.last, jobs[0].date));
    daily = NULL;
}

int main(void)
{
    if (ccord_global_init() != CCORD_OK || !open_settings(":memory:")) return 1;
    transfers = curl_multi_init();
    if (!transfers) return 1;
    manual();
    scheduled();
    curl_multi_cleanup(transfers);
    close_settings();
    ccord_global_cleanup();
    return CHECKS_RESULT;
}
