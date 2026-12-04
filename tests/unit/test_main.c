#include "test.h"

int g_checks;
int g_failures;

int main(void)
{
    static const struct { const char *name; void (*fn)(void); } suites[] = {
        { "seq", test_seq },
        { "telem+fan", test_telem },
        { "ring+fmt", test_ring_fmt },
        { "cmd+app", test_cmd },
        { "fuzz", test_fuzz },
    };
    for (size_t i = 0; i < sizeof suites / sizeof suites[0]; i++) {
        int before = g_checks, failed = g_failures;
        suites[i].fn();
        printf("%-10s %6d checks  %s\n", suites[i].name, g_checks - before,
               g_failures == failed ? "ok" : "FAILED");
    }
    printf("total      %6d checks, %d failed\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
