// What main.c and ramtest.c share: a screen's lines, the log's checks, and the kernel export both use.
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
};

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

// Puts the RAM test's results on screen (ramtest.c). run counts from 1; on the first, the log names each register
// before it's read.
void ram_test(Screen *screen, uint32_t run);

// One GPU register, read as the kernel reads them (ramtest.c). With announce, the log names the register first: if the
// read traps and ends the title, the log's last line says which one.
uint32_t read_gpu_register(uint32_t offset, bool announce);

// Kernel 17559's copies of GPU registers 0x1C and 0x20, made at boot (0x80069DF0).
void HalGetMemoryInformation(uint32_t *config, uint32_t *summary);

#endif
