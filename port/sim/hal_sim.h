/* Extra controls the simulated board offers on top of hal.h, for tests and
 * fault injection. Nothing in core/ may include this file. */
#ifndef RG_HAL_SIM_H
#define RG_HAL_SIM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

void sim_step_ms(void);                               /* advance time and the rail model by 1 ms */
void sim_rail_tau(uint8_t rail, uint16_t tau_ms);     /* rise/fall time constant */
void sim_rail_scale(uint8_t rail, uint16_t permille); /* settles at nominal * permille / 1000 */
void sim_rail_stuck(uint8_t rail, bool stuck);        /* a regulator that never starts */
void sim_set_temp_dc(int16_t temp_dc);
void sim_set_estop(bool pressed);
void sim_set_noise_mv(uint16_t mv);                   /* +/- noise on every ADC reading */

void     sim_uart_feed(const char *text);             /* bytes the "host" sends */
size_t   sim_uart_drain(char *buf, size_t cap);       /* bytes the firmware sent */
bool     sim_rail_enabled(uint8_t rail);
uint16_t sim_fan_permille(void);
bool     sim_led(void);

#endif
