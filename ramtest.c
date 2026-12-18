// ramtest.c: hwinfo360's RAM test page, to the left of the information page. Each run logs the memory controller's
// and the clocks' settings, read from the GPU's registers as the boot left them, and times RAM with the time base on
// screen: blocks written and read back, single loads, chained line fills, and loads that follow one at another
// distance. README.md, "The RAM test", says more.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "cpu.h"
#include "hwinfo.h"
#include "xsdk/kernel.h"
#include "xsdk/log.h"

#define COUNT(array) (sizeof(array) / sizeof((array)[0]))

enum {
	// Where titles see the GPU's registers (xsdk:src/gpu_private.h), and where the kernel reads them (17559
	// HalpCaptureMemoryInitializeState, 0x80069D04). hwinit has them at 0xE4000000, the base it gives the GPU
	// (CB_B 16128's hwinit script, @0014).
	GPU_REGISTERS = 0x7FC80000,
	REGISTER_CONFIG = 0x1C,
	REGISTER_SUMMARY = 0x20,
	REGISTER_ERROR = 0x24,
	REGISTER_CLOCKS = 0x2C,
	// The memory controller's channels: hwinit writes each setting to both, the second 0x100 above the first.
	CHANNEL_REGISTERS = 0x2000,
	CHANNEL_STRIDE = 0x100,
	CHANNELS = 2,
	// The settings in 0x2C that hwinit picks two PLLs' values by (@00AA: bits 4-6; @02E6: bits 0-3).
	CLOCKS_FIRST_SHIFT = 4,
	CLOCKS_FIRST_MASK = 0x7,
	CLOCKS_SECOND_MASK = 0xF,
};

// hwinit's copies of what it set (CB_B 16128): 0x10 and 0x14 the mode registers it last sent (@03A5, @03A9), 0x1C
// and 0x20 what HalGetMemoryInformation returns, 0x24 its error code, 0 for none (@08E9), and 0x2C the clock settings
// the SMC gave it (@005D). The kernel copies all of these at boot.
static const uint16_t boot_registers[] = { 0x10, 0x14, 0x18, 0x1C, 0x20, 0x24, 0x28, 0x2C };
// The rest of what the kernel copies as the memory's initial state (0x80069D00).
static const uint16_t kernel_registers[] = { 0x1600, 0x1604, 0x1608, 0x160C, 0x1610, 0x1614, 0x1618, 0x161C };

// The PLLs hwinit sets, each through a control register and a divider register (its routine at @0D05).
typedef struct {
	uint16_t control;
	uint16_t divider;
} Pll;

static const Pll plls[] = { { 0x248, 0x210 }, { 0x28C, 0x284 }, { 0x218, 0x244 } };
// Other registers hwinit sets memory up with (0x1A4 @0019, 0x208 @02D7, 0x288 @1019, 0x2A4 @0250, 0x2800 @00A7).
static const uint16_t control_registers[] = { 0x1A4, 0x208, 0x288, 0x2A4, 0x2800, 0x2804 };
// Each channel's settings hwinit gives fixed values (@0381-@039B)...
static const uint8_t channel_settings[] = { 0x04, 0x08, 0x0C, 0x10, 0x14, 0x18, 0x1C, 0x20, 0x24, 0x28, 0x6C, 0x94,
	0xC8 };
// ...and those it works out by training. Its command (0x00), mode register (0x2C) and data (0x30, 0x34) registers
// aren't read.
static const uint8_t channel_trained[] = { 0x80, 0x84, 0x88, 0x8C, 0x90, 0x9C, 0xA0, 0xA4, 0xC0, 0xC4 };

enum {
	// Room for the log's longest line, a channel's 23 registers.
	REGISTER_LINE_BYTES = 320,
};

static bool announce_reads;

__attribute__((noinline)) uint32_t read_gpu_register(uint32_t offset, bool announce)
{
	if (announce)
		xsdk_log_write("hwinfo360: reading GPU register 0x%04X", (unsigned)offset);
	return read_register(GPU_REGISTERS + offset);
}

static uint32_t channel_register(uint32_t channel, uint32_t offset)
{
	return read_gpu_register(CHANNEL_REGISTERS + channel * CHANNEL_STRIDE + offset, announce_reads);
}

// Reads the memory controller's and clocks' registers, and writes them to the log.
static void log_registers(bool announce)
{
	announce_reads = announce;
	uint32_t boot[COUNT(boot_registers)];
	for (size_t i = 0; i < COUNT(boot_registers); i++)
		boot[i] = read_gpu_register(boot_registers[i], announce);
	uint32_t kernel[COUNT(kernel_registers)];
	for (size_t i = 0; i < COUNT(kernel_registers); i++)
		kernel[i] = read_gpu_register(kernel_registers[i], announce);
	uint32_t pll[COUNT(plls)][2];
	for (size_t i = 0; i < COUNT(plls); i++) {
		pll[i][0] = read_gpu_register(plls[i].control, announce);
		pll[i][1] = read_gpu_register(plls[i].divider, announce);
	}
	uint32_t control[COUNT(control_registers)];
	for (size_t i = 0; i < COUNT(control_registers); i++)
		control[i] = read_gpu_register(control_registers[i], announce);
	uint32_t settings[CHANNELS][COUNT(channel_settings)];
	uint32_t trained[CHANNELS][COUNT(channel_trained)];
	for (uint32_t channel = 0; channel < CHANNELS; channel++) {
		for (size_t i = 0; i < COUNT(channel_settings); i++)
			settings[channel][i] = channel_register(channel, channel_settings[i]);
		for (size_t i = 0; i < COUNT(channel_trained); i++)
			trained[channel][i] = channel_register(channel, channel_trained[i]);
	}
	announce_reads = false;

	uint32_t config = 0;
	uint32_t summary = 0;
	HalGetMemoryInformation(&config, &summary);
	xsdk_log_write("hwinfo360: memory controller and clocks, from the GPU's registers (HalGetMemoryInformation "
				   "gives %08X %08X):",
		(unsigned)config, (unsigned)summary);
	uint32_t clocks = 0;
	uint32_t error = 0;
	uint32_t config_read = 0;
	uint32_t summary_read = 0;
	char text[REGISTER_LINE_BYTES] = "";
	for (size_t i = 0; i < COUNT(boot_registers); i++) {
		append(text, sizeof text, " %02X %08X", (unsigned)boot_registers[i], (unsigned)boot[i]);
		clocks = boot_registers[i] == REGISTER_CLOCKS ? boot[i] : clocks;
		error = boot_registers[i] == REGISTER_ERROR ? boot[i] : error;
		config_read = boot_registers[i] == REGISTER_CONFIG ? boot[i] : config_read;
		summary_read = boot_registers[i] == REGISTER_SUMMARY ? boot[i] : summary_read;
	}
	xsdk_log_write("hwinfo360:   hwinit's:%s", text);
	check("direct reads of GPU registers 0x1C and 0x20 give what HalGetMemoryInformation does",
		config_read == config && summary_read == summary);
	char error_text[32] = "no error";
	if (error)
		(void)snprintf(error_text, sizeof error_text, "error 0x%08X", (unsigned)error);
	xsdk_log_write("hwinfo360:   0x2C: PLL %X setting %u, PLL %X setting %u, as the SMC gave them; 0x24: hwinit %s",
		(unsigned)plls[0].control, (unsigned)(clocks >> CLOCKS_FIRST_SHIFT & CLOCKS_FIRST_MASK),
		(unsigned)plls[1].control, (unsigned)(clocks & CLOCKS_SECOND_MASK), error_text);

	text[0] = '\0';
	for (size_t i = 0; i < COUNT(kernel_registers); i++)
		append(text, sizeof text, " %08X", (unsigned)kernel[i]);
	xsdk_log_write("hwinfo360:   %04X-%04X:%s", (unsigned)kernel_registers[0],
		(unsigned)kernel_registers[COUNT(kernel_registers) - 1], text);

	text[0] = '\0';
	for (size_t i = 0; i < COUNT(plls); i++)
		append(text, sizeof text, "%s %X/%X %08X/%08X", i ? "," : "", (unsigned)plls[i].control,
			(unsigned)plls[i].divider, (unsigned)pll[i][0], (unsigned)pll[i][1]);
	xsdk_log_write("hwinfo360:   PLLs, control/divider:%s", text);

	text[0] = '\0';
	for (size_t i = 0; i < COUNT(control_registers); i++)
		append(text, sizeof text, " %X %08X", (unsigned)control_registers[i], (unsigned)control[i]);
	xsdk_log_write("hwinfo360:   others:%s", text);

	for (uint32_t channel = 0; channel < CHANNELS; channel++) {
		text[0] = '\0';
		for (size_t i = 0; i < COUNT(channel_settings); i++)
			append(text, sizeof text, " %02X %08X", (unsigned)channel_settings[i], (unsigned)settings[channel][i]);
		append(text, sizeof text, "; trained:");
		for (size_t i = 0; i < COUNT(channel_trained); i++)
			append(text, sizeof text, " %02X %08X", (unsigned)channel_trained[i], (unsigned)trained[channel][i]);
		xsdk_log_write("hwinfo360:   channel %u, %X:%s", (unsigned)channel,
			(unsigned)(CHANNEL_REGISTERS + channel * CHANNEL_STRIDE), text);
	}
}

enum {
	// Runs of each block test, and samples of each single load.
	BLOCK_RUNS = 15,
	LOAD_SAMPLES = 64,
	NANOSECONDS_PER_SECOND = 1000000000,
	NANOSECONDS_PER_MICROSECOND = 1000,
	// Times under this show in nanoseconds, longer ones in microseconds.
	NANOSECONDS_SHOWN_MAX = 10000,
	// MB/s from bytes and nanoseconds.
	RATE_SCALE = 1000,
	// The block the chains and the distance test use, physically contiguous in 64 KB pages.
	BIG_BYTES = 4 << 20,
	BIG_PAGE_BYTES = 64 << 10,
	CHAIN_LINES = 512,
	// The near chain takes every line of the big block's first 64 KB; the far one, a line in each 8 KB of it.
	NEAR_BYTES = CHAIN_LINES * CACHE_LINE_BYTES,
	FAR_SPACING = BIG_BYTES / CHAIN_LINES,
	// The distance test's first loads are from this many lines at the block's start, each one ROW_REPEATS times.
	ROW_BASES = 8,
	ROW_REPEATS = 8,
	ROW_SAMPLES = ROW_BASES * ROW_REPEATS,
};

typedef struct {
	const char *name;
	uint32_t bytes;
	uint32_t protect;
} Block;

static const Block blocks[] = {
	{ "4KB", 4096, PAGE_READWRITE },
	// MEM_LARGE_PAGES asks MmAllocatePhysicalMemoryEx for 64 KB pages (xsdk:include/xsdk/kernel.h).
	{ "64KB", 65536, PAGE_READWRITE | MEM_LARGE_PAGES },
};

// How far the distance test's second load is from its first, in bytes: up to half the big block.
static const uint32_t row_distances[] = { 128, 256, 512, 1 << 10, 2 << 10, 4 << 10, 8 << 10, 16 << 10, 32 << 10,
	64 << 10, 128 << 10, 256 << 10, 512 << 10, 1 << 20, 2 << 20 };

typedef struct {
	bool allocated;
	uint32_t physical;
	uint32_t write_ns;
	uint32_t read_ns;
	uint32_t first_ns;
	uint32_t last_ns;
	uint32_t write_back_ns;
	uint32_t wrong_words;
	uint32_t wrong_runs;
} BlockTimes;

typedef struct {
	bool allocated;
	uint32_t physical;
	uint32_t near_ns;
	uint32_t far_ns;
	uint32_t wrong_runs;
	uint32_t row_ns[COUNT(row_distances)];
} BigTimes;

static uint32_t chain_offsets[CHAIN_LINES];
static uint32_t chain_order[CHAIN_LINES];

static void sort(uint32_t *values, uint32_t count)
{
	for (uint32_t i = 1; i < count; i++)
		for (uint32_t j = i; j > 0 && values[j - 1] > values[j]; j--) {
			const uint32_t value = values[j];
			values[j] = values[j - 1];
			values[j - 1] = value;
		}
}

static uint32_t ticks_to_ns(uint32_t ticks)
{
	return (uint32_t)((uint64_t)ticks * NANOSECONDS_PER_SECOND / TIME_BASE_HZ);
}

// The middle value, for the block tests, whose times run to thousands of ticks.
static uint32_t median_ns(uint32_t *ticks, uint32_t count)
{
	sort(ticks, count);
	return ticks_to_ns(ticks[count / 2]);
}

// The mean of the middle half, for single loads of a few ticks: an interrupt in a few samples doesn't move it, and
// since a load starts anywhere within a tick, it's finer than one tick.
static uint32_t typical_ns(uint32_t *ticks, uint32_t count)
{
	sort(ticks, count);
	const uint32_t first = count / 4;
	const uint32_t end = count - count / 4;
	uint64_t sum = 0;
	for (uint32_t i = first; i < end; i++)
		sum += ticks[i];
	const uint64_t milliticks = sum * 1000 / (end - first);
	return (uint32_t)(milliticks * (NANOSECONDS_PER_SECOND / 1000) / TIME_BASE_HZ);
}

// "160ns", or "98.4us" from NANOSECONDS_SHOWN_MAX up.
static void describe_time(char *text, size_t bytes, uint32_t ns)
{
	if (ns < NANOSECONDS_SHOWN_MAX)
		(void)snprintf(text, bytes, "%uns", (unsigned)ns);
	else
		(void)snprintf(text, bytes, "%u.%uus", (unsigned)(ns / NANOSECONDS_PER_MICROSECOND),
			(unsigned)(ns % NANOSECONDS_PER_MICROSECOND / 100));
}

// "128B", "8KB" or "2MB".
static void describe_bytes(char *text, size_t bytes, uint32_t count)
{
	if (count >= 1 << 20)
		(void)snprintf(text, bytes, "%uMB", (unsigned)(count >> 20));
	else if (count >= 1 << 10)
		(void)snprintf(text, bytes, "%uKB", (unsigned)(count >> 10));
	else
		(void)snprintf(text, bytes, "%uB", (unsigned)count);
}

static uint32_t rate_mb(uint32_t bytes, uint32_t ns)
{
	return ns ? (uint32_t)((uint64_t)bytes * RATE_SCALE / ns) : 0;
}

// A different word at each address and in each run, so that a stuck or swapped address line, or a write that didn't
// reach RAM, reads back wrong. Within a run no two words are the same: xor and multiplying by an odd number each map
// different words to different words.
static uint32_t pattern(uint32_t index, uint32_t run)
{
	return (index ^ run * 0x632BE5ABu) * 0x9E3779B9u ^ 0xA5A5A5A5u;
}

// Ticks to read every word, waiting for the last. The words are summed into *sum so that every load has to happen.
static uint32_t read_all_ticks(const uint32_t *words, uint32_t count, uint32_t *sum)
{
	const uint32_t start = time_base();
	uint32_t sums[4] = { 0 };
	for (uint32_t i = 0; i < count; i += 4) {
		sums[0] += words[i];
		sums[1] += words[i + 1];
		sums[2] += words[i + 2];
		sums[3] += words[i + 3];
	}
	*sum = sums[0] + sums[1] + sums[2] + sums[3];
	wait_for_load(*sum);
	return time_base() - start;
}

// Ticks for a load of the word, its line just flushed out to RAM.
static uint32_t flushed_load_ticks(const uint32_t *word)
{
	flush_line(word);
	return load_ticks(word);
}

// Ticks to write the word's line back to RAM once it's dirty. The word is stored with the value it holds, so the data
// stays as written.
static uint32_t write_back_ticks(uint32_t *word)
{
	volatile uint32_t *const target = word;
	*target = *target;
	memory_sync();
	const uint32_t start = time_base();
	flush_line(word);
	return time_base() - start;
}

// Writes and reads one of blocks BLOCK_RUNS times, then times single loads from it.
static void time_block(const Block *block, uint32_t *words, BlockTimes *times)
{
	const uint32_t count = block->bytes / sizeof *words;
	uint32_t writes[BLOCK_RUNS];
	uint32_t reads[BLOCK_RUNS];
	for (uint32_t run = 0; run < BLOCK_RUNS; run++) {
		flush_lines(words, block->bytes);
		// The stores miss the caches, so this takes in reading each line in for them as well as writing it out.
		const uint32_t start = time_base();
		for (uint32_t i = 0; i < count; i++)
			words[i] = pattern(i, run);
		flush_lines(words, block->bytes);
		writes[run] = time_base() - start;
		uint32_t expected = 0;
		for (uint32_t i = 0; i < count; i++)
			expected += pattern(i, run);
		uint32_t sum = 0;
		reads[run] = read_all_ticks(words, count, &sum);
		times->wrong_runs += sum != expected;
	}
	// The last read brought every line in from RAM, so this compares what RAM gave back.
	for (uint32_t i = 0; i < count; i++)
		times->wrong_words += words[i] != pattern(i, BLOCK_RUNS - 1);
	times->write_ns = median_ns(writes, BLOCK_RUNS);
	times->read_ns = median_ns(reads, BLOCK_RUNS);
	uint32_t samples[LOAD_SAMPLES];
	for (uint32_t i = 0; i < LOAD_SAMPLES; i++)
		samples[i] = flushed_load_ticks(&words[0]);
	times->first_ns = typical_ns(samples, LOAD_SAMPLES);
	for (uint32_t i = 0; i < LOAD_SAMPLES; i++)
		samples[i] = flushed_load_ticks(&words[CACHE_LINE_BYTES / sizeof *words - 1]);
	times->last_ns = typical_ns(samples, LOAD_SAMPLES);
	for (uint32_t i = 0; i < LOAD_SAMPLES; i++)
		samples[i] = write_back_ticks(&words[0]);
	times->write_back_ns = typical_ns(samples, LOAD_SAMPLES);
}

static uint32_t next_random(uint32_t *state)
{
	// Marsaglia's xorshift32.
	uint32_t value = *state;
	value ^= value << 13;
	value ^= value >> 17;
	value ^= value << 5;
	*state = value;
	return value;
}

// Links the lines at chain_offsets into one loop in a random order, each line's first word holding the next one's
// offset; returns where the loop starts.
static uint32_t link_chain(uint8_t *big, uint32_t *random)
{
	for (uint32_t i = 0; i < CHAIN_LINES; i++)
		chain_order[i] = i;
	for (uint32_t i = CHAIN_LINES - 1; i > 0; i--) {
		const uint32_t j = next_random(random) % (i + 1);
		const uint32_t order = chain_order[i];
		chain_order[i] = chain_order[j];
		chain_order[j] = order;
	}
	for (uint32_t k = 0; k < CHAIN_LINES; k++)
		*(uint32_t *)(big + chain_offsets[chain_order[k]]) = chain_offsets[chain_order[(k + 1) % CHAIN_LINES]];
	return chain_offsets[chain_order[0]];
}

// Ticks to follow the chain once round from start. Each load's address is the one before's value, so the line fills
// happen one after another. A value read back wrong is kept inside the block, on a line; *end is where the chain
// ended, start if every link read back right.
static uint32_t chase_ticks(const uint8_t *big, uint32_t start, uint32_t *end)
{
	uint32_t offset = start;
	const uint32_t begin = time_base();
	for (uint32_t i = 0; i < CHAIN_LINES; i++)
		offset = *(const volatile uint32_t *)(big + offset) & (BIG_BYTES - CACHE_LINE_BYTES);
	wait_for_load(offset);
	const uint32_t ticks = time_base() - begin;
	*end = offset;
	return ticks;
}

// The typical time of a line fill along the chain from start, its lines flushed out before each of BLOCK_RUNS runs.
static uint32_t time_chain(const uint8_t *big, uint32_t start, uint32_t *wrong_runs)
{
	uint32_t ticks[BLOCK_RUNS];
	for (uint32_t run = 0; run < BLOCK_RUNS; run++) {
		for (uint32_t i = 0; i < CHAIN_LINES; i++)
			drop_line(big + chain_offsets[i]);
		memory_sync();
		uint32_t end = 0;
		ticks[run] = chase_ticks(big, start, &end);
		*wrong_runs += end != start;
	}
	return (median_ns(ticks, BLOCK_RUNS) + CHAIN_LINES / 2) / CHAIN_LINES;
}

// Ticks for a load from second just after one from first has arrived, both flushed out to RAM before.
static uint32_t second_load_ticks(const uint32_t *first, const uint32_t *second)
{
	drop_line(first);
	drop_line(second);
	memory_sync();
	wait_for_load(*(const volatile uint32_t *)first);
	return load_ticks(second);
}

static void time_big(uint8_t *big, uint32_t run, BigTimes *times)
{
	uint32_t random = 0x9E3779B9u * run | 1;
	for (uint32_t i = 0; i < CHAIN_LINES; i++)
		chain_offsets[i] = i * CACHE_LINE_BYTES;
	uint32_t start = link_chain(big, &random);
	times->near_ns = time_chain(big, start, &times->wrong_runs);
	for (uint32_t i = 0; i < CHAIN_LINES; i++)
		chain_offsets[i] = i * FAR_SPACING + next_random(&random) % (FAR_SPACING / CACHE_LINE_BYTES) * CACHE_LINE_BYTES;
	start = link_chain(big, &random);
	times->far_ns = time_chain(big, start, &times->wrong_runs);
	flush_lines(big, BIG_BYTES);
	for (size_t d = 0; d < COUNT(row_distances); d++) {
		uint32_t samples[ROW_SAMPLES];
		for (uint32_t i = 0; i < ROW_SAMPLES; i++) {
			const uint8_t *const first = big + i % ROW_BASES * CACHE_LINE_BYTES;
			samples[i] = second_load_ticks((const uint32_t *)first, (const uint32_t *)(first + row_distances[d]));
		}
		times->row_ns[d] = typical_ns(samples, ROW_SAMPLES);
	}
}

// A line for each test that read back wrong; none when all read back right.
static void describe_wrong(Screen *screen, const BlockTimes *block_times, const BigTimes *big_times)
{
	for (size_t i = 0; i < COUNT(blocks); i++) {
		const BlockTimes *const times = &block_times[i];
		if (times->wrong_words)
			add_line(screen, BODY_SCALE, BAD_ARGB, "%s read back wrong: %u word%s", blocks[i].name,
				(unsigned)times->wrong_words, times->wrong_words == 1 ? "" : "s");
		else if (times->wrong_runs)
			add_line(screen, BODY_SCALE, BAD_ARGB, "%s read back wrong in %u run%s", blocks[i].name,
				(unsigned)times->wrong_runs, times->wrong_runs == 1 ? "" : "s");
	}
	if (big_times->wrong_runs)
		add_line(screen, BODY_SCALE, BAD_ARGB, "Chains read back wrong in %u run%s", (unsigned)big_times->wrong_runs,
			big_times->wrong_runs == 1 ? "" : "s");
}

static void describe_timings(Screen *screen, uint32_t run)
{
	uint32_t cached[LOAD_SAMPLES];
	static uint32_t word;
	wait_for_load(*(volatile uint32_t *)&word);
	for (uint32_t i = 0; i < LOAD_SAMPLES; i++)
		cached[i] = load_ticks(&word);
	char time[16];
	describe_time(time, sizeof time, typical_ns(cached, LOAD_SAMPLES));
	add_line(screen, SMALL_SCALE, GREY_ARGB, "Run %u; time base 49.875 MHz, a cached load times as %s", (unsigned)run,
		time);

	BlockTimes block_times[COUNT(blocks)] = { 0 };
	for (size_t i = 0; i < COUNT(blocks); i++) {
		const Block *const block = &blocks[i];
		BlockTimes *const times = &block_times[i];
		char name[64];
		(void)snprintf(name, sizeof name, "the RAM test's %s read back what it wrote, every run", block->name);
		uint32_t *const words =
			MmAllocatePhysicalMemoryEx(0, block->bytes, block->protect, 0, UINT32_MAX, block->bytes);
		if (!words) {
			xsdk_log_write("hwinfo360: MmAllocatePhysicalMemoryEx(%u bytes) failed", (unsigned)block->bytes);
			add_line(screen, BODY_SCALE, BAD_ARGB, "%-5s no memory for it", block->name);
			check(name, false);
			continue;
		}
		times->allocated = true;
		times->physical = MmGetPhysicalAddress(words);
		time_block(block, words, times);
		MmFreePhysicalMemory(0, words);
		xsdk_log_write("hwinfo360: %s at physical %08X: write+flush %u ns, read %u ns, first word %u ns, last word %u "
					   "ns, write-back %u ns, %u wrong words, %u of %u runs read wrong",
			block->name, (unsigned)times->physical, (unsigned)times->write_ns, (unsigned)times->read_ns,
			(unsigned)times->first_ns, (unsigned)times->last_ns, (unsigned)times->write_back_ns,
			(unsigned)times->wrong_words, (unsigned)times->wrong_runs, (unsigned)BLOCK_RUNS);
		char read_time[16];
		char first_time[16];
		describe_time(read_time, sizeof read_time, times->read_ns);
		describe_time(first_time, sizeof first_time, times->first_ns);
		add_line(screen, BODY_SCALE, WHITE_ARGB, "%-5s read %s (%uMB/s), first word %s", block->name, read_time,
			(unsigned)rate_mb(block->bytes, times->read_ns), first_time);
		check(name, times->wrong_words == 0 && times->wrong_runs == 0);
	}
	const BlockTimes *const small = &block_times[0];
	const BlockTimes *const large = &block_times[COUNT(blocks) - 1];
	if (small->allocated && large->allocated) {
		char small_time[16];
		char large_time[16];
		describe_time(small_time, sizeof small_time, small->write_ns);
		describe_time(large_time, sizeof large_time, large->write_ns);
		add_line(screen, BODY_SCALE, WHITE_ARGB, "Write+flush %s %s, %s %s (%uMB/s)", blocks[0].name, small_time,
			blocks[COUNT(blocks) - 1].name, large_time,
			(unsigned)rate_mb(blocks[COUNT(blocks) - 1].bytes, large->write_ns));
	}
	if (large->allocated) {
		char last_time[16];
		char back_time[16];
		describe_time(last_time, sizeof last_time, large->last_ns);
		describe_time(back_time, sizeof back_time, large->write_back_ns);
		add_line(screen, BODY_SCALE, WHITE_ARGB, "One line: last word %s, dirty write-back %s", last_time, back_time);
	}

	BigTimes big_times = { 0 };
	const char *const chain_name = "the chained loads came back round to where they started, every run";
	uint8_t *const big = MmAllocatePhysicalMemoryEx(0, BIG_BYTES, PAGE_READWRITE | MEM_LARGE_PAGES, 0, UINT32_MAX,
		BIG_PAGE_BYTES);
	if (!big) {
		xsdk_log_write("hwinfo360: MmAllocatePhysicalMemoryEx(%u bytes) failed", (unsigned)BIG_BYTES);
		add_line(screen, BODY_SCALE, BAD_ARGB, "Chains and rows: no memory for them");
		check(chain_name, false);
	} else {
		big_times.allocated = true;
		big_times.physical = MmGetPhysicalAddress(big);
		time_big(big, run, &big_times);
		MmFreePhysicalMemory(0, big);
		char near_time[16];
		char far_time[16];
		describe_time(near_time, sizeof near_time, big_times.near_ns);
		describe_time(far_time, sizeof far_time, big_times.far_ns);
		add_line(screen, BODY_SCALE, WHITE_ARGB, "Chained fills: %s each in 64KB, %s in 4MB", near_time, far_time);
		size_t best = 0;
		size_t worst = 0;
		char text[LINE_BYTES] = "";
		for (size_t d = 0; d < COUNT(row_distances); d++) {
			best = big_times.row_ns[d] < big_times.row_ns[best] ? d : best;
			worst = big_times.row_ns[d] > big_times.row_ns[worst] ? d : worst;
			char distance[8];
			describe_bytes(distance, sizeof distance, row_distances[d]);
			append(text, sizeof text, " %s %u", distance, (unsigned)big_times.row_ns[d]);
		}
		xsdk_log_write("hwinfo360: big block at physical %08X: chained fills %u ns in 64KB, %u ns in 4MB, %u of %u "
					   "runs wrong; second load by distance, ns:%s",
			(unsigned)big_times.physical, (unsigned)big_times.near_ns, (unsigned)big_times.far_ns,
			(unsigned)big_times.wrong_runs, (unsigned)(2 * BLOCK_RUNS), text);
		char worst_time[16];
		char worst_distance[8];
		char best_time[16];
		char best_distance[8];
		describe_time(worst_time, sizeof worst_time, big_times.row_ns[worst]);
		describe_bytes(worst_distance, sizeof worst_distance, row_distances[worst]);
		describe_time(best_time, sizeof best_time, big_times.row_ns[best]);
		describe_bytes(best_distance, sizeof best_distance, row_distances[best]);
		add_line(screen, BODY_SCALE, WHITE_ARGB, "Row conflict: %s at %s apart, best %s at %s", worst_time,
			worst_distance, best_time, best_distance);
		check(chain_name, big_times.wrong_runs == 0);
	}
	describe_wrong(screen, block_times, &big_times);
}

// The page's title and a blank line, on an empty screen.
static void begin_page(Screen *screen)
{
	screen->count = 0;
	add_line(screen, TITLE_SCALE, WHITE_ARGB, "Hwinfo360 - RAM Test");
	add_line(screen, BODY_SCALE, WHITE_ARGB, "%s", "");
}

static void add_prompt(Screen *screen)
{
	add_line(screen, CONTROLS_SCALE, GREY_ARGB, "Press A to perform RAM test");
}

void ram_test_ready(Screen *screen)
{
	begin_page(screen);
	add_prompt(screen);
}

void ram_test_running(Screen *screen, uint32_t run)
{
	begin_page(screen);
	add_line(screen, BODY_SCALE, WHITE_ARGB, "Running the test (run %u)...", (unsigned)run);
}

void ram_test(Screen *screen, uint32_t run)
{
	const uint32_t passed_before = passed_count;
	const uint32_t failed_before = failed_count;
	begin_page(screen);
	log_registers(run == 1);
	describe_timings(screen, run);
	add_line(screen, BODY_SCALE, WHITE_ARGB, "%s", "");
	add_prompt(screen);
	xsdk_log_write("hwinfo360: RAM test run %u: %u checks passed, %u failed", (unsigned)run,
		(unsigned)(passed_count - passed_before), (unsigned)(failed_count - failed_before));
}
