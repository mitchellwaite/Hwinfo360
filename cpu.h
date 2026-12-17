// The PowerPC instructions hwinfo360 uses directly: the PVR, the time base, cache flushes, timed loads, and reads of
// little-endian device registers.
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

// The time base's low word, enough for intervals of under a minute and a half. isync holds the read until everything
// before it has run.
static inline uint32_t time_base(void)
{
	uint32_t ticks;
	__asm__ volatile("isync\n\tmftb %0" : "=r"(ticks) : : "memory");
	return ticks;
}

// Waits until the caches' writes and flushes so far are done.
static inline void memory_sync(void)
{
	__asm__ volatile("sync" : : : "memory");
}

// Starts writing the address's cache line back to RAM if it's dirty, and drops it from the caches.
static inline void drop_line(const void *address)
{
	__asm__ volatile("dcbf 0, %0" : : "r"(address) : "memory");
}

// Writes the line back and drops it, and waits until that's done: the next load of it comes from RAM.
static inline void flush_line(const void *address)
{
	drop_line(address);
	memory_sync();
}

// The same for every line of the bytes.
static inline void flush_lines(const void *data, uint32_t bytes)
{
	const uintptr_t start = (uintptr_t)data;
	for (uintptr_t line = start; line < start + bytes; line += CACHE_LINE_BYTES)
		drop_line((const void *)line);
	memory_sync();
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

// A little-endian register, loaded byte-reversed as the kernel loads the GPU's (17559
// HalpCaptureMemoryInitializeState, lwbrx at 0x80069D20).
static inline uint32_t read_register(uintptr_t address)
{
	uint32_t value;
	__asm__ volatile("lwbrx %0, 0, %1" : "=r"(value) : "r"(address) : "memory");
	return value;
}

#endif
