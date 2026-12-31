#include "video-crash.h"

#include <stdbool.h>

#include "esp_attr.h"
#include "esp_cpu.h"
#include "esp_rom_sys.h"
#include "hal/axi_dma_ll.h"
#include "hal/gdma_channel.h"
#include "hal/gpio_ll.h"
#include "hal/lcd_ll.h"
#include "rom/cache.h"
#include "soc/gpio_sig_map.h"

#define CYCLES_PER_US CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ
#define LIMIT_US 10000 /* for the channel to stop */
#define DMA_CHANNELS 3
#define BURST_SIZE 64 /* as IDF's RGB driver */
#define ALL_INTERRUPTS 0xffffffff

/* The hardware's layout: gdma_link.c, in IDF. */
typedef struct Descriptor Descriptor;
struct Descriptor {
    uint32_t size : 12;
    uint32_t length : 12;
    uint32_t unused : 6;
    uint32_t end : 1;
    uint32_t owned_by_dma : 1;
    const uint8_t *buffer;
    const Descriptor *next;
    uint32_t padding; /* the DMA wants them at multiples of 8 */
};

#define PART_SIZE 4032u /* the most that is under 4,096 and a multiple of 64 */
#define MOST_PARTS ((VIDEO_CRASH_MAX_SIZE + PART_SIZE - 1) / PART_SIZE)
#define ROUND_UP(size) \
    (((size) + VIDEO_CRASH_ALIGNMENT - 1) / VIDEO_CRASH_ALIGNMENT * VIDEO_CRASH_ALIGNMENT)

/* In the internal memory, on cache lines of its own. */
static _Alignas(VIDEO_CRASH_ALIGNMENT) union {
    Descriptor parts[MOST_PARTS];
    uint8_t lines[ROUND_UP(MOST_PARTS * sizeof(Descriptor))];
} ring;

/* The pins of a component have the weights 8, 4, 2 and 1. Its levels are only 0, 5, A and F, so the
 * first and the third always go together, and so do the other two. */
static const struct {
    uint8_t gpio, bit;
} color_pins[] = {
    { 20, 5 }, { 21, 4 }, { 22, 5 }, { 3, 4 },  /* R3 to R0 */
    { 23, 3 }, { 26, 2 }, { 27, 3 }, { 2, 2 },  /* G3 to G0 */
    { 32, 1 }, { 33, 0 }, { 47, 1 }, { 48, 0 }, /* B3 to B0 */
};

static lcd_cam_dev_t *const lcd = LCD_LL_GET_HW(0);
static axi_dma_dev_t *const dma = &AXI_DMA;

uint8_t video_crash_color(uint16_t rgb)
{
    return (uint8_t)((rgb >> 10 & 3) << 4 | (rgb >> 6 & 3) << 2 | (rgb >> 2 & 3));
}

void video_crash_write_back(const uint8_t *from, size_t size)
{
    uint32_t start = (uint32_t)from / VIDEO_CRASH_ALIGNMENT * VIDEO_CRASH_ALIGNMENT;
    uint32_t end = ROUND_UP((uint32_t)from + size);

    /* The first cache writes to the second one, and only that one to the PSRAM. */
    Cache_WriteBack_Addr(CACHE_MAP_L1_DCACHE, start, end - start);
    Cache_WriteBack_Addr(CACHE_MAP_L2_CACHE, start, end - start);
}

static int find_channel(void)
{
    for (int i = 0; i < DMA_CHANNELS; i++)
        if (dma->out[i].conf.out_peri_sel.peri_out_sel_chn == SOC_GDMA_TRIG_PERIPH_LCD0)
            return i;
    return -1;
}

static void silence_interrupts(int channel)
{
    int __DECLARE_RCC_ATOMIC_ENV __attribute__((unused)); /* nothing else runs */

    lcd_ll_enable_interrupt(lcd, LCD_LL_EVENT_RGB, false);
    lcd_ll_clear_interrupt_status(lcd, ALL_INTERRUPTS);
    axi_dma_ll_tx_enable_interrupt(dma, channel, ALL_INTERRUPTS, false);
    axi_dma_ll_tx_clear_interrupt_status(dma, channel, ALL_INTERRUPTS);
}

static void stop_lcd(void)
{
    lcd_ll_stop(lcd);
    lcd_ll_reset(lcd);
    lcd_ll_fifo_reset(lcd);
}

static bool reset_channel(int channel)
{
    axi_dma_ll_tx_stop(dma, channel);
    uint32_t since = esp_cpu_get_cycle_count();
    /* Not while it still waits for an answer from the memory. */
    while (!axi_dma_ll_tx_is_reset_avail(dma, channel))
        if (esp_cpu_get_cycle_count() - since > LIMIT_US * CYCLES_PER_US)
            return false;
    axi_dma_ll_tx_reset_channel(dma, channel);
    return true;
}

static void set_channel(int channel)
{
    /* Nobody gives the descriptors back, so the DMA must neither look at the owner nor change it. */
    axi_dma_ll_tx_enable_owner_check(dma, channel, false);
    axi_dma_ll_tx_enable_auto_write_back(dma, channel, false);
    axi_dma_ll_tx_set_eof_mode(dma, channel, 0);
    axi_dma_ll_tx_enable_descriptor_burst(dma, channel, true);
    axi_dma_ll_tx_set_burst_size(dma, channel, BURST_SIZE);
}

/* The active width of the timing counts pixels, one per clock with 16 lines and with 8, so it stays. */
static void set_8_lines(void)
{
    lcd_ll_set_data_wire_width(lcd, 8);
    lcd_ll_set_dma_read_stride(lcd, 8);
    for (unsigned i = 0; i < sizeof color_pins / sizeof color_pins[0]; i++)
        gpio_ll_set_output_signal_matrix_source(
            &GPIO, color_pins[i].gpio, LCD_DATA_OUT_PAD_OUT0_IDX + color_pins[i].bit, false);
}

static void make_ring(const uint8_t *picture, size_t size)
{
    size_t count = (size + PART_SIZE - 1) / PART_SIZE;

    for (size_t i = 0; i < count; i++) {
        bool last = i == count - 1;
        size_t length = last ? size - i * PART_SIZE : PART_SIZE;

        ring.parts[i] = (Descriptor){
            .size = length & 0xfff,
            .length = length & 0xfff,
            .end = last,
            .owned_by_dma = 1,
            .buffer = picture + i * PART_SIZE,
            .next = &ring.parts[last ? 0 : i + 1],
        };
    }
    /* The internal memory is behind the first cache only. */
    Cache_WriteBack_Addr(CACHE_MAP_L1_DCACHE, (uint32_t)&ring, sizeof ring);
}

const char *video_crash_start(const uint8_t *picture, size_t size)
{
    if (size == 0 || size > VIDEO_CRASH_MAX_SIZE || (uint32_t)picture % VIDEO_CRASH_ALIGNMENT != 0)
        return "the picture's size or address";

    int channel = find_channel();
    if (channel < 0)
        return "AXI_DMA out_peri_sel: no channel is the LCD's";

    silence_interrupts(channel);
    stop_lcd();
    if (!reset_channel(channel))
        return "AXI_DMA out_reset_avail: the channel doesn't stop";
    set_channel(channel);
    set_8_lines();
    make_ring(picture, size);
    video_crash_write_back(picture, size);

    axi_dma_ll_tx_set_desc_addr(dma, channel, (uint32_t)&ring.parts[0]);
    axi_dma_ll_tx_start(dma, channel);
    esp_rom_delay_us(1); /* the first pixels must be in the LCD's FIFO, says IDF's driver */
    lcd_ll_start(lcd);
    return NULL;
}
