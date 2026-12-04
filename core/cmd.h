/* Text command interface: one request per line, one reply per line.
 * The full list is in docs/protocol.md. */
#ifndef RG_CMD_H
#define RG_CMD_H

#include "app.h"
#include "fmt.h"

enum {
    CMD_OK = 0,
    CMD_ERR_UNKNOWN = 1,   /* no such command */
    CMD_ERR_ARG = 2,       /* wrong number of arguments or not a number */
    CMD_ERR_RANGE = 3,     /* value outside the allowed range */
    CMD_ERR_STATE = 4,     /* not allowed in the current state */
    CMD_ERR_OVERFLOW = 5   /* line longer than APP_LINE_MAX */
};

/* Runs one line and writes the reply (no newline). Returns a CMD_ code. */
int  cmd_execute(app_t *app, const char *line, out_t *out);
void cmd_write_error(out_t *out, int code);

#endif
