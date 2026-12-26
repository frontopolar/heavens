#ifndef CHECK_H
#define CHECK_H

#include <stdio.h>

/* a tiny stand in for a test framework. each tests/test_*.c is its own
   program, a failed CHECK prints where it failed and keeps going, and
   main returns CHECKS_RESULT so make test knows if anything failed */

static int check_failures = 0;

#define CHECK(condition)                                                                        \
    do                                                                                          \
    {                                                                                           \
        if (!(condition))                                                                       \
        {                                                                                       \
            (void)fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #condition); \
            check_failures++;                                                                   \
        }                                                                                       \
    } while (0)

#define CHECKS_RESULT (check_failures == 0 ? 0 : 1)

#endif
