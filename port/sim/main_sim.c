/* Simulator front end. Talks the same text protocol as the real board over
 * stdin/stdout, so the Python tools cannot tell the two apart.
 *
 * Lines starting with '!' are for the simulator itself, never the firmware:
 *   !run <ms>                 advance simulated time
 *   !rail <i> tau <ms>        rail time constant
 *   !rail <i> scale <0..2000> settle point in parts per thousand of nominal
 *   !rail <i> stuck <0|1>     regulator never starts
 *   !temp <tenths of deg C>   !estop <0|1>   !noise <mV>
 * Each replies "!ok" or "!err". Time only moves on !run, so every test is
 * exactly repeatable.
 *
 * With --pty the simulator instead behaves like a board on a serial port: it
 * creates a pseudo-terminal, prints "PTY <device path>", and runs in real
 * time. The protocol goes over that device; stdin keeps taking the '!' lines
 * (except !run), playing the person at the bench who pulls a wire or presses
 * the button. tools/hil_rehearsal.py uses this to rehearse the hardware test
 * run before a board is connected. */
#define _XOPEN_SOURCE 600
#define _DARWIN_C_SOURCE
#define _DEFAULT_SOURCE
#include <fcntl.h>
#include <poll.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app.h"
#include "hal.h"
#include "hal_sim.h"

static app_t app;

static void flush_uart(void)
{
    char buf[1024];
    size_t n;
    while ((n = sim_uart_drain(buf, sizeof buf)) > 0) {
        fwrite(buf, 1, n, stdout);
    }
    fflush(stdout);
}

static bool directive(const char *line)
{
    char what[16];
    long a = 0, b = 0;

    if (sscanf(line, "!run %ld", &a) == 1 && a >= 0 && a <= 10000000L) {
        for (long i = 0; i < a; i++) {
            sim_step_ms();
            app_poll(&app);
        }
        return true;
    }
    if (sscanf(line, "!rail %ld %15s %ld", &a, what, &b) == 3 && a >= 0 && a < RG_MAX_RAILS) {
        if (strcmp(what, "tau") == 0 && b >= 0 && b <= 60000) {
            sim_rail_tau((uint8_t)a, (uint16_t)b);
            return true;
        }
        if (strcmp(what, "scale") == 0 && b >= 0 && b <= 2000) {
            sim_rail_scale((uint8_t)a, (uint16_t)b);
            return true;
        }
        if (strcmp(what, "stuck") == 0) {
            sim_rail_stuck((uint8_t)a, b != 0);
            return true;
        }
        return false;
    }
    if (sscanf(line, "!temp %ld", &a) == 1 && a >= -400 && a <= 2000) {
        sim_set_temp_dc((int16_t)a);
        return true;
    }
    if (sscanf(line, "!estop %ld", &a) == 1) {
        sim_set_estop(a != 0);
        return true;
    }
    if (sscanf(line, "!noise %ld", &a) == 1 && a >= 0 && a <= 1000) {
        sim_set_noise_mv((uint16_t)a);
        return true;
    }
    return false;
}

static uint64_t wall_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}

static int run_pty(void)
{
    int master = posix_openpt(O_RDWR | O_NOCTTY);
    if (master < 0 || grantpt(master) != 0 || unlockpt(master) != 0) {
        perror("pty");
        return 1;
    }
    /* Keep our own handle on the far end: it stops the terminal echoing what
     * we send, and keeps the device alive while the host closes and reopens it. */
    int far = open(ptsname(master), O_RDWR | O_NOCTTY);
    struct termios tio;
    if (far < 0 || tcgetattr(far, &tio) != 0) {
        perror("pty");
        return 1;
    }
    cfmakeraw(&tio);
    tcsetattr(far, TCSANOW, &tio);
    fcntl(master, F_SETFL, O_NONBLOCK);
    fcntl(STDIN_FILENO, F_SETFL, O_NONBLOCK);
    printf("PTY %s\n", ptsname(master));
    fflush(stdout);

    char     line[128];
    size_t   line_len = 0;
    uint64_t start = wall_ms();

    for (;;) {
        struct pollfd fds[2] = { { master, POLLIN, 0 }, { STDIN_FILENO, POLLIN, 0 } };
        poll(fds, 2, 1);

        char    buf[512];
        ssize_t n = read(master, buf, sizeof buf - 1);
        if (n > 0) {
            buf[n] = '\0';
            sim_uart_feed(buf);
        }

        n = read(STDIN_FILENO, buf, sizeof buf);
        if (n == 0) {
            return 0; /* whoever started us closed stdin: stop */
        }
        for (ssize_t i = 0; i < n; i++) {
            if (buf[i] != '\n') {
                if (line_len < sizeof line - 1) {
                    line[line_len++] = buf[i];
                }
                continue;
            }
            line[line_len] = '\0';
            line_len = 0;
            bool ok = strncmp(line, "!run", 4) != 0 && directive(line); /* time is the wall clock here */
            puts(ok ? "!ok" : "!err");
            fflush(stdout);
        }

        uint64_t now = wall_ms() - start;
        while ((uint64_t)hal_millis() < now) {
            sim_step_ms();
            app_poll(&app);
        }
        app_poll(&app);

        char   out[1024];
        size_t m;
        while ((m = sim_uart_drain(out, sizeof out)) > 0) {
            if (write(master, out, m) < 0) {
                break; /* nobody is listening; drop it like an unplugged cable */
            }
        }
    }
}

int main(int argc, char **argv)
{
    hal_init();
    app_init(&app);
    if (argc > 1 && strcmp(argv[1], "--pty") == 0) {
        return run_pty();
    }
    flush_uart(); /* boot banner */

    char line[512];
    while (fgets(line, sizeof line, stdin) != NULL) {
        if (line[0] == '!') {
            bool ok = directive(line);
            flush_uart();
            puts(ok ? "!ok" : "!err");
            fflush(stdout);
        } else {
            sim_uart_feed(line);
            if (strchr(line, '\n') == NULL) {
                sim_uart_feed("\n");
            }
            app_poll(&app);
            flush_uart();
        }
    }
    return 0;
}
