/* HAL for a PC: a small model of the board instead of real pins.
 * Each rail is a first-order lag (like an RC) that rises toward its nominal
 * voltage when enabled and decays when disabled. The ADC quantises to 12 bits
 * exactly as the real converter would, so the firmware sees realistic counts. */
#include "hal.h"
#include "hal_sim.h"

#include <string.h>
#include "rg_board.h"
#include "telem.h"

#define VREF_MV   3300u
#define CAL30     943u
#define CAL110    1210u
#define UART_BUF  4096u

typedef struct {
    bool     enabled;
    bool     stuck;
    uint16_t tau_ms;
    uint16_t scale_permille;
    int32_t  v_q8; /* rail voltage, mV * 256 */
} sim_rail_t;

static struct {
    uint32_t   ms;
    sim_rail_t rail[RG_MAX_RAILS];
    int16_t    temp_dc;
    bool       estop;
    uint16_t   noise_mv;
    uint32_t   lcg;
    uint16_t   fan;
    bool       led;
    char       rx[UART_BUF];
    size_t     rx_head, rx_tail;
    char       tx[UART_BUF];
    size_t     tx_len;
} sim;

void hal_init(void)
{
    memset(&sim, 0, sizeof sim);
    for (uint8_t i = 0; i < RG_MAX_RAILS; i++) {
        sim.rail[i].tau_ms = 5;
        sim.rail[i].scale_permille = 1000;
    }
    sim.temp_dc = 300;
    sim.lcg = 12345u;
}

const char *hal_port_name(void) { return "sim"; }
uint32_t    hal_millis(void)    { return sim.ms; }

void sim_step_ms(void)
{
    sim.ms++;
    for (uint8_t i = 0; i < rg_board.num_rails; i++) {
        sim_rail_t *r = &sim.rail[i];
        int32_t target_mv = 0;
        if (r->enabled && !r->stuck) {
            target_mv = (int32_t)rg_board.rail[i].nominal_mv * r->scale_permille / 1000;
        }
        int32_t target_q8 = target_mv * 256;
        if (r->tau_ms <= 1) {
            r->v_q8 = target_q8;
        } else {
            r->v_q8 += (target_q8 - r->v_q8) / (int32_t)r->tau_ms;
        }
    }
}

void hal_rail_enable(uint8_t rail, bool on)
{
    if (rail < RG_MAX_RAILS) {
        sim.rail[rail].enabled = on;
    }
}

/* Deterministic pseudo-random noise in [-noise_mv, +noise_mv]. */
static int32_t noise(void)
{
    if (sim.noise_mv == 0) {
        return 0;
    }
    sim.lcg = sim.lcg * 1664525u + 1013904223u;
    uint32_t span = 2u * sim.noise_mv + 1u;
    return (int32_t)((sim.lcg >> 16) % span) - (int32_t)sim.noise_mv;
}

uint16_t hal_adc_read(uint8_t sense_input)
{
    for (uint8_t i = 0; i < rg_board.num_rails; i++) {
        const rg_rail_t *cfg = &rg_board.rail[i];
        if (cfg->sense_input != sense_input) {
            continue;
        }
        int32_t rail_mv = sim.rail[i].v_q8 / 256;
        int32_t pin_mv = rail_mv * cfg->div_den / cfg->div_num + noise();
        int32_t counts = (pin_mv * (int32_t)TELEM_ADC_FULL_SCALE + (int32_t)VREF_MV / 2) / (int32_t)VREF_MV;
        if (counts < 0) {
            counts = 0;
        } else if (counts > (int32_t)TELEM_ADC_FULL_SCALE) {
            counts = (int32_t)TELEM_ADC_FULL_SCALE;
        }
        return (uint16_t)counts;
    }
    return 0;
}

uint16_t hal_adc_vref_mv(void) { return VREF_MV; }

uint16_t hal_temp_read_raw(void)
{
    int32_t raw = (int32_t)CAL30 + ((int32_t)sim.temp_dc - 300) * (int32_t)(CAL110 - CAL30) / 800;
    return (uint16_t)(raw < 0 ? 0 : raw);
}

void hal_temp_cal(uint16_t *cal30, uint16_t *cal110)
{
    *cal30 = CAL30;
    *cal110 = CAL110;
}

bool hal_estop(void)                        { return sim.estop; }
void hal_fan_set_permille(uint16_t permille) { sim.fan = permille; }
void hal_led(bool on)                        { sim.led = on; }
void hal_watchdog_kick(void)                 { }
const char *hal_reset_cause(void)            { return "POWER_ON"; }

int hal_uart_read(void)
{
    if (sim.rx_tail == sim.rx_head) {
        return -1;
    }
    char c = sim.rx[sim.rx_tail];
    sim.rx_tail = (sim.rx_tail + 1u) % UART_BUF;
    return (unsigned char)c;
}

void hal_uart_write(const char *data, size_t len)
{
    for (size_t i = 0; i < len && sim.tx_len < UART_BUF; i++) {
        sim.tx[sim.tx_len++] = data[i];
    }
}

void sim_uart_feed(const char *text)
{
    for (; *text != '\0'; text++) {
        size_t next = (sim.rx_head + 1u) % UART_BUF;
        if (next == sim.rx_tail) {
            return; /* full: drop, like a real overrun */
        }
        sim.rx[sim.rx_head] = *text;
        sim.rx_head = next;
    }
}

size_t sim_uart_drain(char *buf, size_t cap)
{
    size_t n = sim.tx_len < cap ? sim.tx_len : cap;
    memcpy(buf, sim.tx, n);
    memmove(sim.tx, sim.tx + n, sim.tx_len - n);
    sim.tx_len -= n;
    return n;
}

void sim_rail_tau(uint8_t rail, uint16_t tau_ms)     { if (rail < RG_MAX_RAILS) sim.rail[rail].tau_ms = tau_ms; }
void sim_rail_scale(uint8_t rail, uint16_t permille) { if (rail < RG_MAX_RAILS) sim.rail[rail].scale_permille = permille; }
void sim_rail_stuck(uint8_t rail, bool stuck)        { if (rail < RG_MAX_RAILS) sim.rail[rail].stuck = stuck; }
void sim_set_temp_dc(int16_t temp_dc)                { sim.temp_dc = temp_dc; }
void sim_set_estop(bool pressed)                     { sim.estop = pressed; }
void sim_set_noise_mv(uint16_t mv)                   { sim.noise_mv = mv; }
bool sim_rail_enabled(uint8_t rail)                  { return rail < RG_MAX_RAILS && sim.rail[rail].enabled; }
uint16_t sim_fan_permille(void)                      { return sim.fan; }
bool sim_led(void)                                   { return sim.led; }
