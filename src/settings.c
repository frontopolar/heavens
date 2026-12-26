#include "settings.h"
#include "apod.h"

#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static sqlite3* db;

void close_settings(void)
{
    sqlite3_close(db);
    db = NULL;
}

int open_settings(const char* path)
{
    const char* schema =
        "CREATE TABLE IF NOT EXISTS servers ("
        "guild INTEGER PRIMARY KEY, channel INTEGER NOT NULL, installer INTEGER,"
        "minute INTEGER NOT NULL, zone TEXT NOT NULL, last TEXT NOT NULL)";
    if (sqlite3_open(path, &db) == SQLITE_OK &&
        sqlite3_exec(db, schema, NULL, NULL, NULL) == SQLITE_OK) return 1;
    close_settings();
    return 0;
}

int valid_zone(const char* zone)
{
    const char* allowed = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789/_+-";
    char        path[128], magic[4];
    FILE*       fp;
    int         ok;
    if (!zone || !*zone || *zone == '/' || strlen(zone) > 64 ||
        strspn(zone, allowed) != strlen(zone)) return 0;
    (void)snprintf(path, sizeof path, "/usr/share/zoneinfo/%s", zone);
    fp = fopen(path, "rb");
    if (!fp) return 0;
    ok = fread(magic, 1, sizeof magic, fp) == sizeof magic && !memcmp(magic, "TZif", 4);
    (void)fclose(fp);
    return ok;
}

int load_settings(struct settings* s, uint64_t guild)
{
    sqlite3_stmt* stmt = NULL;
    const char*   query = "SELECT channel,installer,minute,zone,last FROM servers WHERE guild=?";
    int           rc, ok = 0;
    if (!guild || sqlite3_prepare_v2(db, query, -1, &stmt, NULL) != SQLITE_OK) return 0;
    memset(s, 0, sizeof *s);
    s->guild = guild;
    if (sqlite3_bind_int64(stmt, 1, (sqlite3_int64)guild) == SQLITE_OK)
    {
        rc = sqlite3_step(stmt);
        if (rc == SQLITE_DONE)
        {
            s->minute = 8 * 60;
            memcpy(s->zone, "America/Chicago", sizeof "America/Chicago");
            ok = 1;
        }
        else if (rc == SQLITE_ROW)
        {
            const char* zone = (const char*)sqlite3_column_text(stmt, 3);
            const char* last = (const char*)sqlite3_column_text(stmt, 4);
            s->channel = (uint64_t)sqlite3_column_int64(stmt, 0);
            s->installer = (uint64_t)sqlite3_column_int64(stmt, 1);
            s->minute = sqlite3_column_int(stmt, 2);
            if (s->minute >= 0 && s->minute < 1440 && valid_zone(zone) &&
                last && (!*last || valid_date(last)))
            {
                memcpy(s->zone, zone, strlen(zone) + 1);
                memcpy(s->last, last, strlen(last) + 1);
                ok = 1;
            }
        }
    }
    sqlite3_finalize(stmt);
    return ok;
}

int save_settings(const struct settings* s)
{
    /* Once verified, the inviter survives schedule edits and removal. */
    const char* query =
        "INSERT INTO servers(guild,channel,installer,minute,zone,last) "
        "VALUES(?,?,NULLIF(?,0),?,?,?) ON CONFLICT(guild) DO UPDATE SET "
        "channel=excluded.channel,installer=COALESCE(servers.installer,excluded.installer),"
        "minute=excluded.minute,zone=excluded.zone,last=excluded.last";
    sqlite3_stmt* stmt = NULL;
    int           ok;
    if (!s->guild || sqlite3_prepare_v2(db, query, -1, &stmt, NULL) != SQLITE_OK) return 0;
    ok = sqlite3_bind_int64(stmt, 1, (sqlite3_int64)s->guild) == SQLITE_OK &&
         sqlite3_bind_int64(stmt, 2, (sqlite3_int64)s->channel) == SQLITE_OK &&
         sqlite3_bind_int64(stmt, 3, (sqlite3_int64)s->installer) == SQLITE_OK &&
         sqlite3_bind_int(stmt, 4, s->minute) == SQLITE_OK &&
         sqlite3_bind_text(stmt, 5, s->zone, -1, SQLITE_STATIC) == SQLITE_OK &&
         sqlite3_bind_text(stmt, 6, s->last, -1, SQLITE_STATIC) == SQLITE_OK &&
         sqlite3_step(stmt) == SQLITE_DONE;
    sqlite3_finalize(stmt);
    return ok;
}

/* The event loop computes local dates one at a time. Restore the service's zone. */
int daily_due(const struct settings* s, time_t now, char date[11])
{
    const char* prior;
    char*       saved;
    struct tm   local;
    int         due;
    if (!s->channel) return 0;
    prior = getenv("TZ");
    saved = prior ? strdup(prior) : NULL;
    if (prior && !saved) return 0;
    due = setenv("TZ", s->zone, 1) == 0;
    tzset();
    due = due && localtime_r(&now, &local) && post_due(&local, s->minute, s->last, date);
    if (saved)
    {
        (void)setenv("TZ", saved, 1);
        free(saved);
    }
    else
        (void)unsetenv("TZ");
    tzset();
    return due;
}
