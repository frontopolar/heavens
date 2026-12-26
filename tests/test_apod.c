#include "apod.h"
#include "check.h"

#include <string.h>

static void dates(void)
{
    CHECK(valid_date("1995-06-16"));
    CHECK(valid_date("2000-02-29"));
    CHECK(valid_date("2024-02-29"));
    CHECK(!valid_date("1995-06-15"));
    CHECK(!valid_date("2025-02-29"));
    CHECK(!valid_date("2100-02-29"));
    CHECK(!valid_date("2026-04-31"));
    CHECK(!valid_date("2026-13-01"));
    CHECK(!valid_date("2026-00-00"));
    CHECK(!valid_date("2026-01-011"));
    CHECK(!valid_date("2026/12/01"));
    CHECK(!valid_date("xxxx-xx-xx"));
    CHECK(!valid_date(NULL));
}

static void schedule(void)
{
    struct tm t = { 0 };
    char      today[11];

    CHECK(minute_of_day("00:00") == 0);
    CHECK(minute_of_day("23:59") == 1439);
    CHECK(minute_of_day("24:00") == -1);
    CHECK(minute_of_day("07:60") == -1);
    CHECK(minute_of_day("8:00") == -1);
    CHECK(minute_of_day(NULL) == -1);

    t.tm_year = 126;
    t.tm_mon = 11;
    t.tm_mday = 25;
    t.tm_hour = 7;
    t.tm_min = 59;
    CHECK(!post_due(&t, 480, "", today));
    t.tm_hour = 8;
    t.tm_min = 0;
    CHECK(post_due(&t, 480, "2026-12-24", today));
    CHECK(strcmp(today, "2026-12-25") == 0);
    t.tm_hour = 16;
    CHECK(post_due(&t, 480, "", today));
    CHECK(!post_due(&t, 480, "2026-12-25", today));
    CHECK(!post_due(&t, 480, "2026-12-26", today));
    t.tm_mday++;
    CHECK(post_due(&t, 480, "2026-12-25", today));
}

static void pictures(void)
{
    struct picture p;
    const char*    archive = "{\"date\":\"1995-06-16\",\"title\":\"A &amp; B\","
                             "\"url\":\"https://science.nasa.gov/a/\",\"media_type\":\"image\","
                             "\"hdurl\":\"https://example.com/news-thumbnail.png\","
                             "\"basic_html\":\"<IMG SRC=\\\"https://example.com/earth.gif\\\">\","
                             "\"credit\":\"<b>Credit:</b> <a href=\\\"#\\\">Alice</a>\","
                             "\"explanation\":\"<strong>Explanation:</strong> A  <i>test</i> .\"}";
    const char*    video = "[{\"date\":\"2025-04-04\",\"title\":\"Stars\","
                           "\"url\":\"https://science.nasa.gov/b/\",\"media_type\":\"video\","
                           "\"hdurl\":\"https://example.com/cover.png\"}]";

    CHECK(parse_picture(&p, archive, "1995-06-16"));
    CHECK(!strcmp(p.image, "https://example.com/earth.gif"));
    CHECK(!strcmp(p.title, "A & B"));
    CHECK(!strcmp(p.credit, "Credit: Alice"));
    CHECK(!strcmp(p.text, "A test."));
    CHECK(!parse_picture(&p, archive, "1995-06-17"));
    CHECK(parse_picture(&p, video, NULL));
    CHECK(!*p.image && !strcmp(p.page, "https://science.nasa.gov/b/"));
    CHECK(!parse_picture(&p, "{}", NULL));
    CHECK(!parse_picture(&p, "[]", NULL));
    CHECK(!parse_picture(&p, "not json", NULL));
}

int main(void)
{
    dates();
    schedule();
    pictures();
    return CHECKS_RESULT;
}
