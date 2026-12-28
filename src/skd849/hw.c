/* SPDX-License-Identifier: GPL-2.0 */
#include "hw.h"
#include "flash.h"
#include "board.h"
#include "webapi.h"
#include <stdarg.h>

void *bw_memcpy(void *dst, const void *src, size_t n)
{
	uint8_t *d = (uint8_t *)dst;
	const uint8_t *s = (const uint8_t *)src;
	while (n--)
		*d++ = *s++;
	return dst;
}

void *bw_memset(void *s, int c, size_t n)
{
	uint8_t *p = (uint8_t *)s;
	while (n--)
		*p++ = (uint8_t)c;
	return s;
}

const char *bw_strstr(const char *h, const char *n)
{
	uint32_t nl = bw_strlen(n);
	if (!nl) return h;
	while (*h) {
		if (bw_strncmp(h, n, nl) == 0) return h;
		h++;
	}
	return NULL;
}

int bw_memcmp(const void *a, const void *b, size_t n)
{
	const uint8_t *x = (const uint8_t *)a;
	const uint8_t *y = (const uint8_t *)b;
	while (n--) {
		if (*x != *y)
			return (int)*x - (int)*y;
		x++;
		y++;
	}
	return 0;
}

size_t bw_strlen(const char *s)
{
	size_t n = 0;
	while (s[n])
		n++;
	return n;
}

int bw_strcmp(const char *a, const char *b)
{
	while (*a && *a == *b) {
		a++;
		b++;
	}
	return (int)(uint8_t)*a - (int)(uint8_t)*b;
}

int bw_strncmp(const char *a, const char *b, size_t n)
{
	while (n && *a && *a == *b) {
		a++;
		b++;
		n--;
	}
	if (!n)
		return 0;
	return (int)(uint8_t)*a - (int)(uint8_t)*b;
}

void bw_strlcpy(char *dst, const char *src, size_t dstsz)
{
	size_t i = 0;
	if (!dstsz)
		return;
	while (i + 1 < dstsz && src[i]) {
		dst[i] = src[i];
		i++;
	}
	dst[i] = '\0';
}

/* ---------- Timer ---------- */
static uint64_t g_cntfrq = 25000000ULL;

void timer_init(void)
{
	uint64_t f = read_cntfrq();
	if (f > 1000000ULL && f < 1000000000ULL)
		g_cntfrq = f;
}

void udelay(uint32_t us)
{
	uint64_t start = read_cntpct();
	uint64_t ticks = ((uint64_t)us * g_cntfrq) / 1000000ULL;
	if (!ticks)
		ticks = 1;
	while ((read_cntpct() - start) < ticks)
		;
}

void mdelay(uint32_t ms)
{
	while (ms--)
		udelay(1000);
}

uint64_t get_time_ms(void)
{
	return (read_cntpct() * 1000ULL) / g_cntfrq;
}

/* ---------- UART0 (PL011 offsets) ---------- */
#define UART_DR		0x04
#define UART_FR		0x14
#define UART_FR_TXFF	(1U << 5)
#define UART_FR_BUSY	(1U << 3)

void uart_putc(char c)
{
	if (c == '\n')
		uart_putc('\r');
	while (mmio_r32(UART0_BASE + UART_FR) & UART_FR_TXFF)
		;
	mmio_w32(UART0_BASE + UART_DR, (uint8_t)c);
}

void uart_puts(const char *s)
{
	while (*s)
		uart_putc(*s++);
}

void uart_flush(void)
{
	uint32_t i;
	for (i = 0; i < 100000; i++) {
		if (!(mmio_r32(UART0_BASE + UART_FR) & UART_FR_BUSY))
			break;
	}
}

struct out_ctx {
	char *buf;
	size_t cap;
	size_t len;
};

static void out_ch(struct out_ctx *ctx, char c)
{
	if (!ctx->buf) {
		uart_putc(c);
		ctx->len++;
	} else {
		if (ctx->len + 1 < ctx->cap)
			ctx->buf[ctx->len] = c;
		ctx->len++;
	}
}

static void fmt_uint(struct out_ctx *ctx, uint64_t val, unsigned base,
		     int width, char pad, int upper)
{
	char tmp[24];
	int i = 0;
	const char *digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";

	if (val == 0) {
		tmp[i++] = '0';
	} else {
		while (val) {
			tmp[i++] = digits[val % base];
			val /= base;
		}
	}
	while (i < width)
		tmp[i++] = pad;
	while (i > 0)
		out_ch(ctx, tmp[--i]);
}

static void bvformat(struct out_ctx *ctx, const char *fmt, va_list ap)
{
	while (*fmt) {
		char pad = ' ';
		int width = 0;
		int lcnt = 0;

		if (*fmt != '%') {
			out_ch(ctx, *fmt++);
			continue;
		}
		fmt++;
		if (*fmt == '0') {
			pad = '0';
			fmt++;
		}
		while (*fmt >= '0' && *fmt <= '9') {
			width = width * 10 + (*fmt - '0');
			fmt++;
		}
		while (*fmt == 'l') {
			lcnt++;
			fmt++;
		}
		switch (*fmt) {
		case '\0':
			return;
		case '%':
			out_ch(ctx, '%');
			break;
		case 'c':
			out_ch(ctx, (char)va_arg(ap, int));
			break;
		case 's': {
			const char *s = va_arg(ap, const char *);
			size_t slen, k;
			if (!s)
				s = "(null)";
			slen = bw_strlen(s);
			for (k = slen; (int)k < width; k++)
				out_ch(ctx, ' ');
			while (*s)
				out_ch(ctx, *s++);
			break;
		}
		case 'd': {
			int64_t v = (lcnt >= 1) ? va_arg(ap, int64_t)
						: (int64_t)va_arg(ap, int);
			if (v < 0) {
				out_ch(ctx, '-');
				v = -v;
				if (width > 0)
					width--;
			}
			fmt_uint(ctx, (uint64_t)v, 10, width, pad, 0);
			break;
		}
		case 'u': {
			uint64_t v = (lcnt >= 1) ? va_arg(ap, uint64_t)
						 : (uint64_t)va_arg(ap, unsigned int);
			fmt_uint(ctx, v, 10, width, pad, 0);
			break;
		}
		case 'x':
		case 'X': {
			uint64_t v = (lcnt >= 1) ? va_arg(ap, uint64_t)
						 : (uint64_t)va_arg(ap, unsigned int);
			fmt_uint(ctx, v, 16, width, pad, *fmt == 'X');
			break;
		}
		case 'p': {
			uint64_t v = (uint64_t)(uintptr_t)va_arg(ap, void *);
			out_ch(ctx, '0');
			out_ch(ctx, 'x');
			fmt_uint(ctx, v, 16, 8, '0', 0);
			break;
		}
		default:
			out_ch(ctx, '%');
			out_ch(ctx, *fmt);
			break;
		}
		fmt++;
	}
}

void bprintf(const char *fmt, ...)
{
	struct out_ctx ctx = { NULL, 0, 0 };
	va_list ap;
	va_start(ap, fmt);
	bvformat(&ctx, fmt, ap);
	va_end(ap);
}

int bsnprintf(char *buf, size_t sz, const char *fmt, ...)
{
	struct out_ctx ctx = { buf, sz, 0 };
	va_list ap;
	va_start(ap, fmt);
	bvformat(&ctx, fmt, ap);
	va_end(ap);
	if (sz > 0) {
		size_t nul = (ctx.len < sz) ? ctx.len : (sz - 1);
		buf[nul] = '\0';
	}
	return (int)ctx.len;
}

int bvsnprintf(char *buf, size_t sz, const char *fmt, va_list ap)
{
	struct out_ctx ctx = { buf, sz, 0 };
	bvformat(&ctx, fmt, ap);
	if (sz > 0) {
		size_t nul = (ctx.len < sz) ? ctx.len : (sz - 1);
		buf[nul] = '\0';
	}
	return (int)ctx.len;
}

/* ---------- GPIO & LEDs (SKD849, ZX279131, direct GPIO, active-low) ---------- */
#define GPIO_DIR(b)		(GPIO_BASE + ((b) * 0x40U) + 0x00U)
#define GPIO_IN_VAL(b)		(GPIO_BASE + ((b) * 0x40U) + 0x14U)
#define GPIO_OUT_SET(b)		(GPIO_BASE + ((b) * 0x40U) + 0x18U)
#define GPIO_OUT_CLR(b)		(GPIO_BASE + ((b) * 0x40U) + 0x1cU)

static void gpio_pinmux_to_gpio(uint32_t gpio)
{
	/* ZX279131 has no pinctrl driver for GPIO pads (PonWrt gpio-zx279131
	 * drives LEDs/keys as plain GPIOs). Do NOT apply the ZX279133 PinMux
	 * table here: it would write unrelated ZX279131 pinmux registers. */
	(void)gpio;
}

static void gpio_set_dir_in(uint32_t pin)
{
	uint32_t b = pin >> 4;
	uint32_t m = 1U << (pin & 15U);
	mmio_w32(GPIO_DIR(b), mmio_r32(GPIO_DIR(b)) & ~m);
}

void gpio_init(void)
{
	/* ZX279131: no pinmux rewrite needed; leave eth/PHY lines to boot. */
}

void gpio_config_input(uint32_t pin)
{
	gpio_pinmux_to_gpio(pin);
	gpio_set_dir_in(pin);
}

int gpio_get(uint32_t pin)
{
	uint32_t b = pin >> 4;
	uint32_t m = 1U << (pin & 15U);
	gpio_pinmux_to_gpio(pin);
	return (mmio_r32(GPIO_IN_VAL(b)) & m) ? 1 : 0;
}

int recovery_button_pressed(void)
{
	if (gpio_get(GPIO_BTN_RESET) == 0)
		return (int)GPIO_BTN_RESET;
	return -1;
}

void gpio_set_output(uint32_t pin, int high)
{
	uint32_t b = pin >> 4;
	uint32_t m = 1U << (pin & 15U);
	gpio_pinmux_to_gpio(pin);
	mmio_w32(GPIO_DIR(b), mmio_r32(GPIO_DIR(b)) | m);
	if (high)
		mmio_w32(GPIO_OUT_SET(b), m);
	else
		mmio_w32(GPIO_OUT_CLR(b), m);
}

void led_set(uint32_t pin, int on)
{
	/* SKD849 LEDs are active-low direct GPIOs (on = drive low).
	 * Direction must be set to OUTPUT before OUT_SET/OUT_CLR; at Web entry
	 * the pads may still be DIR=IN and a value write alone does nothing. */
	uint32_t b = pin >> 4;
	uint32_t m = 1U << (pin & 15U);

	mmio_w32(GPIO_DIR(b), mmio_r32(GPIO_DIR(b)) | m);
	if (on)
		mmio_w32(GPIO_OUT_CLR(b), m);
	else
		mmio_w32(GPIO_OUT_SET(b), m);
}

void led_drive(uint32_t pin, int low)
{
	uint32_t b = pin >> 4, m = 1U << (pin & 15U);
	mmio_w32(GPIO_DIR(b), mmio_r32(GPIO_DIR(b)) | m);
	if (low)
		mmio_w32(GPIO_OUT_CLR(b), m);
	else
		mmio_w32(GPIO_OUT_SET(b), m);
}

void led_dbg_dump(uint32_t pin)
{
	uint32_t b = pin >> 4;
	uint32_t m = 1U << (pin & 15U);
	uint32_t dir = mmio_r32(GPIO_DIR(b));
	uint32_t in = mmio_r32(GPIO_IN_VAL(b));
	uint32_t set = mmio_r32(GPIO_OUT_SET(b));
	uint32_t clr = mmio_r32(GPIO_OUT_CLR(b));
	(void)dir; (void)in; (void)set; (void)clr;
}

uint32_t g_eth_rx_cnt, g_eth_tx_cnt;

/* ZX279131: WDT0 feed (same registers as the vendor U-Boot reset path).
 * zxboot / the previous OS can leave WDT0 armed; without feeding it the
 * board resets itself after its timeout while we sit in the Web server. */
void wdt_feed(void)
{
	uint32_t v;
	mmio_w32(0x14f00034UL, mmio_r32(0x14f00034UL) | 0x3U);
	v = mmio_r32(0x14f09018UL);
	mmio_w32(0x14f09018UL, 0x12340000UL | (v ^ 0x3cU));
}

void soc_reset(void)
{
	bprintf("[SKD849] Rebooting SoC...\n");
	uart_flush();
	mdelay(20);
	/* ZX279131 reset (vendor U-Boot 0x36cfc): TOPCRM+0x04=0x103, +0x48=1.
	 * (+0x204 only exists on ZX279132/133.) */
	mmio_w32(TOPCRM_BASE + 0x04U, 0x103U);
	mmio_w32(TOPCRM_BASE + 0x48U, 1U);
	for (;;)
		mdelay(100);
}

/* ---------- Denali parallel NAND (ZX279131 SKD849, PIO/INDEX_ADDR) ----------
 * SKD849 flash = Toshiba TC58NVG1S3H 2Gb (256 MiB, 8-bit): ID 98 da 90 15.
 * 2K page, 64 pages/block (128 KiB block). The vendor u-boot programs the
 * Denali controller with spare=64B and BCH 4-bit/512B (live 2026-12-28:
 * "[NAND] Denali page=2048 oob=64 ppb=64 row3=1 ecc=4/512 bytes=8"), and
 * the ZTE kernel adapts to that register value, so we snapshot and follow
 * the live controller registers rather than hardcoding 128B/8-bit. */
#define DENALI_REG_BASE		0x01000000UL
#define DENALI_HOST_BASE	0x01080000UL

#define DENALI_MAP01		(1U << 26)
#define DENALI_MAP10		(2U << 26)
#define DENALI_MAP11		(3U << 26)
#define DENALI_MAP11_CMD	(DENALI_MAP11 | 0U)
#define DENALI_MAP11_ADDR	(DENALI_MAP11 | 1U)
#define DENALI_MAP11_DATA	(DENALI_MAP11 | 2U)
#define DENALI_ERASE_CMD	0x01U

/* Denali registers (subset used here) */
#define D_DEVICE_RESET		0x000
#define D_TRANSFER_SPARE_REG	0x010
#define D_RB_PIN_ENABLED	0x060
#define D_ECC_ENABLE		0x0e0
#define D_GLOBAL_INT_ENABLE	0x0f0
#define D_PAGES_PER_BLOCK	0x150
#define D_DEVICE_WIDTH		0x160
#define D_DEVICE_MAIN_AREA_SIZE	0x170
#define D_DEVICE_SPARE_AREA_SIZE 0x180
#define D_TWO_ROW_ADDR_CYCLES	0x190
#define D_ECC_CORRECTION	0x1b0
#define D_SPARE_AREA_SKIP_BYTES	0x230
#define D_DEVICES_CONNECTED	0x250
#define D_FEATURES		0x3f0
#define D_INTR_STATUS(b)	(0x410 + (b) * 0x50)
#define D_CFG_DATA_BLOCK_SIZE	0x6b0
#define D_CFG_LAST_DATA_BLOCK_SIZE 0x6c0
#define D_CFG_NUM_DATA_BLOCKS	0x6d0

#define D_DMA_ENABLE		0x700
#define D_INTR__DMA_CMD_COMP	(1U << 2)
#define D_INTR__PROGRAM_FAIL	(1U << 4)
#define D_INTR__ERASE_FAIL	(1U << 5)
#define D_INTR__PROGRAM_COMP	(1U << 7)
#define D_INTR__ERASE_COMP	(1U << 8)
#define D_INTR__INT_ACT		(1U << 12)
#define D_FEATURES__INDEX_ADDR	(1U << 11)

static uint32_t g_dn_pages_per_blk = 64U;
static uint32_t g_dn_page_size = 2048U;
static uint32_t g_dn_oob_size = 64U;
static uint32_t g_dn_oob_skip = 2U;
static uint32_t g_dn_ecc_strength = 4U;
static uint32_t g_dn_ecc_step = 512U;
static uint32_t g_dn_ecc_bytes = 8U;
static uint32_t g_dn_row3;
static uint32_t g_dn_indexed = 1U;
static uint32_t g_dn_geom_saved[10];

static inline uint32_t dn_reg_r(uint32_t off) { return mmio_r32(DENALI_REG_BASE + off); }
static inline void dn_reg_w(uint32_t off, uint32_t v) { mmio_w32(DENALI_REG_BASE + off, v); }
static inline uint32_t dn_host_r(uint32_t addr)
{
	mmio_w32(DENALI_HOST_BASE + 0x00U, addr);
	return mmio_r32(DENALI_HOST_BASE + 0x10U);
}
static inline void dn_host_w(uint32_t addr, uint32_t val)
{
	mmio_w32(DENALI_HOST_BASE + 0x00U, addr);
	mmio_w32(DENALI_HOST_BASE + 0x10U, val);
}
static inline uint32_t dn_idx_r(uint32_t addr) { return mmio_r32(DENALI_REG_BASE + 0x10U + (addr & 0x10U)); }

static void dn_irq_clear(void)
{
	uint32_t st = dn_reg_r(D_INTR_STATUS(0));
	if (st)
		dn_reg_w(D_INTR_STATUS(0), st);
}

static uint32_t dn_wait_irq(uint32_t mask, uint32_t timeout_us)
{
	uint32_t acc = 0;
	while (timeout_us--) {
		uint32_t st = dn_reg_r(D_INTR_STATUS(0));
		if (st) {
			dn_reg_w(D_INTR_STATUS(0), st);
			acc |= st;
			if (acc & mask)
				return acc;
		}
		udelay(1);
	}
	return acc;
}

static void dn_cmd(uint8_t cmd)
{
	dn_host_w(DENALI_MAP11_CMD, cmd);
}
static void dn_addr(uint8_t a)
{
	dn_host_w(DENALI_MAP11_ADDR, a);
}
static void dn_read_data(uint8_t *buf, uint32_t len)
{
	uint32_t i;
	for (i = 0; i < len; i++)
		buf[i] = (uint8_t)dn_host_r(DENALI_MAP11_DATA);
}
static void dn_write_data(const uint8_t *buf, uint32_t len)
{
	uint32_t i;
	for (i = 0; i < len; i++)
		dn_host_w(DENALI_MAP11_DATA, buf[i]);
}

/* Standard NAND READ0 sequence (large page: 2 column cycles, 2/3 row cycles). */
static int dn_issue_read(uint32_t page, uint32_t col)
{
	dn_irq_clear();
	dn_cmd(0x00);
	dn_addr((uint8_t)(col & 0xff));
	dn_addr((uint8_t)((col >> 8) & 0xff));
	dn_addr((uint8_t)(page & 0xff));
	dn_addr((uint8_t)((page >> 8) & 0xff));
	if (g_dn_row3)
		dn_addr((uint8_t)((page >> 16) & 0xff));
	dn_cmd(0x30);
	if (!(dn_wait_irq(D_INTR__INT_ACT, 1000000U) & D_INTR__INT_ACT))
		return -1;
	return 0;
}

int nand_init(uint8_t id_out[4])
{
	uint32_t f = dn_reg_r(D_FEATURES);
	uint32_t i;

	g_dn_indexed = (f & D_FEATURES__INDEX_ADDR) ? 1U : 0U;
	g_dn_pages_per_blk = dn_reg_r(D_PAGES_PER_BLOCK) & 0xffffU;
	g_dn_page_size = dn_reg_r(D_DEVICE_MAIN_AREA_SIZE) & 0xffffU;
	g_dn_oob_size = dn_reg_r(D_DEVICE_SPARE_AREA_SIZE) & 0xffffU;
	g_dn_oob_skip = dn_reg_r(D_SPARE_AREA_SKIP_BYTES) & 0xffU;
	g_dn_ecc_strength = dn_reg_r(D_ECC_CORRECTION) & 0x1fU;
	g_dn_ecc_step = dn_reg_r(D_CFG_DATA_BLOCK_SIZE) & 0xffffU;
	g_dn_row3 = (dn_reg_r(D_TWO_ROW_ADDR_CYCLES) & 1U) ? 0U : 1U;

	if (!g_dn_pages_per_blk) g_dn_pages_per_blk = 64U;
	if (g_dn_page_size != 2048U) g_dn_page_size = 2048U;
	if (!g_dn_oob_size) g_dn_oob_size = 64U;
	if (!g_dn_oob_skip) g_dn_oob_skip = 2U;
	if (!g_dn_ecc_step) g_dn_ecc_step = 512U;
	if (g_dn_ecc_strength != 4U && g_dn_ecc_strength != 8U)
		g_dn_ecc_strength = 4U;
	/* BCH bytes = ceil(strength * fls(step*8) / 16) * 2 */
	{
		uint32_t bits = g_dn_ecc_step * 8U, fls = 0;
		while (bits) { fls++; bits >>= 1; }
		g_dn_ecc_bytes = ((g_dn_ecc_strength * fls + 15U) / 16U) * 2U;
	}
	/* Snapshot geometry words so writes can restore them without changing timing. */
	g_dn_geom_saved[0] = dn_reg_r(D_ECC_CORRECTION);
	g_dn_geom_saved[1] = dn_reg_r(D_PAGES_PER_BLOCK);
	g_dn_geom_saved[2] = dn_reg_r(D_DEVICE_WIDTH);
	g_dn_geom_saved[3] = dn_reg_r(D_TWO_ROW_ADDR_CYCLES);
	g_dn_geom_saved[4] = dn_reg_r(D_DEVICE_MAIN_AREA_SIZE);
	g_dn_geom_saved[5] = dn_reg_r(D_DEVICE_SPARE_AREA_SIZE);
	g_dn_geom_saved[6] = dn_reg_r(D_CFG_DATA_BLOCK_SIZE);
	g_dn_geom_saved[7] = dn_reg_r(D_CFG_LAST_DATA_BLOCK_SIZE);
	g_dn_geom_saved[8] = dn_reg_r(D_CFG_NUM_DATA_BLOCKS);
	g_dn_geom_saved[9] = 0;

	/* Match vendor driver: enable interrupt sources + global enable (we poll). */
	dn_reg_w(D_INTR_STATUS(0), 0xffffffffU);
	dn_reg_w(0x420, 0xffffffffU);
	dn_reg_w(D_GLOBAL_INT_ENABLE, 1U);

	for (i = 0; i < 4; i++)
		id_out[i] = 0;
	bprintf("[NAND] Denali page=%u oob=%u ppb=%u row3=%u ecc=%u/%u step=%u bytes=%u features=%08x\n",
	        g_dn_page_size, g_dn_oob_size, g_dn_pages_per_blk, g_dn_row3,
	        g_dn_ecc_strength, g_dn_ecc_step, g_dn_ecc_step, g_dn_ecc_bytes, f);
	/* Best-effort chip ID via READID command on MAP11. */
	{
		uint8_t id[4];
		dn_irq_clear();
		dn_cmd(0x90);
		dn_addr(0x00);
		dn_read_data(id, 4);
		for (i = 0; i < 4; i++) id_out[i] = id[i];
	}
	if (!g_dn_indexed)
		bprintf("[NAND] warning: INDEX_ADDR not set; host access assumes indexed\n");
	return 0;
}

int nand_block_is_bad(uint32_t block)
{
	uint8_t oob[4];
	uint32_t page = block * g_dn_pages_per_blk;

	if (block >= NAND_TOTAL_BLOCKS)
		return 1;
	/* Raw OOB read: ECC off, spare transfer. */
	dn_reg_w(D_ECC_ENABLE, 0);
	dn_reg_w(D_TRANSFER_SPARE_REG, 1);
	if (dn_issue_read(page, g_dn_page_size) != 0)
		return 1;
	dn_read_data(oob, 4);
	return (oob[0] != 0xff || oob[1] != 0xff) ? 1 : 0;
}

static void (*s_nand_pump)(void);
static uint32_t s_nand_pump_cnt;

void nand_set_pump(void (*fn)(void))
{
	s_nand_pump = fn;
}

static void nand_pump_maybe(void)
{
	if (s_nand_pump && ((++s_nand_pump_cnt & 15U) == 0U))
		s_nand_pump();
}

void nand_pump_service(void)
{
	if (s_nand_pump)
		s_nand_pump();
}

int nand_read_page(uint32_t block, uint32_t page, uint8_t *buf)
{
	uint32_t total = g_dn_page_size + g_dn_oob_size;
	nand_pump_maybe();
	static uint8_t raw[2200];
	uint32_t steps = g_dn_page_size / g_dn_ecc_step;
	uint32_t i, pos, len, out = 0;
	uint32_t page_idx = block * g_dn_pages_per_blk + page;

	if (block >= NAND_TOTAL_BLOCKS || page >= g_dn_pages_per_blk)
		return -1;
	dn_reg_w(D_ECC_ENABLE, 0);
	dn_reg_w(D_TRANSFER_SPARE_REG, 0);
	if (dn_issue_read(page_idx, 0) != 0)
		return -1;
	dn_read_data(raw, total);
	/* Interleaved layout [ecc_step data][ecc_bytes ECC] per step; strip ECC. */
	for (i = 0; i < steps; i++) {
		pos = i * (g_dn_ecc_step + g_dn_ecc_bytes);
		len = g_dn_ecc_step;
		if (pos >= g_dn_page_size)
			pos += g_dn_oob_skip;
		else if (pos + len > g_dn_page_size)
			len = g_dn_page_size - pos;
		if (out + len > g_dn_page_size)
			len = g_dn_page_size - out;
		bw_memcpy(buf + out, raw + pos, len);
		out += len;
		if (len < g_dn_ecc_step && out < g_dn_page_size) {
			len = g_dn_ecc_step - len;
			if (out + len > g_dn_page_size)
				len = g_dn_page_size - out;
			bw_memcpy(buf + out, raw + g_dn_page_size + g_dn_oob_skip, len);
			out += len;
		}
	}
	return (out == g_dn_page_size) ? 0 : -1;
}

static void dn_restore_geometry(void)
{
	uint32_t steps = g_dn_page_size / g_dn_ecc_step;

	/* Stock ZX279131 U-Boot leaves ECC_CORRECTION threshold and
	 * CFG_DATA_BLOCK_SIZE cleared at handoff; never write pages with
	 * those zeros.  Program the full Denali ECC geometry (same layout
	 * Linux's denali_select_target() uses) so the controller's BCH
	 * bytes are valid for a 4-bit/512 B, 2048+64 page. */
	dn_reg_w(D_ECC_CORRECTION, 0x00010000U | (g_dn_ecc_strength & 0x1fU));
	dn_reg_w(D_PAGES_PER_BLOCK, g_dn_pages_per_blk);
	dn_reg_w(D_DEVICE_WIDTH, g_dn_geom_saved[2]);
	dn_reg_w(D_TWO_ROW_ADDR_CYCLES, g_dn_geom_saved[3]);
	dn_reg_w(D_DEVICE_MAIN_AREA_SIZE, g_dn_page_size);
	dn_reg_w(D_DEVICE_SPARE_AREA_SIZE, g_dn_oob_size);
	dn_reg_w(D_CFG_DATA_BLOCK_SIZE, g_dn_ecc_step);
	dn_reg_w(D_CFG_LAST_DATA_BLOCK_SIZE, g_dn_ecc_step);
	dn_reg_w(D_CFG_NUM_DATA_BLOCKS, steps ? steps : 4U);
	dn_reg_w(D_SPARE_AREA_SKIP_BYTES, g_dn_oob_skip);
}

static int g_dn_pg_wait = -1; /* -1 unknown, 1 wait INT_ACT, 0 skip */
int g_nand_raw;   /* full-image restore: bypass per-partition whitelist */

void nand_restore_raw(int enable)
{
	g_nand_raw = enable ? 1 : 0;
}

static int is_writable_block(uint32_t block)
{
	if (g_nand_raw)
		return 1;
	/* SKD849 kernel-slot layout: loader slot (kernel0 front 2 MiB),
	 * kernel1, and the three UBI concat spans. wlan/param/others/awifi
	 * and the original u-boot stay read-only. */
	if (block >= 0x00200000U / NAND_BLOCK_SIZE &&
	    block <  0x00400000U / NAND_BLOCK_SIZE)
		return 1;			/* loader slot */
	if (block >= 0x02200000U / NAND_BLOCK_SIZE &&
	    block <  0x04200000U / NAND_BLOCK_SIZE)
		return 1;			/* kernel1 */
	if (block >= SKD849_UBI0_START_BLK &&
	    block <  SKD849_UBI0_START_BLK + SKD849_UBI0_NR_BLKS)
		return 1;			/* ubiconcat0 */
	if (block >= SKD849_UBI1A_START_BLK &&
	    block <  SKD849_UBI1A_START_BLK + SKD849_UBI1A_NR_BLKS)
		return 1;			/* ubiconcat1a */
	if (block >= SKD849_UBI1B_START_BLK &&
	    block <  SKD849_UBI1B_START_BLK + SKD849_UBI1B_NR_BLKS)
		return 1;			/* ubiconcat1b */
	return 0;
}

int nand_erase_block(uint32_t block)
{
	uint32_t page = block * g_dn_pages_per_blk;
	uint32_t st;
	nand_pump_maybe();

	if (block >= NAND_TOTAL_BLOCKS || nand_block_is_bad(block))
		return -1;
	if (!is_writable_block(block)) {
		bprintf("[NAND] REFUSE erase on protected blk=%u!\n", block);
		return -1;
	}
	dn_irq_clear();
	dn_host_w(DENALI_MAP10 | page, DENALI_ERASE_CMD);
	st = dn_wait_irq(D_INTR__ERASE_COMP | D_INTR__ERASE_FAIL, 3000000U);
	return (st & D_INTR__ERASE_COMP) ? 0 : -1;
}

int nand_write_page(uint32_t block, uint32_t page, const uint8_t *buf)
{
	uint32_t page_idx = block * g_dn_pages_per_blk + page;
	static uint8_t dma_buf[NAND_PAGE_SIZE] __attribute__((aligned(64)));
	uint32_t addr, st, st_pg = 0, mode = DENALI_MAP10;
	nand_pump_maybe();

	if (block >= NAND_TOTAL_BLOCKS || page >= g_dn_pages_per_blk)
		return -1;
	if (!is_writable_block(block)) {
		bprintf("[NAND] REFUSE write on protected blk=%u pg=%u!\n", block, page);
		return -1;
	}
	bw_memcpy(dma_buf, buf, NAND_PAGE_SIZE);
	dcache_clean_range(dma_buf, NAND_PAGE_SIZE);
	addr = (uint32_t)(uintptr_t)dma_buf;
	dn_restore_geometry();

	/* Page program sequence per U-Boot denali + Linux denali_exec_op:
	 *   SEQIN (0x80) + 2 column + 3 row address cycles,
	 *   DMA data transfer with ECC enabled (DMA_CMD_COMP = program done),
	 *   PAGEPROG (0x10) + R/B# wait. */
	dn_irq_clear();
	dn_cmd(0x80);
	dn_addr(0x00);
	dn_addr(0x00);
	dn_addr((uint8_t)(page_idx & 0xff));
	dn_addr((uint8_t)((page_idx >> 8) & 0xff));
	dn_addr((uint8_t)((page_idx >> 16) & 0xff));

	dn_reg_w(D_ECC_ENABLE, 1);
	dn_reg_w(D_TRANSFER_SPARE_REG, 0);
	dn_reg_w(D_DMA_ENABLE, 1);
	(void)dn_reg_r(D_DMA_ENABLE);
	dn_irq_clear();
	dn_host_w(mode | page_idx, 0x2000U | (1U << 8) | 1U);
	dn_host_w(mode | ((addr >> 16) << 8), 0x2200U);
	dn_host_w(mode | ((addr & 0xffffU) << 8), 0x2300U);
	dn_host_w(mode | 0x14000U, 0x2400U);
	st = dn_wait_irq(D_INTR__DMA_CMD_COMP | D_INTR__PROGRAM_FAIL, 3000000U);
	dn_reg_w(D_DMA_ENABLE, 0);
	dn_reg_w(D_ECC_ENABLE, 0);
	dn_reg_w(D_TRANSFER_SPARE_REG, 0);
	if (!(st & D_INTR__DMA_CMD_COMP) || (st & D_INTR__PROGRAM_FAIL)) {
		char m[128];
		bsnprintf(m, sizeof(m), "[NAND] wp DMA fail blk=%u pg=%u st=%08x\n",
		          block, page, (unsigned)st);
		bprintf("%s", m);
		web_log_add(m);
		return -1;
	}

	/* PAGEPROG (0x10). On the Denali DMA data phase DMA_CMD_COMP already
	 * signals page-program completion; adapt: if the first programmed page
	 * shows no fresh INT_ACT after PAGEPROG, don't wait for it on later
	 * pages (chip is already idle). */
	dn_irq_clear();
	dn_cmd(0x10);
	if (g_dn_pg_wait != 0) {
		uint32_t tmo = (g_dn_pg_wait < 0) ? 3000000U : 3000U;
		st_pg = dn_wait_irq(D_INTR__INT_ACT | D_INTR__PROGRAM_FAIL, tmo);
		if (g_dn_pg_wait < 0) {
			g_dn_pg_wait = (st_pg & D_INTR__INT_ACT) ? 1 : 0;
			char m[128];
			bsnprintf(m, sizeof(m), "[NAND] wp diag blk=%u pg=%u dma_st=%08x pg_st=%08x pg_wait=%d\n",
			          block, page, (unsigned)st, (unsigned)st_pg, g_dn_pg_wait);
			bprintf("%s", m);
			web_log_add(m);
		}
	}
	if (st_pg & D_INTR__PROGRAM_FAIL) {
		char m[128];
		bsnprintf(m, sizeof(m), "[NAND] wp PG fail blk=%u pg=%u st=%08x\n",
		          block, page, (unsigned)st_pg);
		bprintf("%s", m);
		web_log_add(m);
		return -1;
	}
	return 0;
}

/* SKD849 factory partition table (256 MiB, 128 KiB blocks).
 * Verified against the whole-flash dump: kernel0 at 0x200000 (ZTE slot),
 * kernel1 at 0x2200000, others 0x4200000, parameter tags 0x4800000
 * (paramtag at +0x3c006b), wlan 0x5800000, awifi 0xfc00000. */
static const struct mtd_info_entry g_mtd_table_skd849[] = {
	{ "boot",           0x0000000U, 0x0200000U },
	{ "loader",         0x0200000U, 0x0200000U },
	{ "kernel0",        0x0200000U, 0x2000000U },
	{ "kernel1",        0x2200000U, 0x2000000U },
	{ "others",         0x4200000U, 0x0600000U },
	{ "parameter tags", 0x4800000U, 0x0400000U },
	{ "usercfg",        0x4c00000U, 0x0800000U },
	{ "middleware",     0x5400000U, 0x0400000U },
	{ "wlan",           0x5800000U, 0x0400000U },
	{ "phoneapp",       0x5c00000U, 0x0200000U },
	{ "phoneapp1",      0x5e00000U, 0x0200000U },
	{ "osgi",           0x6000000U, 0x1e00000U },
	{ "osgi1",          0x7e00000U, 0x1e00000U },
	{ "plugin_data",    0x9c00000U, 0x6000000U },
	{ "awifi",          0xfc00000U, 0x0400000U },
};

const struct mtd_info_entry *get_mtd_table(uint32_t *count)
{
	if (count)
		*count = sizeof(g_mtd_table_skd849) / sizeof(g_mtd_table_skd849[0]);
	return g_mtd_table_skd849;
}

int hw_is_f7610m0(void) { return 0; }
int hw_is_hx5_fm1pro(void) { return 0; }
int hw_is_g7611v2(void) { return 0; }
int hw_is_g7715v5(void) { return 0; }
int hw_is_g7615_ct(void) { return 0; }
const char *hw_get_model_name(void) { return "SKD849"; }

int nand_read_mtd_range(uint32_t mtd_idx, uint32_t offset, uint8_t *out, uint32_t len)
{
	static uint8_t page_buf[NAND_PAGE_SIZE];
	uint32_t cnt = 0;
	const struct mtd_info_entry *tbl = get_mtd_table(&cnt);
	uint32_t start_blk, end_blk, cur_blk;
	uint32_t logical_off = 0, copied = 0;

	if (mtd_idx >= cnt || offset + len > tbl[mtd_idx].size)
		return -1;
	start_blk = tbl[mtd_idx].offset / NAND_BLOCK_SIZE;
	end_blk = (tbl[mtd_idx].offset + tbl[mtd_idx].size) / NAND_BLOCK_SIZE;
	for (cur_blk = start_blk; cur_blk < end_blk && copied < len; cur_blk++) {
		uint32_t pg;
		if (nand_block_is_bad(cur_blk))
			continue;
		if (logical_off + NAND_BLOCK_SIZE <= offset) {
			logical_off += NAND_BLOCK_SIZE;
			continue;
		}
		for (pg = 0; pg < NAND_PAGES_PER_BLK && copied < len; pg++) {
			uint32_t pg_off = logical_off + pg * NAND_PAGE_SIZE;
			uint32_t in_pg = 0, take;
			if (pg_off + NAND_PAGE_SIZE <= offset)
				continue;
			if (nand_read_page(cur_blk, pg, page_buf) != 0)
				return -1;
			if (offset > pg_off)
				in_pg = offset - pg_off;
			take = NAND_PAGE_SIZE - in_pg;
			if (take > len - copied)
				take = len - copied;
			bw_memcpy(out + copied, page_buf + in_pg, take);
			copied += take;
		}
		logical_off += NAND_BLOCK_SIZE;
	}
	return (copied == len) ? 0 : -1;
}
uint32_t crc32_ubi_raw(uint32_t init, const void *data, size_t len)
{
	const uint8_t *p = (const uint8_t *)data;
	uint32_t crc = init;
	size_t i;
	int b;

	for (i = 0; i < len; i++) {
		crc ^= p[i];
		for (b = 0; b < 8; b++)
			crc = (crc & 1U) ? ((crc >> 1) ^ 0xedb88320U) : (crc >> 1);
	}
	return crc;
}

uint32_t crc32_ieee(const void *data, size_t len)
{
	return crc32_ubi_raw(0xffffffffU, data, len) ^ 0xffffffffU;
}

static inline uint32_t sha1_rol32(uint32_t v, unsigned n)
{
	return (v << n) | (v >> (32U - n));
}

static void sha1_transform(uint32_t state[5], const uint8_t block[64])
{
	uint32_t w[80];
	uint32_t a, b, c, d, e;
	unsigned i;

	for (i = 0; i < 16U; i++)
		w[i] = be32_r(block + i * 4U);
	for (i = 16U; i < 80U; i++)
		w[i] = sha1_rol32(w[i - 3U] ^ w[i - 8U] ^ w[i - 14U] ^ w[i - 16U], 1U);

	a = state[0];
	b = state[1];
	c = state[2];
	d = state[3];
	e = state[4];

	for (i = 0; i < 80U; i++) {
		uint32_t f, k, tmp;
		if (i < 20U) {
			f = (b & c) | ((~b) & d);
			k = 0x5a827999U;
		} else if (i < 40U) {
			f = b ^ c ^ d;
			k = 0x6ed9eba1U;
		} else if (i < 60U) {
			f = (b & c) | (b & d) | (c & d);
			k = 0x8f1bbcdcU;
		} else {
			f = b ^ c ^ d;
			k = 0xca62c1d6U;
		}
		tmp = sha1_rol32(a, 5U) + f + e + k + w[i];
		e = d;
		d = c;
		c = sha1_rol32(b, 30U);
		b = a;
		a = tmp;
	}

	state[0] += a;
	state[1] += b;
	state[2] += c;
	state[3] += d;
	state[4] += e;
}

void sha1_sum(const void *data, size_t len, uint8_t out[20])
{
	const uint8_t *p = (const uint8_t *)data;
	uint32_t state[5] = {
		0x67452301U, 0xefcdab89U, 0x98badcfeU, 0x10325476U, 0xc3d2e1f0U
	};
	uint8_t blk[64];
	size_t rem = len;
	uint64_t bitlen = (uint64_t)len * 8ULL;
	unsigned i;

	while (rem >= 64U) {
		sha1_transform(state, p);
		p += 64U;
		rem -= 64U;
	}

	bw_memset(blk, 0, sizeof(blk));
	if (rem)
		bw_memcpy(blk, p, rem);
	blk[rem] = 0x80U;
	if (rem >= 56U) {
		sha1_transform(state, blk);
		bw_memset(blk, 0, sizeof(blk));
	}
	for (i = 0; i < 8U; i++)
		blk[56U + i] = (uint8_t)(bitlen >> (56U - i * 8U));
	sha1_transform(state, blk);

	for (i = 0; i < 5U; i++)
		be32_w(out + i * 4U, state[i]);
}
