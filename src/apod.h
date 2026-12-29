#ifndef APOD_H
#define APOD_H

#include <stddef.h>
#include <time.h>
#include <curl/curl.h>

struct picture
{
    char date[11];
    char title[250];
    char page[900];
    char image[1500];
    char text[1300];
    char credit[700];
};

struct body
{
    char*  data;
    size_t len;
};

int         valid_date(const char* date);
int         minute_of_day(const char* clock);
int         post_due(const struct tm* now, int minute, const char* last, char today[11]);
int         parse_picture(struct picture* p, const char* json, const char* date);
CURL*       fetch_picture(struct body* body, const char* date);
const char* read_picture(CURL* curl, CURLcode status, struct body* body, const char* date, struct picture* p);

#endif
