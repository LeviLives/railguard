/* The only door between the portable core and the hardware. A port
 * (port/stm32f446 or port/sim) implements these; the core calls nothing else. */
#ifndef RG_HAL_H
#define RG_HAL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

void        hal_init(void);
const char *hal_port_name(void);
uint32_t    hal_millis(void);

void     hal_rail_enable(uint8_t rail, bool on);
uint16_t hal_adc_read(uint8_t sense_input); /* raw 12-bit counts */
uint16_t hal_adc_vref_mv(void);
uint16_t hal_temp_read_raw(void);
void     hal_temp_cal(uint16_t *cal30, uint16_t *cal110);
bool     hal_estop(void);

void hal_fan_set_permille(uint16_t permille);
void hal_led(bool on);

int  hal_uart_read(void); /* next received byte, or -1 when none is waiting */
void hal_uart_write(const char *data, size_t len); /* queues; never blocks */

void        hal_watchdog_kick(void);
const char *hal_reset_cause(void);

#endif
