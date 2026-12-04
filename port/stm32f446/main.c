#include "app.h"
#include "hal.h"

static app_t app;

int main(void)
{
    hal_init();
    app_init(&app);
    for (;;) {
        app_poll(&app); /* never blocks; also feeds the watchdog */
    }
}
