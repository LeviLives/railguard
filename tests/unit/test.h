/* Minimal check macros: a failed check is reported and counted, and the run
 * carries on so one failure does not hide the next. */
#ifndef RG_TEST_H
#define RG_TEST_H

#include <stdio.h>
#include <string.h>

extern int g_checks;
extern int g_failures;

#define CHECK(cond) \
    do { \
        g_checks++; \
        if (!(cond)) { \
            g_failures++; \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
        } \
    } while (0)

#define CHECK_EQ(actual, expected) \
    do { \
        long long a_ = (long long)(actual), e_ = (long long)(expected); \
        g_checks++; \
        if (a_ != e_) { \
            g_failures++; \
            fprintf(stderr, "%s:%d: %s = %lld, expected %lld\n", __FILE__, __LINE__, #actual, a_, e_); \
        } \
    } while (0)

#define CHECK_STR(actual, expected) \
    do { \
        const char *a_ = (actual), *e_ = (expected); \
        g_checks++; \
        if (strcmp(a_, e_) != 0) { \
            g_failures++; \
            fprintf(stderr, "%s:%d: %s = \"%s\", expected \"%s\"\n", __FILE__, __LINE__, #actual, a_, e_); \
        } \
    } while (0)

void test_seq(void);
void test_telem(void);
void test_ring_fmt(void);
void test_cmd(void);
void test_fuzz(void);

#endif
