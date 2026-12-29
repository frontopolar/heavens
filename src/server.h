#ifndef SERVER_H
#define SERVER_H

#include "settings.h"
#include <concord/discord.h>

struct server
{
    struct settings config;
    struct server*  next;
    time_t          retry;
    time_t          audit_after;
    uint64_t        before;
    unsigned int    revision;
    int             active;
    int             looking;
};

int            request_accepted(CCORDcode code);
void           joined(struct discord* client, const struct discord_guild* event);
void           left(struct discord* client, const struct discord_guild* event);
void           forget_servers(void);
struct server* next_daily(time_t now, char date[11]);
int            configure(struct discord* client, const struct discord_interaction* event, char* text, size_t size);
int            register_commands(struct discord* client, u64snowflake application);

#endif
