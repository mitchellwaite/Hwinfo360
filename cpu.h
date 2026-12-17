// The PowerPC instructions hwinfo360 uses directly: the PVR, the time base, and flushing and timing loads.
#ifndef HWINFO_CPU_H
#define HWINFO_CPU_H

#include <stdint.h>

enum {
	// Xenon's cache line (xsdk:docs/HARDWARE.md, "Segments on 128-byte lines run").
	CACHE_LINE_BYTES = 128,
	// The CPU's 3192 MHz over 64 (xsdk:src/time.c; docs/HARDWARE.md, "The time base runs at 49.875 MHz").
	TIME_BASE_HZ = 49875000,
};

static inline uint32_t read_pvr(void)
{
	uint32_t pvr;
	// The kernel reads it the same way (17559 VdDetectSystemType, 0x8015EC2C).
	__asm__ volatile("mfpvr %0" : "=r"(pvr));
	return pvr;
}

// The time base's low word, enough for intervals of under a minute and a half.
static inline uint32_t time_base(void)
{
	uint32_t ticks;
	__asm__ volatile("mftb %0" : "=r"(ticks) : : "memory");
	return ticks;
}

// Writes the bytes' cache lines back to RAM and drops them from the caches, so the next load of them comes from RAM.
static inline void flush_from_cache(const void *data, uint32_t bytes)
{
	const uintptr_t start = (uintptr_t)data;
	for (uintptr_t line = start; line < start + bytes; line += CACHE_LINE_BYTES)
		__asm__ volatile("dcbf 0, %0" : : "r"(line) : "memory");
	__asm__ volatile("sync" : : : "memory");
}

// Waits until value has been loaded: a trap that never fires needs it, and isync holds what follows until the trap
// has run (Linux's PowerPC readl, arch/powerpc/include/asm/io.h).
static inline void wait_for_load(uint32_t value)
{
	__asm__ volatile("twi 0, %0, 0\n\tisync" : : "r"(value) : "memory");
}

// Time base ticks from asking for the word to having it.
static inline uint32_t load_ticks(const uint32_t *word)
{
	const uint32_t start = time_base();
	const uint32_t value = *(const volatile uint32_t *)word;
	wait_for_load(value);
	return time_base() - start;
}

#endif
