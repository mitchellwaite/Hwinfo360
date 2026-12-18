// What main.c, ramtest.c and temps.c share: a screen's lines and layout, the log's checks, the kernel export main.c
// and ramtest.c use, and the temperatures page.
#ifndef HWINFO_H
#define HWINFO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
	TITLE_SCALE = 3,
	BODY_SCALE = 2,
	SMALL_SCALE = 1,
	LINES = 24,
	LINE_BYTES = 128,
	WHITE_ARGB = 0xFFFFFFFF,
	GREY_ARGB = 0xFFA8B0B8,
	BAD_ARGB = 0xFFFF7070,
	// The width the scales above are for; a narrower display takes them smaller.
	FULL_WIDTH = 1280,
	LINE_GAP_PIXELS = 8,
	// The margins are a twentieth of the display's width and height.
	MARGIN_FRACTION = 20,
	// The controls along a page's bottom, and the RAM test's line that says how to run it.
	CONTROLS_SCALE = BODY_SCALE,
	// The SMC's temperature sensors: CPU, GPU, eDRAM and board.
	SENSORS = 4,
};

// A scale given for FULL_WIDTH at the display's width, at least 1.
static inline uint32_t display_scale(uint32_t scale, uint32_t width)
{
	const uint32_t scaled = scale * width / FULL_WIDTH;
	return scaled ? scaled : 1;
}

// A screen's lines, each with its text scale and colour.
typedef struct {
	char text[LINES][LINE_BYTES];
	uint32_t scale[LINES];
	uint32_t argb[LINES];
	uint32_t count;
} Screen;

extern uint32_t passed_count;
extern uint32_t failed_count;

// Writes a PASS or FAIL line to the log, and counts it.
void check(const char *name, bool passed);
// Queues a line for the screen, and writes it to the log as well.
void add_line(Screen *screen, uint32_t scale, uint32_t argb, const char *format, ...)
	__attribute__((format(printf, 4, 5)));
// Adds to the end of text, which holds bytes; what doesn't fit is cut off.
void append(char *text, size_t bytes, const char *format, ...) __attribute__((format(printf, 3, 4)));

// The RAM test page's lines (ramtest.c): before the first run, its title and the line that says how to run it...
void ram_test_ready(Screen *screen);
// ...while a run goes on, which run it is...
void ram_test_running(Screen *screen, uint32_t run);
// ...and after it, the run's results, which this puts on screen, and the line again. run counts from 1; on the first,
// the log names each register before it's read.
void ram_test(Screen *screen, uint32_t run);

// One GPU register, read as the kernel reads them (ramtest.c). With announce, the log names the register first: if the
// read traps and ends the title, the log's last line says which one.
uint32_t read_gpu_register(uint32_t offset, bool announce);

// Kernel 17559's copies of GPU registers 0x1C and 0x20, made at boot (0x80069DF0).
void HalGetMemoryInformation(uint32_t *config, uint32_t *summary);

// The SMC's last answer to the sensor query (temps.c).
typedef struct {
	uint32_t reads;
	// Whether the reply repeated the query's command, and the byte it started with.
	bool answered;
	uint8_t reply;
	// Each sensor's reading in 1/256 degrees C, in the order of SENSORS.
	uint16_t raw[SENSORS];
} Temperatures;

// Asks the SMC for the temperatures. The first time, it makes a check that the SMC answered; the log has the reply
// then, and each time the SMC stops or starts answering.
void read_temperatures(Temperatures *temperatures);
// Queues the temperatures page: its title, and each sensor's bar from 0 to 100 degrees C with its value and name below,
// or a red line in their place when the SMC didn't answer. The names end above the controls main.c draws along the
// bottom.
void draw_temperatures(const Temperatures *temperatures, uint32_t width, uint32_t height);

#endif
