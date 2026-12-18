// temps.c: hwinfo360's temperatures page, to the right of the information page. It asks the SMC for its four
// sensors' readings and draws each as a bar of the font's block elements, from 0 degrees C at the axis to 100 at the
// top, with its value below. README.md, "Temperatures", says more.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "hwinfo.h"
#include "xsdk/log.h"
#include "xsdk/text.h"

// Sends the SMC a 16-byte message and, given somewhere for it, waits for its 16-byte reply (17559 0x80067F48;
// DashLaunch:xkelib/kernel/_kernelext.h).
void HalSendSMCMessage(const void *message, void *reply);

enum {
	// The sensor query. The reply starts with its command, then gives each sensor's reading as a little-endian
	// 16-bit count of 1/256 degrees, CPU, GPU, eDRAM and board (DashLaunch:xkelib/kernel/keSmc.h, smc_query_sensor;
	// DashLaunch:dll/tasks/tempbcast.c, sendTemp).
	SMC_QUERY_SENSORS = 0x07,
	SMC_MESSAGE_BYTES = 16,
	SMC_READINGS = 1,
	FIXED_ONE = 256,
	TENTHS = 10,
	// The chart runs to 100 degrees in 10 rows, each drawn in eighths by U+2581-U+2588, and has a label every 2.
	CHART_TOP = 100,
	CHART_ROWS = 10,
	EIGHTHS = 8,
	LABEL_ROWS = 2,
	// In cells: a label's 3 digits and a space; then the axis; then each sensor's room, with its bar in the middle.
	LABEL_CELLS = 4,
	SLOT_CELLS = 10,
	BAR_CELLS = 4,
	// The row of the font's 20 its horizontal lines are in, which is also the middle of its digits (U+2500, U+0030;
	// xsdk:src/text_font.h). A line drawn this far above a row's edge lies along it, just below.
	LINE_ROW = 9,
	// Box drawing and block elements take 3 bytes in UTF-8.
	GLYPH_BYTES = 3,
	GREEN_ARGB = 0xFF40C850,
	YELLOW_ARGB = 0xFFFFD23C,
	GRID_ARGB = 0xFF34465A,
};

// The sensors in the reply's order, and the value, in tenths of a degree as shown, over which each one's bar turns
// yellow (the user); 0 for never.
static const struct {
	const char *name;
	uint32_t warm_tenths;
} sensors[SENSORS] = {
	{ "CPU", 800 },
	{ "GPU", 750 },
	{ "eDRAM", 780 },
	{ "Board", 0 },
};

// A row of a bar by how many eighths of it are filled: none, U+2581 (a lower eighth) to U+2588 (a full block).
static const char *const blocks[EIGHTHS + 1] = { "", "\u2581", "\u2582", "\u2583", "\u2584", "\u2585", "\u2586",
	"\u2587", "\u2588" };

static uint32_t to_tenths(uint32_t raw)
{
	return (raw * TENTHS + FIXED_ONE / 2) / FIXED_ONE;
}

void read_temperatures(Temperatures *temperatures)
{
	_Alignas(16) uint8_t message[SMC_MESSAGE_BYTES] = { SMC_QUERY_SENSORS };
	// Zeros, so a stub that writes nothing back reads as no answer.
	_Alignas(16) uint8_t reply[SMC_MESSAGE_BYTES] = { 0 };
	HalSendSMCMessage(message, reply);
	const bool answered = reply[0] == SMC_QUERY_SENSORS;
	const bool first = temperatures->reads == 0;
	if (first)
		check("the SMC answered its sensor query", answered);
	for (uint32_t i = 0; i < SENSORS; i++) {
		const uint8_t *const reading = reply + SMC_READINGS + 2 * i;
		temperatures->raw[i] = (uint16_t)(reading[0] | reading[1] << 8);
	}
	temperatures->reads++;
	if (first || answered != temperatures->answered) {
		char text[LINE_BYTES] = "";
		for (uint32_t i = 0; i < SMC_MESSAGE_BYTES; i++)
			append(text, sizeof text, " %02X", (unsigned)reply[i]);
		xsdk_log_write("hwinfo360: SMC sensor reply, query %u:%s", (unsigned)temperatures->reads, text);
		if (answered) {
			text[0] = '\0';
			for (uint32_t i = 0; i < SENSORS; i++) {
				const uint32_t tenths = to_tenths(temperatures->raw[i]);
				append(text, sizeof text, "%s %s %u.%u C", i ? "," : "", sensors[i].name, (unsigned)(tenths / TENTHS),
					(unsigned)(tenths % TENTHS));
			}
			xsdk_log_write("hwinfo360: temperatures:%s", text);
		}
	}
	temperatures->answered = answered;
	temperatures->reply = reply[0];
}

// text holds count copies of glyph, as many as fit.
static void repeat(char *text, size_t bytes, const char *glyph, uint32_t count)
{
	text[0] = '\0';
	for (uint32_t i = 0; i < count; i++)
		append(text, bytes, "%s", glyph);
}

// Text at y with its middle at x.
static void draw_centred(int32_t x, int32_t y, uint32_t scale, uint32_t argb, const char *text)
{
	uint32_t width = 0;
	uint32_t height = 0;
	xsdk_text_measure(text, scale, &width, &height);
	xsdk_text_draw(x - (int32_t)(width / 2), y, scale, argb, text);
}

// The axis, its labels and the grid, then each sensor's bar, value and name, from the top label's top at (x, y).
static void draw_chart(const Temperatures *temperatures, int32_t x, int32_t y, uint32_t scale)
{
	const int32_t cell_width = (int32_t)(scale * XSDK_TEXT_CELL_WIDTH);
	const int32_t cell_height = (int32_t)(scale * XSDK_TEXT_CELL_HEIGHT);
	const int32_t line_offset = (int32_t)(LINE_ROW * scale);
	// The chart's top and bottom edges: 100 and 0 degrees.
	const int32_t top = y + line_offset;
	const int32_t bottom = top + CHART_ROWS * cell_height;
	const int32_t axis_x = x + LABEL_CELLS * cell_width;
	const int32_t bars_x = axis_x + cell_width;

	// A line along each labelled edge: the grid, faint, and at 0 the axis under the bars. The axis (U+2502) turns into
	// each as U+2510 at the top, U+2524 between and U+2534 at the bottom.
	char line[SENSORS * SLOT_CELLS * GLYPH_BYTES + 1];
	repeat(line, sizeof line, "\u2500", SENSORS * SLOT_CELLS);
	for (uint32_t row = 0; row <= CHART_ROWS; row += LABEL_ROWS) {
		const int32_t line_y = bottom - (int32_t)row * cell_height - line_offset;
		char label[8];
		(void)snprintf(label, sizeof label, "%3u", (unsigned)(row * CHART_TOP / CHART_ROWS));
		xsdk_text_draw(x, line_y, scale, GREY_ARGB, label);
		xsdk_text_draw(bars_x, line_y, scale, row ? GRID_ARGB : GREY_ARGB, line);
		xsdk_text_draw(axis_x, line_y, scale, GREY_ARGB,
			row == 0 ? "\u2534" : row == CHART_ROWS ? "\u2510" : "\u2524");
	}
	for (uint32_t row = 0; row < CHART_ROWS; row++)
		xsdk_text_draw(axis_x, top + (int32_t)row * cell_height, scale, GREY_ARGB, "\u2502");

	// The bars, over the grid and above the axis, from the bottom row up; one over CHART_TOP stops at the top.
	const int32_t values_y = bottom + (int32_t)scale + LINE_GAP_PIXELS;
	const int32_t names_y = values_y + cell_height + LINE_GAP_PIXELS;
	for (uint32_t i = 0; i < SENSORS; i++) {
		const uint32_t raw = temperatures->raw[i];
		const uint32_t tenths = to_tenths(raw);
		const bool warm = sensors[i].warm_tenths && tenths > sensors[i].warm_tenths;
		const uint32_t argb = warm ? YELLOW_ARGB : GREEN_ARGB;
		const uint32_t full = CHART_ROWS * EIGHTHS;
		uint32_t eighths = (raw * full + CHART_TOP * FIXED_ONE / 2) / (CHART_TOP * FIXED_ONE);
		if (eighths > full)
			eighths = full;
		const int32_t bar_x = bars_x + (int32_t)(i * SLOT_CELLS + (SLOT_CELLS - BAR_CELLS) / 2) * cell_width;
		char bar[BAR_CELLS * GLYPH_BYTES + 1];
		for (uint32_t row = 0; row * EIGHTHS < eighths; row++) {
			const uint32_t left = eighths - row * EIGHTHS;
			repeat(bar, sizeof bar, blocks[left < EIGHTHS ? left : EIGHTHS], BAR_CELLS);
			xsdk_text_draw(bar_x, bottom - (int32_t)(row + 1) * cell_height, scale, argb, bar);
		}
		const int32_t middle = bar_x + BAR_CELLS * cell_width / 2;
		char value[16];
		(void)snprintf(value, sizeof value, "%u.%u\u00B0C", (unsigned)(tenths / TENTHS), (unsigned)(tenths % TENTHS));
		draw_centred(middle, values_y, scale, WHITE_ARGB, value);
		draw_centred(middle, names_y, scale, GREY_ARGB, sensors[i].name);
	}
}

void draw_temperatures(const Temperatures *temperatures, uint32_t width, uint32_t height)
{
	const uint32_t title_scale = display_scale(TITLE_SCALE, width);
	const uint32_t scale = display_scale(BODY_SCALE, width);
	const int32_t margin = (int32_t)(width / MARGIN_FRACTION);
	int32_t y = (int32_t)(height / MARGIN_FRACTION);
	xsdk_text_draw(margin, y, title_scale, WHITE_ARGB, "Hwinfo360 - Temperatures");
	y += (int32_t)(title_scale * XSDK_TEXT_CELL_HEIGHT + LINE_GAP_PIXELS);
	if (temperatures->answered) {
		draw_chart(temperatures, margin, y, scale);
	} else {
		char line[LINE_BYTES];
		(void)snprintf(line, sizeof line, "SMC: no temperatures (reply 0x%02X)", (unsigned)temperatures->reply);
		xsdk_text_draw(margin, y, scale, BAD_ARGB, line);
	}
}
