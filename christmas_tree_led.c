/*
 * Christmas Tree LED Effects
 *
 * A CH32V003J4M6 (SOP-8) drives 30 red/orange/yellow LEDs arranged as a
 * Christmas tree, using six GPIO pins and Charlieplexing: one LED is lit
 * at a time and scanned fast enough to look continuous, with 16 PWM
 * brightness steps plus off. See README.md for the LED layout and the
 * list of 22 effects.
 *
 * Adapted from the author's CH32V003 Tristate Multiplexing LED project:
 *  - https://github.com/limingjie/CH32V003-Tristate-Multiplexing-LED
 *
 * References:
 *  - https://github.com/cnlohr/ch32v003fun/tree/master/examples/systick_irq
 *  - http://www.technoblogy.com/show?2H0K
 *  - https://en.wikipedia.org/wiki/Charlieplexing
 *
 * by Li Mingjie
 *  - Email:  limingjie@outlook.com
 *  - GitHub: https://github.com/limingjie/
 */

#include "ch32v003fun.h"
#include "ch32v003_GPIO_branchless.h"

// SysTick register bits used below.
#define SYSTICK_CTLR_STE   (1 << 0)  // counter enable
#define SYSTICK_CTLR_STIE  (1 << 1)  // interrupt enable
#define SYSTICK_CTLR_STCLK (1 << 2)  // clock source: HCLK (not HCLK/8)

#define LED_MATRIX_NUM_PINS 6
#define LED_MATRIX_SIZE     (LED_MATRIX_NUM_PINS * (LED_MATRIX_NUM_PINS - 1))
#define LED_PWM_CYCLES      16
#define LED_BRIGHTNESS_MAX  LED_PWM_CYCLES  // levels run 0 (off) .. 16 (full)

// SOP-8 bonded pins: physical pin 8 bonds PD1 (SWIO) + PD4 + PD5 together,
// and pin 1 bonds PA1 + PD6. Drive only ONE bonded GPIO per pad (PD5 and
// PA1 here) and leave the others as inputs, or the output drivers fight
// each other on the same pad. Note IO4 is therefore also the SWIO
// programming pin; see the programming notes in README.md.
static const uint8_t pins[LED_MATRIX_NUM_PINS] = {
    GPIOv_from_PORT_PIN(GPIO_port_C, 1),  // IO1
    GPIOv_from_PORT_PIN(GPIO_port_C, 2),  // IO2
    GPIOv_from_PORT_PIN(GPIO_port_C, 4),  // IO3
    GPIOv_from_PORT_PIN(GPIO_port_D, 5),  // IO4
    GPIOv_from_PORT_PIN(GPIO_port_A, 1),  // IO5
    GPIOv_from_PORT_PIN(GPIO_port_A, 2),  // IO6
};

// Indexes into font[] below.
enum
{
    FONT_HEART = 0,
    FONT_FULL,
    FONT_TREE_OUTLINE,
    FONT_TREE_CORE,
    FONT_STAR,
    FONT_CANDLE_A,
    FONT_CANDLE_B,
    FONT_TWINKLE_A,
    FONT_TWINKLE_B,
    FONT_RED,
    FONT_ORANGE,
    FONT_YELLOW,
    FONT_RED_ORANGE,
    FONT_RED_YELLOW,
    FONT_ORANGE_YELLOW,
    FONT_SPACE,
};

#define TREE_ALL_LEDS ((1u << LED_MATRIX_SIZE) - 1u)
#define TREE_OUTLINE_LEDS                                                                                     \
    ((1u << 0) | (0x03u << 1) | (0x05u << 3) | (0x09u << 6) | (0x11u << 10) | (0x11u << 15) | (0x11u << 20) | \
     (0x11u << 25))
#define TREE_HEART_LEDS      ((0x1bu << 10) | (0x15u << 15) | (0x0au << 20) | (0x04u << 25))
#define TREE_HEART_FULL_LEDS ((0x1bu << 10) | (0x1fu << 15) | (0x0eu << 20) | (0x04u << 25))
#define TREE_RED_LEDS        ((1u << 0) | (0x0fu << 6) | (0x1fu << 20))
#define TREE_ORANGE_LEDS     ((0x03u << 1) | (0x1fu << 10) | (0x1fu << 25))
#define TREE_YELLOW_LEDS     ((0x07u << 3) | (0x1fu << 15))
#define TREE_ROW_COUNT       8
#define TREE_CANDLE_WICK_LED 12
#define TREE_CANDLE_WICK     (1u << TREE_CANDLE_WICK_LED)
#define TREE_CANDLE_BODY     ((0x0eu << 15) | (0x0eu << 20) | (0x0eu << 25))
#define TREE_CANDLE_FLAME_A \
    (TREE_CANDLE_WICK | TREE_CANDLE_BODY | (1u << 0) | (0x01u << 1) | (0x03u << 3) | (0x06u << 6))
#define TREE_CANDLE_FLAME_B \
    (TREE_CANDLE_WICK | TREE_CANDLE_BODY | (1u << 0) | (0x02u << 1) | (0x06u << 3) | (0x06u << 6))
#define TREE_CANDLE_FLAME_GLOW \
    (TREE_CANDLE_WICK | TREE_CANDLE_BODY | (1u << 0) | (0x03u << 1) | (0x07u << 3) | (0x06u << 6))

// Each mask bit is the listed physical LED number; row lengths are 1, 2, 3, 4, 5, 5, 5, 5.
static const uint32_t font[] = {
    TREE_HEART_LEDS,    // heart outline
    TREE_ALL_LEDS,      // all three color groups / full tree
    TREE_OUTLINE_LEDS,  // tree outline
    (1u << 0) | (0x03u << 1) | (1u << 4) | (0x06u << 6) | (0x0eu << 10) | (0x0eu << 15) | (0x0eu << 20) |
        (0x0eu << 25),                                       // centered tree core
    (1u << 0) | (0x03u << 1) | (0x05u << 3) | (0x06u << 6),  // star topper
    TREE_CANDLE_FLAME_A,                                     // candle flame leaning left
    TREE_CANDLE_FLAME_B,                                     // candle flame leaning right
    0x2aaaaaaau & TREE_ALL_LEDS,                             // ornament twinkle A
    0x15555555u & TREE_ALL_LEDS,                             // ornament twinkle B
    TREE_RED_LEDS,                                           // all red LEDs
    TREE_ORANGE_LEDS,                                        // all orange LEDs
    TREE_YELLOW_LEDS,                                        // all yellow LEDs
    TREE_RED_LEDS | TREE_ORANGE_LEDS,                        // red and orange
    TREE_RED_LEDS | TREE_YELLOW_LEDS,                        // red and yellow
    TREE_ORANGE_LEDS | TREE_YELLOW_LEDS,                     // orange and yellow
    0,                                                       // blank (all LEDs off)
};

static const uint8_t tree_row_starts[TREE_ROW_COUNT] = {0, 1, 3, 6, 10, 15, 20, 25};
static const uint8_t tree_row_widths[TREE_ROW_COUNT] = {1, 2, 3, 4, 5, 5, 5, 5};
static const uint8_t candy_cane_rows[]               = {0, 1, 3, 4, 6, 7};

// Brightness profiles for the LED-order chase (effect 1) and the comet
// chase (effect 2): brightness by distance behind the moving head.
static const uint8_t effects[][LED_MATRIX_SIZE] = {
    {16, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},  // single dot
    {16, 12, 8, 4, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
     0,  0,  0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},  // comet head with fading tail
};

// Per-LED brightness levels (0..LED_BRIGHTNESS_MAX). Written by the main
// loop and read by the SysTick ISR, hence volatile.
static volatile uint8_t led_duty_cycles[LED_MATRIX_SIZE];

static inline void led_matrix_run(void);

// Start up the SysTick IRQ
void systick_init(void)
{
    // Disable default SysTick behavior
    SysTick->CTLR = 0;

    // Enable the SysTick IRQ
    NVIC_EnableIRQ(SysTicK_IRQn);

    // Tick at 50 kHz. One frame is 30 LEDs x 16 PWM cycles = 480 ticks,
    // so the tree refreshes at about 104 Hz.
    SysTick->CMP = (FUNCONF_SYSTEM_CORE_CLOCK / 50000) - 1;

    // Start at zero
    SysTick->CNT = 0;

    // Enable SysTick counter, IRQ, HCLK/1
    SysTick->CTLR = SYSTICK_CTLR_STE | SYSTICK_CTLR_STIE | SYSTICK_CTLR_STCLK;
}

// SysTick ISR: advance the LED scan by one PWM cycle.
__attribute__((interrupt)) void SysTick_Handler(void)
{
    // Move the compare point one tick ahead. If more than one tick period
    // passes before this runs, an interrupt can be missed.
    SysTick->CMP += (FUNCONF_SYSTEM_CORE_CLOCK / 50000);

    // Clear IRQ
    SysTick->SR = 0;

    led_matrix_run();
}

static inline void led_matrix_init(void)
{
    GPIO_port_enable(GPIO_port_A);
    GPIO_port_enable(GPIO_port_C);
    GPIO_port_enable(GPIO_port_D);

    for (uint8_t i = 0; i < LED_MATRIX_NUM_PINS; i++)
    {
        GPIO_pinMode(pins[i], GPIO_pinMode_I_floating, GPIO_Speed_10MHz);
    }
}

static inline void led_matrix_run(void)
{
    static uint8_t           cycle = 0, row = 0, column = 0;
    static volatile uint8_t* led = led_duty_cycles;

    // Turn the LED off by putting the column pin in high-impedance mode.
    // Done first so a level-0 LED never blinks on at cycle 0.
    if (cycle == *led)
    {
        GPIO_pinMode(pins[column], GPIO_pinMode_I_floating, GPIO_Speed_10MHz);
    }
    else if (cycle == 0)  // Initialization or moved to the next LED.
    {
        // Row pin low (cathode), column pin high (anode): LED on.
        GPIO_pinMode(pins[row], GPIO_pinMode_O_pushPull, GPIO_Speed_10MHz);
        GPIO_digitalWrite(pins[row], low);
        GPIO_pinMode(pins[column], GPIO_pinMode_O_pushPull, GPIO_Speed_10MHz);
        GPIO_digitalWrite(pins[column], high);
    }

    // Move to the next LED after LED_PWM_CYCLES
    if (++cycle == LED_PWM_CYCLES)
    {
        cycle = 0;
        led++;

        // Release the column pin before moving on.
        GPIO_pinMode(pins[column], GPIO_pinMode_I_floating, GPIO_Speed_10MHz);

        // The column and row cannot be the same pin.
        if (++column == row)
        {
            column++;
        }

        // Move to the next row.
        if (column == LED_MATRIX_NUM_PINS)
        {
            column = 0;

            // Release the row pin before moving on.
            GPIO_pinMode(pins[row], GPIO_pinMode_I_floating, GPIO_Speed_10MHz);

            // Reset to the first LED.
            if (++row == LED_MATRIX_NUM_PINS)
            {
                row    = 0;
                column = 1;
                led    = led_duty_cycles;
            }
        }
    }
}

static void led_show_level_mask(uint32_t mask, uint8_t level)
{
    volatile uint8_t* led = led_duty_cycles;
    for (uint8_t line = 0; line < LED_MATRIX_NUM_PINS; line++)
    {
        for (uint8_t pixel = 0; pixel < LED_MATRIX_NUM_PINS - 1; pixel++)
        {
            *led++ = (mask & 0x01) ? level : 0;
            mask >>= 1;
        }
    }
}

static void led_show_mask(uint32_t mask)
{
    led_show_level_mask(mask, LED_BRIGHTNESS_MAX);
}

#ifdef DEBUG_EFFECT_MARKERS
static void show_effect_marker(uint8_t effect_number)
{
    while (effect_number > 0)
    {
        uint8_t  dots = effect_number > LED_MATRIX_SIZE ? LED_MATRIX_SIZE : effect_number;
        uint32_t mask = (1u << dots) - 1u;

        for (uint8_t flash = 0; flash < 3; flash++)
        {
            led_show_mask(mask);
            Delay_Ms(180);
            led_show_mask(0);
            Delay_Ms(80);
        }
        effect_number -= dots;
    }
}
#else
    #define show_effect_marker(effect_number) ((void)(effect_number))
#endif

static void led_show_font(uint8_t index)
{
    led_show_mask(font[index]);
}

static void show_full_tree_glow(void)
{
    for (uint8_t level = 0; level <= 16; level++)
    {
        led_show_level_mask(font[FONT_FULL], level);
        Delay_Ms(40);
    }
    for (int8_t level = 15; level >= 0; level--)
    {
        led_show_level_mask(font[FONT_FULL], level);
        Delay_Ms(40);
    }
}

static void show_font_glow(uint8_t index)
{
    for (uint8_t level = 0; level <= 16; level += 4)
    {
        led_show_level_mask(font[index], level);
        Delay_Ms(45);
    }
    Delay_Ms(100);
    for (int8_t level = 12; level >= 0; level -= 4)
    {
        led_show_level_mask(font[index], level);
        Delay_Ms(45);
    }
}

static void show_heart_glow(uint32_t mask)
{
    for (uint8_t level = 0; level <= 16; level += 4)
    {
        led_show_level_mask(mask, level);
        Delay_Ms(45);
    }
    for (int8_t level = 12; level >= 0; level -= 4)
    {
        led_show_level_mask(mask, level);
        Delay_Ms(45);
    }
}

static void show_heart_effect(void)
{
    uint32_t border = font[FONT_HEART];
    for (uint8_t pulse = 0; pulse < 3; pulse++)
    {
        show_heart_glow(border);
    }
    for (uint8_t pulse = 0; pulse < 3; pulse++)
    {
        show_heart_glow(TREE_HEART_FULL_LEDS);
    }
}

static void show_candle_frame(uint32_t candle, uint8_t flame_level)
{
    uint32_t flame = candle & ~(TREE_CANDLE_BODY | TREE_CANDLE_WICK);
    led_show_level_mask(TREE_CANDLE_BODY, 8);
    led_duty_cycles[TREE_CANDLE_WICK_LED] = 12;
    for (uint8_t led = 0; led < LED_MATRIX_SIZE; led++)
    {
        if (flame & (1u << led))
        {
            led_duty_cycles[led] = flame_level;
        }
    }
}

static uint32_t tree_row_mask(uint8_t row)
{
    return ((1u << tree_row_widths[row]) - 1u) << tree_row_starts[row];
}

static uint32_t tree_row_edges_mask(uint8_t row)
{
    uint8_t left  = tree_row_starts[row];
    uint8_t right = left + tree_row_widths[row] - 1;
    return (1u << left) | (1u << right);
}

static uint32_t tree_center_mask(uint8_t row)
{
    uint8_t column = (tree_row_widths[row] - 1) / 2;
    return 1u << (tree_row_starts[row] + column);
}

static uint32_t tree_prefix_mask(uint8_t row_count)
{
    uint32_t mask = 0;
    for (uint8_t row = 0; row < row_count; row++)
    {
        mask |= tree_row_mask(row);
    }
    return mask;
}

static void show_row_twinkle_wave(void)
{
    for (uint8_t frame = 0; frame < TREE_ROW_COUNT * 2 - 1; frame++)
    {
        uint8_t center = frame < TREE_ROW_COUNT ? frame : TREE_ROW_COUNT * 2 - 2 - frame;
        for (uint8_t row = 0; row < TREE_ROW_COUNT; row++)
        {
            uint8_t distance = row > center ? row - center : center - row;
            uint8_t level    = distance < 4 ? 16 - distance * 4 : 0;
            for (uint8_t column = 0; column < tree_row_widths[row]; column++)
            {
                led_duty_cycles[tree_row_starts[row] + column] = level;
            }
        }
        Delay_Ms(120);
    }
}

static uint32_t tree_column_scan_mask(uint8_t column)
{
    uint32_t mask = 0;
    for (uint8_t row = 0; row < TREE_ROW_COUNT; row++)
    {
        uint8_t beam_column = column;
        if (beam_column >= tree_row_widths[row])
        {
            beam_column = tree_row_widths[row] - 1;
        }
        mask |= 1u << (tree_row_starts[row] + beam_column);
    }
    return mask;
}

static void show_row_comet(uint8_t column, uint8_t from_right)
{
    static const uint8_t trail_levels[] = {10, 6, 3};
    for (uint8_t led = 0; led < LED_MATRIX_SIZE; led++)
    {
        led_duty_cycles[led] = 0;
    }

    for (uint8_t row = 0; row < TREE_ROW_COUNT; row++)
    {
        uint8_t width = tree_row_widths[row];
        uint8_t head  = column < width ? column : width - 1;

        led_duty_cycles[tree_row_starts[row] + head] = 16;
        for (uint8_t trail = 1; trail <= sizeof(trail_levels) / sizeof(trail_levels[0]); trail++)
        {
            int8_t tail = from_right ? head + trail : head - trail;
            if (tail >= 0 && tail < width)
            {
                led_duty_cycles[tree_row_starts[row] + tail] = trail_levels[trail - 1];
            }
        }
    }
}

static void show_color_sequence_scan(void)
{
    uint8_t last_column = tree_row_widths[TREE_ROW_COUNT - 1] - 1;
    for (uint8_t column = 0; column <= last_column; column++)
    {
        led_show_mask(tree_column_scan_mask(column));
        Delay_Ms(90);
    }
    for (int8_t column = last_column - 1; column >= 0; column--)
    {
        led_show_mask(tree_column_scan_mask(column));
        Delay_Ms(90);
    }

    for (uint8_t column = 0; column <= last_column; column++)
    {
        show_row_comet(column, 0);
        Delay_Ms(100);
    }
    for (int8_t column = last_column; column >= 0; column--)
    {
        show_row_comet(column, 1);
        Delay_Ms(100);
    }
}

static uint32_t tree_center_triangle_mask(uint8_t radius)
{
    uint32_t      mask       = 0;
    const uint8_t center_row = TREE_ROW_COUNT / 2;
    for (uint8_t row = 0; row < TREE_ROW_COUNT; row++)
    {
        uint8_t distance = row > center_row ? row - center_row : center_row - row;
        if (distance > radius)
        {
            continue;
        }

        int8_t half_width = 2 * (int8_t)(radius - distance) + 1;
        for (uint8_t column = 0; column < tree_row_widths[row]; column++)
        {
            int8_t x = 2 * (int8_t)column - (int8_t)(tree_row_widths[row] - 1);
            if (x >= -half_width && x <= half_width)
            {
                mask |= 1u << (tree_row_starts[row] + column);
            }
        }
    }
    return mask;
}

static void show_center_triangle_expand(void)
{
    for (uint8_t radius = 0; radius <= 5; radius++)
    {
        led_show_mask(tree_center_triangle_mask(radius));
        Delay_Ms(180);
    }
    led_show_mask(TREE_ALL_LEDS);
    Delay_Ms(350);

    for (int8_t radius = 4; radius >= 0; radius--)
    {
        led_show_mask(tree_center_triangle_mask(radius));
        Delay_Ms(180);
    }
}

static void show_border_trace_comet(uint32_t filled, const uint8_t* path, uint8_t head_index, uint8_t path_length)
{
    static const uint8_t tail_levels[] = {10, 6, 3};
    led_show_level_mask(filled, 8);
    for (uint8_t tail = 1; tail <= sizeof(tail_levels) / sizeof(tail_levels[0]); tail++)
    {
        uint8_t tail_index = head_index + tail;
        if (tail_index < path_length)
        {
            led_duty_cycles[path[tail_index]] = tail_levels[tail - 1];
        }
    }
    led_duty_cycles[path[head_index]] = 16;
}

static void show_border_to_center_fill(void)
{
    static const uint8_t trace_path[] = {
        0, 1, 3, 6, 10, 15, 20, 25, 26, 27, 28, 29, 24, 19, 14, 9, 5, 2, 4, 7, 11, 16, 21, 22, 23, 18, 13, 8, 12, 17,
    };
    const uint8_t path_length = sizeof(trace_path) / sizeof(trace_path[0]);
    uint32_t      mask        = 0;

    for (uint8_t step = 0; step < path_length; step++)
    {
        mask |= 1u << trace_path[step];
        led_show_mask(mask);
        Delay_Ms(65);
    }
    led_show_mask(mask);
    Delay_Ms(450);

    for (uint8_t step = path_length; step > 0; step--)
    {
        uint8_t head_index = step - 1;
        mask &= ~(1u << trace_path[head_index]);
        show_border_trace_comet(mask, trace_path, head_index, path_length);
        Delay_Ms(65);
    }

    led_show_mask(0);
    Delay_Ms(250);
}

static void show_fireworks(void)
{
    uint32_t trail = 0;
    for (int8_t row = TREE_ROW_COUNT - 1; row >= 0; row--)
    {
        uint32_t current = tree_center_mask(row);
        led_show_level_mask(trail | current, 5);
        for (uint8_t led = 0; led < LED_MATRIX_SIZE; led++)
        {
            if (current & (1u << led))
            {
                led_duty_cycles[led] = 16;
            }
        }
        trail |= current;
        Delay_Ms(90);
    }

    uint32_t             burst           = 0;
    static const uint8_t launch_levels[] = {6, 8, 10, 12, 14, 16, 16, 16};
    for (uint8_t row = 0; row < TREE_ROW_COUNT; row++)
    {
        burst |= tree_row_mask(row);
        led_show_level_mask(burst, launch_levels[row]);
        Delay_Ms(75);
    }

    static const uint8_t burst_levels[] = {16, 12, 8, 4};
    for (uint8_t pulse = 0; pulse < 3; pulse++)
    {
        for (uint8_t step = 0; step < sizeof(burst_levels) / sizeof(burst_levels[0]); step++)
        {
            led_show_level_mask(TREE_ALL_LEDS, burst_levels[step]);
            Delay_Ms(55);
        }
        led_show_mask(0);
        Delay_Ms(90);
    }

    for (int8_t row = TREE_ROW_COUNT - 1; row > 0; row--)
    {
        burst &= ~tree_row_edges_mask(row);
        led_show_mask(burst);
        Delay_Ms(70);
    }

    burst = 0;
    for (uint8_t radius = 0; radius < TREE_ROW_COUNT / 2 + 1; radius++)
    {
        for (uint8_t row = 0; row < TREE_ROW_COUNT; row++)
        {
            uint8_t distance = row > TREE_ROW_COUNT / 2 ? row - TREE_ROW_COUNT / 2 : TREE_ROW_COUNT / 2 - row;
            if (distance == radius)
            {
                burst |= tree_row_mask(row);
            }
        }
        led_show_level_mask(burst, 6 + radius * 2);
        Delay_Ms(100);
    }

    for (uint8_t pulse = 0; pulse < 2; pulse++)
    {
        led_show_mask(burst);
        Delay_Ms(180);
        led_show_mask(TREE_RED_LEDS | TREE_YELLOW_LEDS);
        Delay_Ms(100);
        led_show_mask(TREE_ORANGE_LEDS);
        Delay_Ms(100);
    }

    for (int8_t row = TREE_ROW_COUNT - 1; row >= 0; row--)
    {
        burst &= ~tree_row_mask(row);
        led_show_mask(burst);
        Delay_Ms(65);
    }

    uint32_t sparks = 0;
    for (uint8_t row = 0; row < TREE_ROW_COUNT; row++)
    {
        sparks |= tree_row_edges_mask(row);
        led_show_mask(sparks);
        Delay_Ms(90);
    }
    for (int8_t row = TREE_ROW_COUNT - 1; row >= 0; row--)
    {
        sparks &= ~tree_row_edges_mask(row);
        led_show_mask(sparks | tree_center_mask(row));
        Delay_Ms(90);
    }

    static const uint32_t color_bursts[] = {
        TREE_RED_LEDS,
        TREE_ORANGE_LEDS,
        TREE_YELLOW_LEDS,
        TREE_RED_LEDS | TREE_YELLOW_LEDS,
        TREE_ORANGE_LEDS | TREE_YELLOW_LEDS,
    };
    static const uint8_t color_burst_levels[] = {16, 12, 9, 14, 11};
    for (uint8_t round = 0; round < 2; round++)
    {
        for (uint8_t color = 0; color < sizeof(color_bursts) / sizeof(color_bursts[0]); color++)
        {
            led_show_level_mask(color_bursts[color], color_burst_levels[color]);
            Delay_Ms(100);
            led_show_mask(0);
            Delay_Ms(45);
        }
    }

    for (uint8_t flash = 0; flash < 3; flash++)
    {
        led_show_level_mask(TREE_ALL_LEDS, 16);
        Delay_Ms(180);
        led_show_level_mask(TREE_RED_LEDS | TREE_YELLOW_LEDS, 12);
        Delay_Ms(110);
        led_show_level_mask(TREE_ORANGE_LEDS, 8);
        Delay_Ms(110);
    }
    led_show_mask(TREE_ALL_LEDS);
    Delay_Ms(400);
}

static void show_settling_snow(void)
{
    uint32_t settled = 0;
    for (int8_t row = TREE_ROW_COUNT - 1; row >= 0; row--)
    {
        uint32_t snow = tree_row_edges_mask(row);
        if (tree_row_widths[row] >= 3)
        {
            snow |= tree_center_mask(row);
        }
        settled |= snow;
        led_show_mask(settled);
        Delay_Ms(180);
    }

    for (int8_t row = TREE_ROW_COUNT - 1; row >= 0; row--)
    {
        uint32_t snow = tree_row_edges_mask(row);
        if (tree_row_widths[row] >= 3)
        {
            snow |= tree_center_mask(row);
        }
        settled &= ~snow;
        led_show_mask(settled);
        Delay_Ms(140);
    }
}

static void show_color_wave(void)
{
    for (uint8_t step = 0; step < 11; step++)
    {
        uint8_t  first_row = step < TREE_ROW_COUNT - 2 ? step : 10 - step;
        uint32_t band      = 0;
        for (uint8_t offset = 0; offset < 3; offset++)
        {
            band |= tree_row_mask(first_row + offset);
        }
        led_show_mask(band);
        Delay_Ms(180);
    }
}

static void show_bouncing_ornament(void)
{
    for (uint8_t bounce = 0; bounce < 4; bounce++)
    {
        uint8_t level = 16 - bounce * 3;
        for (uint8_t step = 0; step < TREE_ROW_COUNT * 2 - 1; step++)
        {
            uint8_t row = step < TREE_ROW_COUNT ? step : TREE_ROW_COUNT * 2 - 2 - step;
            led_show_level_mask(tree_center_mask(row), level);
            Delay_Ms(110);
        }
    }
}

static void show_border_bounce(void)
{
    static const uint8_t border_path[] = {
        0, 1, 3, 6, 10, 15, 20, 25, 26, 27, 28, 29, 24, 19, 14, 9, 5, 2, 0,
    };
    const uint8_t last = sizeof(border_path) / sizeof(border_path[0]) - 1;

    for (uint8_t step = 0; step < last * 2; step++)
    {
        uint8_t path_index = step <= last ? step : last * 2 - step;
        led_show_mask(1u << border_path[path_index]);
        Delay_Ms(100);
    }
}

static uint32_t tree_ball_mask(uint8_t center_row, uint8_t radius)
{
    uint32_t mask = 0;
    for (uint8_t row = 0; row < TREE_ROW_COUNT; row++)
    {
        uint8_t row_distance = row > center_row ? row - center_row : center_row - row;
        if (row_distance > radius)
        {
            continue;
        }

        uint8_t column_radius = radius - row_distance;
        for (uint8_t column = 0; column < tree_row_widths[row]; column++)
        {
            int8_t x = 2 * (int8_t)column - (int8_t)(tree_row_widths[row] - 1);
            if (x >= -(2 * column_radius + 1) && x <= 2 * column_radius + 1)
            {
                mask |= 1u << (tree_row_starts[row] + column);
            }
        }
    }
    return mask;
}

static void show_expanding_bounce(void)
{
    for (uint8_t radius = 0; radius < 5; radius++)
    {
        for (uint8_t step = 0; step < TREE_ROW_COUNT * 2 - 1; step++)
        {
            uint8_t center = step < TREE_ROW_COUNT ? step : TREE_ROW_COUNT * 2 - 2 - step;
            led_show_mask(tree_ball_mask(center, radius));
            Delay_Ms(100);
        }
    }
    led_show_mask(TREE_ALL_LEDS);
    Delay_Ms(500);
}

static void show_multiplying_balls(void)
{
    uint32_t settled = 0;
    for (uint8_t row = 0; row < TREE_ROW_COUNT; row++)
    {
        for (uint8_t step = 0; step < tree_row_widths[row]; step++)
        {
            uint8_t  column = row & 1 ? tree_row_widths[row] - 1 - step : step;
            uint32_t ball   = 1u << (tree_row_starts[row] + column);
            led_show_mask(settled | ball);
            Delay_Ms(80);
            settled |= ball;
            led_show_mask(settled);
            Delay_Ms(80);
        }
    }
}

static void show_hourglass(void)
{
    const uint8_t chamber_rows = TREE_ROW_COUNT / 2;
    for (uint8_t direction = 0; direction < 2; direction++)
    {
        for (uint8_t step = 0; step <= chamber_rows; step++)
        {
            uint8_t  top_rows    = direction ? step : chamber_rows - step;
            uint8_t  bottom_rows = chamber_rows - top_rows;
            uint32_t sand        = tree_prefix_mask(top_rows);
            for (uint8_t i = 0; i < bottom_rows; i++)
            {
                sand |= tree_row_mask(TREE_ROW_COUNT - 1 - i);
            }

            led_show_mask(sand);
            Delay_Ms(350);

            if (step > 0 && step < chamber_rows)
            {
                uint8_t grain_row = direction ? chamber_rows - step : chamber_rows + step - 1;
                led_show_mask(sand | tree_center_mask(grain_row));
                Delay_Ms(100);
            }
        }
        led_show_mask(TREE_ALL_LEDS);
        Delay_Ms(180);
    }
}

static void show_starburst(void)
{
    for (uint8_t pulse = 0; pulse < 2; pulse++)
    {
        uint32_t burst = 1u;
        led_show_mask(burst);
        Delay_Ms(100);
        for (uint8_t row = 1; row < TREE_ROW_COUNT; row++)
        {
            burst |= tree_row_edges_mask(row);
            led_show_level_mask(burst, 16);
            Delay_Ms(90);
            led_show_level_mask(burst, 5);
            Delay_Ms(60);
        }
        for (int8_t row = TREE_ROW_COUNT - 1; row > 0; row--)
        {
            burst &= ~tree_row_edges_mask(row);
            led_show_mask(burst);
            Delay_Ms(70);
        }
    }
}

static void show_candle_glow(void)
{
    static const uint8_t levels[] = {4, 6, 9, 13, 16, 14, 11, 8, 6, 9, 13, 16, 12, 7};
    for (uint8_t cycle = 0; cycle < 2; cycle++)
    {
        for (uint8_t step = 0; step < sizeof(levels) / sizeof(levels[0]); step++)
        {
            show_candle_frame(TREE_CANDLE_FLAME_GLOW, levels[step]);
            Delay_Ms(180);
        }
    }
}

static void show_christmas_countdown(void)
{
    for (int8_t bars = 5; bars >= 0; bars--)
    {
        uint32_t mask = 0;
        for (uint8_t bar = 0; bar < bars; bar++)
        {
            mask |= tree_row_mask(TREE_ROW_COUNT - 1 - bar);
        }
        led_show_mask(mask);
        Delay_Ms(900);
        led_show_mask(0);
        Delay_Ms(180);
    }
}

static void show_alternating_garland(void)
{
    uint32_t garland = 0;
    for (uint8_t row = 0; row < TREE_ROW_COUNT; row++)
    {
        for (uint8_t step = 0; step < tree_row_widths[row]; step++)
        {
            uint8_t column = row & 1 ? tree_row_widths[row] - 1 - step : step;
            garland |= 1u << (tree_row_starts[row] + column);
            led_show_mask(garland);
            Delay_Ms(80);
        }
    }

    for (int8_t row = TREE_ROW_COUNT - 1; row >= 0; row--)
    {
        for (uint8_t step = 0; step < tree_row_widths[row]; step++)
        {
            uint8_t column = row & 1 ? step : tree_row_widths[row] - 1 - step;
            garland &= ~(1u << (tree_row_starts[row] + column));
            led_show_mask(garland);
            Delay_Ms(80);
        }
    }
}

static void show_candy_cane(void)
{
    for (uint8_t step = 0; step < 12; step++)
    {
        uint8_t  lit_rows = step < 6 ? step + 1 : 11 - step;
        uint32_t mask     = 0;
        for (uint8_t i = 0; i < lit_rows; i++)
        {
            mask |= tree_row_mask(candy_cane_rows[i]);
        }
        led_show_mask(mask);
        Delay_Ms(250);
    }
}

static void show_growing_tree(void)
{
    for (uint8_t step = 0; step < TREE_ROW_COUNT * 2; step++)
    {
        uint8_t lit_rows = step < TREE_ROW_COUNT ? step + 1 : TREE_ROW_COUNT * 2 - 1 - step;
        led_show_mask(tree_prefix_mask(lit_rows));
        Delay_Ms(220);
    }
}

static void show_windmill(void)
{
    static const int8_t directions[8][2] = {
        {0, -2}, {1, -1}, {2, 0}, {1, 1}, {0, 2}, {-1, 1}, {-2, 0}, {-1, -1},
    };

    for (uint8_t frame = 0; frame < 16; frame++)
    {
        uint32_t mask     = 0;
        uint8_t  rotation = frame % 8;
        for (uint8_t row = 0; row < TREE_ROW_COUNT; row++)
        {
            int8_t y = 2 * (int8_t)row - 8;
            for (uint8_t column = 0; column < tree_row_widths[row]; column++)
            {
                int8_t x = 2 * (int8_t)column - (int8_t)(tree_row_widths[row] - 1);
                for (uint8_t blade = 0; blade < 3; blade++)
                {
                    uint8_t direction = (rotation + blade * 3) % 8;
                    int16_t dx        = directions[direction][0];
                    int16_t dy        = directions[direction][1];
                    int16_t dot       = x * dx + y * dy;
                    int16_t cross     = x * dy - y * dx;
                    if (dot >= 0 && cross >= -2 && cross <= 2)
                    {
                        mask |= 1u << (tree_row_starts[row] + column);
                    }
                }
            }
        }
        led_show_mask(mask);
        Delay_Ms(150);
    }
}

static void set_effect_position(uint8_t effect, uint8_t position)
{
    for (uint8_t led = 0; led < LED_MATRIX_SIZE; led++)
    {
        led_duty_cycles[led] = led >= position ? effects[effect][led - position] : 0;
    }
}

static void set_chase_positions(uint8_t step, uint8_t dot_count)
{
    uint8_t cycle_length = LED_MATRIX_SIZE * 2 - 2;
    uint8_t spacing      = cycle_length / dot_count;
    for (uint8_t led = 0; led < LED_MATRIX_SIZE; led++)
    {
        led_duty_cycles[led] = 0;
    }

    for (uint8_t dot = 0; dot < dot_count; dot++)
    {
        uint8_t offset            = dot * spacing;
        uint8_t phase             = (step + cycle_length - offset) % cycle_length;
        uint8_t position          = phase < LED_MATRIX_SIZE ? phase : cycle_length - phase;
        led_duty_cycles[position] = effects[0][0];
    }
}

static void set_comet_positions(uint8_t head, uint8_t comet_count)
{
    for (uint8_t led = 0; led < LED_MATRIX_SIZE; led++)
    {
        led_duty_cycles[led] = 0;
    }

    uint8_t spacing = LED_MATRIX_SIZE / comet_count;
    for (uint8_t comet = 0; comet < comet_count; comet++)
    {
        uint8_t offset = comet * spacing;
        if (head < offset)
        {
            continue;
        }

        uint8_t comet_head = head - offset;
        for (uint8_t trail = 0; trail < 4; trail++)
        {
            if (comet_head >= trail && comet_head - trail < LED_MATRIX_SIZE)
            {
                led_duty_cycles[comet_head - trail] = effects[1][trail];
            }
        }
    }
}

int main(void)
{
    SystemInit();
    Delay_Ms(100);

    // All six pins start as floating inputs (every LED off).
    led_matrix_init();

    // Start the 50 kHz scan interrupt.
    systick_init();

    while (1)
    {
        uint8_t effect_number = 0;

        // Chase along the tree's LED order (LED0 at the top, LED29 at the bottom).
        for (uint8_t e = 0; e < sizeof(effects) / sizeof(effects[0]); e++)
        {
            show_effect_marker(++effect_number);
            if (e == 0)
            {
                for (uint8_t step = 0; step < LED_MATRIX_SIZE * 2 - 1; step++)
                {
                    uint8_t position = step < LED_MATRIX_SIZE ? step : LED_MATRIX_SIZE * 2 - 2 - step;
                    set_effect_position(e, position);
                    Delay_Ms(75);
                }
                for (uint8_t step = 0; step < LED_MATRIX_SIZE * 2 - 2; step++)
                {
                    set_chase_positions(step, 5);
                    Delay_Ms(75);
                }
            }
            else
            {
                for (uint8_t head = 0; head < LED_MATRIX_SIZE + 4; head++)
                {
                    set_comet_positions(head, 1);
                    Delay_Ms(75);
                }

                uint8_t comet_spacing = LED_MATRIX_SIZE / 3;
                for (uint8_t head = 0; head < LED_MATRIX_SIZE + 4 + 2 * comet_spacing; head++)
                {
                    set_comet_positions(head, 3);
                    Delay_Ms(75);
                }
            }
        }

        show_effect_marker(++effect_number);
        show_row_twinkle_wave();
        show_effect_marker(++effect_number);
        show_center_triangle_expand();
        show_border_bounce();
        show_starburst();

        show_effect_marker(++effect_number);
        show_border_to_center_fill();

        // Cycle through color combinations and tree-wide patterns.
        const uint8_t color_modes[] = {
            FONT_RED,           FONT_ORANGE,     FONT_YELLOW,       FONT_RED_ORANGE,
            FONT_ORANGE_YELLOW, FONT_RED_YELLOW, FONT_TREE_OUTLINE, FONT_TREE_CORE,
        };
        show_effect_marker(++effect_number);
        for (uint8_t repeat = 0; repeat < 2; repeat++)
        {
            for (uint8_t i = 0; i < sizeof(color_modes) / sizeof(color_modes[0]); i++)
            {
                show_font_glow(color_modes[i]);
            }

            show_color_sequence_scan();
            show_full_tree_glow();
            for (uint8_t flash = 0; flash < 4; flash++)
            {
                for (uint8_t level = 0; level <= 16; level += 4)
                {
                    led_show_level_mask(font[FONT_FULL], level);
                    Delay_Ms(35);
                }
                for (int8_t level = 12; level >= 0; level -= 4)
                {
                    led_show_level_mask(font[FONT_FULL], level);
                    Delay_Ms(35);
                }
                Delay_Ms(100);
            }
        }

        // Topper star.
        show_effect_marker(++effect_number);
        led_show_font(FONT_STAR);
        Delay_Ms(500);
        led_show_font(FONT_SPACE);
        Delay_Ms(180);
        led_show_font(FONT_STAR);
        Delay_Ms(500);

        show_effect_marker(++effect_number);
        show_heart_effect();

        // Candle body remains lit while the larger flame flickers.
        static const uint8_t candle_flicker_delays[] = {220, 90, 150, 80, 240, 100, 180, 90};
        static const uint8_t candle_flicker_levels[] = {16, 12, 15, 8, 14, 10, 16, 9};
        show_effect_marker(++effect_number);
        for (uint8_t i = 0; i < sizeof(candle_flicker_delays) / sizeof(candle_flicker_delays[0]); i++)
        {
            uint8_t candle = i & 1 ? FONT_CANDLE_B : FONT_CANDLE_A;
            show_candle_frame(font[candle], candle_flicker_levels[i]);
            Delay_Ms(candle_flicker_delays[i]);
        }
        show_candle_glow();

        show_effect_marker(++effect_number);
        static const uint8_t twinkle_levels_a[] = {0, 3, 7, 12, 16, 10, 4, 0, 2, 8, 14, 5};
        static const uint8_t twinkle_levels_b[] = {2, 6, 11, 16, 9, 3, 0, 5, 12, 16, 7, 1};
        for (uint8_t step = 0; step < sizeof(twinkle_levels_a) / sizeof(twinkle_levels_a[0]); step++)
        {
            led_show_level_mask(font[FONT_TWINKLE_A], twinkle_levels_a[step]);
            Delay_Ms(160);
            led_show_level_mask(font[FONT_TWINKLE_B], twinkle_levels_b[step]);
            Delay_Ms(160);
        }

        show_effect_marker(++effect_number);
        show_settling_snow();
        show_effect_marker(++effect_number);
        show_color_wave();
        show_effect_marker(++effect_number);
        show_bouncing_ornament();
        show_effect_marker(++effect_number);
        show_expanding_bounce();
        show_effect_marker(++effect_number);
        show_multiplying_balls();
        show_effect_marker(++effect_number);
        show_hourglass();
        show_effect_marker(++effect_number);
        show_christmas_countdown();
        show_effect_marker(++effect_number);
        for (uint8_t encore = 0; encore < 2; encore++)
        {
            show_fireworks();
        }
        show_effect_marker(++effect_number);
        show_alternating_garland();
        show_effect_marker(++effect_number);
        show_candy_cane();
        show_effect_marker(++effect_number);
        show_growing_tree();
        show_effect_marker(++effect_number);
        show_windmill();
    }
}
