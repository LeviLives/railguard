/* HAL for the NUCLEO-F446RE, written against the registers directly (CMSIS
 * names only, no vendor driver library). Reference manual: ST RM0390.
 *
 * Pin map (Arduino header names in brackets):
 *   PA8  [D7]  rail 0 enable        PA0 [A0]  rail 0 sense (ADC1_IN0)
 *   PA9  [D8]  rail 1 enable        PA1 [A1]  rail 1 sense (ADC1_IN1)
 *   PC7  [D9]  rail 2 enable        PA4 [A2]  rail 2 sense (ADC1_IN4)
 *   PB10 [D6]  fan PWM, TIM2_CH3, 1 kHz (drives the MOSFET load stage)
 *   PA5  [LD2] status LED           PC13 [B1] e-stop button, pressed = low
 *   PA2/PA3    USART2 to the ST-Link virtual COM port, 115200 8N1
 *
 * Clock: the internal 16 MHz oscillator the chip boots on. Nothing here needs
 * more, and it removes PLL setup from the list of things that can go wrong. */
#include "hal.h"

#include "ring.h"
#include "stm32f4xx.h"

#define F_CPU_HZ   16000000u
#define UART_BAUD  115200u
#define NUM_RAILS  3u

/* Factory calibration words in system memory (datasheet, "temperature sensor characteristics"). */
#define TS_CAL30   (*(const uint16_t *)0x1FFF7A2Cu)
#define TS_CAL110  (*(const uint16_t *)0x1FFF7A2Eu)
#define ADC_CH_TEMP 18u

typedef struct {
    GPIO_TypeDef *port;
    uint8_t       pin;
} pin_t;

static const pin_t   k_rail_en[NUM_RAILS] = { { GPIOA, 8 }, { GPIOA, 9 }, { GPIOC, 7 } };
static const uint8_t k_sense_ch[NUM_RAILS] = { 0, 1, 4 };

static volatile uint32_t s_ms;
static uint8_t           s_rx_store[256], s_tx_store[1024];
static ring_t            s_rx, s_tx;
static const char       *s_reset_cause = "UNKNOWN";

/* ---- GPIO --------------------------------------------------------------- */

enum { MODE_INPUT = 0, MODE_OUTPUT = 1, MODE_ALT = 2, MODE_ANALOG = 3 };

static void gpio_mode(GPIO_TypeDef *port, uint8_t pin, uint32_t mode)
{
    port->MODER = (port->MODER & ~(3u << (pin * 2u))) | (mode << (pin * 2u));
}

static void gpio_alt(GPIO_TypeDef *port, uint8_t pin, uint32_t af)
{
    uint32_t shift = (pin & 7u) * 4u;
    port->AFR[pin >> 3] = (port->AFR[pin >> 3] & ~(0xFu << shift)) | (af << shift);
    gpio_mode(port, pin, MODE_ALT);
}

static void gpio_write(GPIO_TypeDef *port, uint8_t pin, bool high)
{
    port->BSRR = high ? (1u << pin) : (1u << (pin + 16u)); /* atomic set / reset */
}

/* ---- time --------------------------------------------------------------- */

void SysTick_Handler(void)
{
    s_ms++;
}

uint32_t hal_millis(void)
{
    return s_ms; /* a single 32-bit read is atomic on this CPU */
}

/* ---- UART --------------------------------------------------------------- */

void USART2_IRQHandler(void)
{
    uint32_t sr = USART2->SR;

    if (sr & (USART_SR_RXNE | USART_SR_ORE)) {
        uint8_t b = (uint8_t)USART2->DR; /* reading DR after SR also clears an overrun */
        if (sr & USART_SR_RXNE) {
            (void)ring_put(&s_rx, b);    /* if the queue is full the byte is lost; the line then fails to parse */
        }
    }
    if ((sr & USART_SR_TXE) && (USART2->CR1 & USART_CR1_TXEIE)) {
        uint8_t b;
        if (ring_get(&s_tx, &b)) {
            USART2->DR = b;
        } else {
            USART2->CR1 &= ~USART_CR1_TXEIE; /* nothing left to send */
        }
    }
}

int hal_uart_read(void)
{
    uint8_t b;
    return ring_get(&s_rx, &b) ? (int)b : -1;
}

void hal_uart_write(const char *data, size_t len)
{
    for (size_t i = 0; i < len; i++) {
        if (!ring_put(&s_tx, (uint8_t)data[i])) {
            break; /* queue full: drop the rest rather than stall the control loop */
        }
    }
    __disable_irq(); /* CR1 is also written by the interrupt handler */
    USART2->CR1 |= USART_CR1_TXEIE;
    __enable_irq();
}

/* ---- ADC ---------------------------------------------------------------- */

static uint16_t adc_convert(uint32_t channel)
{
    ADC1->SQR3 = channel; /* one conversion, this channel */
    ADC1->CR2 |= ADC_CR2_SWSTART;
    for (uint32_t guard = 0; guard < 20000u; guard++) {
        if (ADC1->SR & ADC_SR_EOC) {
            return (uint16_t)(ADC1->DR & 0x0FFFu);
        }
    }
    return 0; /* converter stuck: reads as 0 V, which the sequencer treats as a fault */
}

uint16_t hal_adc_read(uint8_t sense_input)
{
    return sense_input < NUM_RAILS ? adc_convert(k_sense_ch[sense_input]) : 0;
}

uint16_t hal_adc_vref_mv(void)
{
    return 3300u; /* VDDA on the Nucleo */
}

uint16_t hal_temp_read_raw(void)
{
    return adc_convert(ADC_CH_TEMP);
}

void hal_temp_cal(uint16_t *cal30, uint16_t *cal110)
{
    *cal30 = TS_CAL30;
    *cal110 = TS_CAL110;
}

/* ---- outputs and inputs ------------------------------------------------- */

void hal_rail_enable(uint8_t rail, bool on)
{
    if (rail < NUM_RAILS) {
        gpio_write(k_rail_en[rail].port, k_rail_en[rail].pin, on);
    }
}

void hal_led(bool on)
{
    gpio_write(GPIOA, 5, on);
}

bool hal_estop(void)
{
    return (GPIOC->IDR & (1u << 13)) == 0; /* B1 pulls the pin low when pressed */
}

void hal_fan_set_permille(uint16_t permille)
{
    TIM2->CCR3 = permille > 1000u ? 1000u : permille; /* period is 1000 counts, so duty maps 1:1 */
}

/* ---- watchdog and reset cause ------------------------------------------- */

void hal_watchdog_kick(void)
{
    IWDG->KR = 0xAAAAu;
}

const char *hal_reset_cause(void)
{
    return s_reset_cause;
}

const char *hal_port_name(void)
{
    return "stm32f446";
}

static void read_reset_cause(void)
{
    uint32_t csr = RCC->CSR;
    if (csr & RCC_CSR_IWDGRSTF) {
        s_reset_cause = "WATCHDOG";
    } else if (csr & RCC_CSR_SFTRSTF) {
        s_reset_cause = "SOFTWARE";
    } else if (csr & RCC_CSR_PORRSTF) {
        s_reset_cause = "POWER_ON";
    } else if (csr & RCC_CSR_PINRSTF) {
        s_reset_cause = "RESET_PIN";
    }
    RCC->CSR |= RCC_CSR_RMVF; /* clear the flags so the next reset is reported correctly */
}

/* ---- bring-up ----------------------------------------------------------- */

void hal_init(void)
{
    read_reset_cause();

    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOAEN | RCC_AHB1ENR_GPIOBEN | RCC_AHB1ENR_GPIOCEN;
    RCC->APB1ENR |= RCC_APB1ENR_USART2EN | RCC_APB1ENR_TIM2EN;
    RCC->APB2ENR |= RCC_APB2ENR_ADC1EN;
    (void)RCC->APB2ENR; /* the clocks need two cycles before the peripherals can be written */

    /* Rail enables first, driven low, so nothing powers up by accident. */
    for (uint32_t i = 0; i < NUM_RAILS; i++) {
        gpio_write(k_rail_en[i].port, k_rail_en[i].pin, false);
        gpio_mode(k_rail_en[i].port, k_rail_en[i].pin, MODE_OUTPUT);
    }
    gpio_write(GPIOA, 5, false);
    gpio_mode(GPIOA, 5, MODE_OUTPUT);
    gpio_mode(GPIOC, 13, MODE_INPUT);
    gpio_mode(GPIOA, 0, MODE_ANALOG);
    gpio_mode(GPIOA, 1, MODE_ANALOG);
    gpio_mode(GPIOA, 4, MODE_ANALOG);

    /* 1 ms tick. */
    SysTick_Config(F_CPU_HZ / 1000u);

    /* USART2 on PA2 (TX) / PA3 (RX), alternate function 7. */
    ring_init(&s_rx, s_rx_store, sizeof s_rx_store);
    ring_init(&s_tx, s_tx_store, sizeof s_tx_store);
    gpio_alt(GPIOA, 2, 7);
    gpio_alt(GPIOA, 3, 7);
    USART2->BRR = (F_CPU_HZ + UART_BAUD / 2u) / UART_BAUD; /* 16x oversampling: divider = clock / baud */
    USART2->CR1 = USART_CR1_UE | USART_CR1_TE | USART_CR1_RE | USART_CR1_RXNEIE;
    NVIC_EnableIRQ(USART2_IRQn);

    /* ADC1: 12-bit single conversions started by software. Rail inputs sample
     * for 84 cycles; the temperature sensor needs at least 10 us, so 480. */
    ADC123_COMMON->CCR |= ADC_CCR_TSVREFE;
    ADC1->SMPR2 = (4u << (0u * 3u)) | (4u << (1u * 3u)) | (4u << (4u * 3u));
    ADC1->SMPR1 = 7u << ((ADC_CH_TEMP - 10u) * 3u);
    ADC1->CR2 = ADC_CR2_ADON;

    /* TIM2 channel 3 on PB10 (alternate function 1): 1 MHz count, 1000-count period = 1 kHz PWM. */
    gpio_alt(GPIOB, 10, 1);
    TIM2->PSC = F_CPU_HZ / 1000000u - 1u;
    TIM2->ARR = 1000u - 1u;
    TIM2->CCR3 = 0;
    TIM2->CCMR2 = (6u << TIM_CCMR2_OC3M_Pos) | TIM_CCMR2_OC3PE; /* PWM mode 1, buffered duty */
    TIM2->CCER = TIM_CCER_CC3E;
    TIM2->EGR = TIM_EGR_UG; /* load the prescaler and period now */
    TIM2->CR1 = TIM_CR1_ARPE | TIM_CR1_CEN;

    /* Independent watchdog, about 1 s: 32 kHz / 32 = 1 kHz, reload 1000.
     * It keeps counting from its own oscillator even if the main clock dies. */
    DBGMCU->APB1FZ |= DBGMCU_APB1_FZ_DBG_IWDG_STOP; /* pause it while a debugger has the CPU halted */
    IWDG->KR = 0xCCCCu; /* start */
    IWDG->KR = 0x5555u; /* unlock prescaler and reload */
    IWDG->PR = 3u;      /* divide by 32 */
    IWDG->RLR = 1000u - 1u;
    for (uint32_t guard = 0; guard < 100000u && IWDG->SR != 0; guard++) {
    }
    IWDG->KR = 0xAAAAu;
}
