#include "apod.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <cjson/cJSON.h>

#define FEED     "https://science.nasa.gov/wp-json/wp/v2/apod-basic"
#define MAX_BODY (512UL * 1024)

static int pair(const char* s)
{
    if (!isdigit((unsigned char)s[0]) || !isdigit((unsigned char)s[1])) return -1;
    return (s[0] - '0') * 10 + s[1] - '0';
}

int minute_of_day(const char* clock)
{
    int h, m;
    if (!clock || strlen(clock) != 5 || clock[2] != ':') return -1;
    h = pair(clock);
    m = pair(clock + 3);
    if (h < 0 || h > 23 || m < 0 || m > 59) return -1;
    return h * 60 + m;
}

int valid_date(const char* date)
{
    static const int days[] = { 0, 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    int              y, m, d, leap;
    if (!date || strlen(date) != 10 || date[4] != '-' || date[7] != '-') return 0;
    if (pair(date) < 0 || pair(date + 2) < 0 || strcmp(date, "1995-06-16") < 0) return 0;
    y = pair(date) * 100 + pair(date + 2);
    m = pair(date + 5);
    d = pair(date + 8);
    leap = y % 4 == 0 && (y % 100 != 0 || y % 400 == 0);
    return m >= 1 && m <= 12 && d >= 1 && d <= days[m] + (m == 2 && leap);
}

int post_due(const struct tm* now, int minute, const char* last, char today[11])
{
    if (now->tm_hour * 60 + now->tm_min < minute) return 0;
    return strftime(today, 11, "%Y-%m-%d", now) == 10 && strcmp(today, last) > 0;
}

static const char* field(const cJSON* item, const char* name)
{
    const char* value = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(item, name));
    return value ? value : "";
}

/* APOD captions contain links, whitespace and HTML entities. Keep the visible text. */
static void plain(char* out, size_t size, const char* s)
{
    static const struct
    {
        const char* entity;
        char        value;
    } entities[] = {
        { "&amp;", '&' }, { "&quot;", '"' }, { "&apos;", '\'' }, { "&#39;", '\'' }, { "&#039;", '\'' }, { "&nbsp;", ' ' }, { "&lt;", '<' }, { "&gt;", '>' }, { "&#8217;", '\'' }, { "&ndash;", '-' }
    };
    size_t i, n = 0;
    int    space = 0;
    while (*s)
    {
        char c = *s++;
        if (c == '<')
        {
            const char* end = strchr(s, '>');
            if (end)
            {
                if (!strncmp(s, "br", 2) || !strncmp(s, "/p", 2)) space = 1;
                s = end + 1;
                continue;
            }
        }
        if (c == '&')
        {
            for (i = 0; i < sizeof entities / sizeof *entities; i++)
            {
                size_t len = strlen(entities[i].entity);
                if (strncmp(s - 1, entities[i].entity, len) == 0)
                {
                    s += len - 1;
                    c = entities[i].value;
                    break;
                }
            }
        }
        if (isspace((unsigned char)c))
        {
            space = 1;
            continue;
        }
        if (n + 5 >= size)
        {
            while (n && ((unsigned char)out[n - 1] & 0xc0) == 0x80) n--;
            if (n && (unsigned char)out[n - 1] >= 0xc0) n--;
            memcpy(out + n, "...", 4);
            return;
        }
        if (space && n && !strchr(",.!?:;)", c)) out[n++] = ' ';
        space = 0;
        out[n++] = c;
    }
    out[n] = '\0';
}

/* Early entries sometimes have a generic news thumbnail in hdurl. */
static void get_image(char* out, size_t size, const cJSON* item)
{
    const char* src = field(item, "hdurl");
    const char* end;
    if (strcmp(field(item, "media_type"), "image") != 0) return;
    if (!strncmp(src, "https://", 8) && !strstr(src, "/news-thumbnail.png") && strlen(src) < size)
    {
        memcpy(out, src, strlen(src) + 1);
        return;
    }
    src = field(item, "basic_html");
    while ((src = strchr(src, '<')) != NULL)
    {
        src++;
        if (strncasecmp(src, "img src=\"https://", 17) != 0) continue;
        src += 9;
        end = strchr(src, '"');
        if (end && (size_t)(end - src) < size)
        {
            memcpy(out, src, (size_t)(end - src));
            out[end - src] = '\0';
        }
        return;
    }
}

int parse_picture(struct picture* p, const char* json, const char* date)
{
    cJSON*       root = cJSON_Parse(json);
    const cJSON* item = cJSON_IsArray(root) ? cJSON_GetArrayItem(root, 0) : root;
    const char*  day = field(item, "date");
    const char*  page = field(item, "url");
    const char*  credit = field(item, "credit");
    int          ok = valid_date(day) && (!date || !strcmp(day, date)) &&
             !strncmp(page, "https://science.nasa.gov/", 25) && strlen(page) < sizeof p->page;
    memset(p, 0, sizeof *p);
    if (ok)
    {
        memcpy(p->date, day, sizeof p->date);
        memcpy(p->page, page, strlen(page) + 1);
        plain(p->title, sizeof p->title, field(item, "title"));
        plain(p->text, sizeof p->text, field(item, "explanation"));
        if (!strncmp(p->text, "Explanation: ", 13))
            memmove(p->text, p->text + 13, strlen(p->text + 13) + 1);
        plain(p->credit, sizeof p->credit, *credit ? credit : field(item, "copyright"));
        get_image(p->image, sizeof p->image, item);
        ok = p->title[0] != '\0';
    }
    cJSON_Delete(root);
    return ok;
}

static size_t receive(char* data, size_t size, size_t count, void* arg)
{
    struct body* body = arg;
    size_t       len = size * count;
    char*        next;
    if (!len || len > MAX_BODY - body->len) return 0;
    next = realloc(body->data, body->len + len + 1);
    if (!next) return 0;
    body->data = next;
    memcpy(next + body->len, data, len);
    body->len += len;
    next[body->len] = '\0';
    return len;
}

CURL* fetch_picture(struct body* body, const char* date)
{
    char  url[128];
    CURL* curl;
    if (date && !valid_date(date)) return NULL;
    if (date)
        (void)snprintf(url, sizeof url, FEED "/%.2s%.2s%.2s", date + 2, date + 5, date + 8);
    else
        memcpy(url, FEED "?per_page=1", sizeof(FEED "?per_page=1"));
    curl = curl_easy_init();
    if (!curl) return NULL;
    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "apod/0.1");
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, receive);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, body);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 5L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 15L);
    return curl;
}

const char* read_picture(CURL* curl, CURLcode status, struct body* body, const char* date, struct picture* p)
{
    long http = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http);
    if (http == 404) return "NASA has no APOD for that date yet.";
    if (status != CURLE_OK || http != 200 || !body->data || !parse_picture(p, body->data, date))
        return "Could not load the picture from NASA. Try again in a few minutes.";
    return NULL;
}
