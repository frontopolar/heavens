#ifndef SETTINGS_H
#define SETTINGS_H

#include <stdint.h>
#include <time.h>

struct settings
{
    uint64_t guild;
    uint64_t channel;
    uint64_t installer;
    int      minute;
    char     zone[65];
    char     last[11];
};

int  open_settings(const char* path);
void close_settings(void);
int  load_settings(struct settings* s, uint64_t guild);
int  save_settings(const struct settings* s);
int  valid_zone(const char* zone);
int  daily_due(const struct settings* s, time_t now, char date[11]);

#endif
