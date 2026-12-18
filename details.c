// details.c: hwinfo360's Details page: the keyvault's details through XeKeysGetKey, and the CPU keys through the
// syscall 0 backdoor in xeBuild's patched hypervisor.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "hwinfo.h"
#include "xsdk/kernel.h"
#include "xsdk/log.h"

// Copies a keyvault key into buffer, which holds *length bytes, and sets *length to the key's size. The hypervisor
// refuses some keys.
NTSTATUS XeKeysGetKey(uint32_t index, void *buffer, uint32_t *length);
// Syscall 0 (hvcall.S).
uint64_t HvxPeekCall(uint32_t key, uint64_t operation, uint64_t source, uint64_t destination, uint64_t length);

enum {
	// XeKeysGetKey's indexes, and the keys' sizes.
	KEY_SERIAL = 0x14,
	KEY_REGION = 0x16,
	KEY_DVD = 0x1A,
	KEY_CONSOLE_CERTIFICATE = 0x36,
	KEY_XEIKA_CERTIFICATE = 0x37,
	SERIAL_BYTES = 12,
	REGION_BYTES = 2,
	KEY_BYTES = 16,
	CONSOLE_CERTIFICATE_BYTES = 0x1A8,
	XEIKA_CERTIFICATE_BYTES = 0x1388,
	// The console certificate's console ID and manufacturing date, "MM-DD-YY".
	CERTIFICATE_CONSOLE_ID = 0x02,
	CONSOLE_ID_BYTES = 5,
	CERTIFICATE_DATE = 0x1C,
	DATE_BYTES = 8,
	// The OSIG's text in the Xeika certificate, as J-Runner shows it. Key 0x37 comes back without the certificate's
	// 2-byte size, so the offset is 2 less than in the keyvault.
	OSIG_OFFSET = 0x120,
	OSIG_BYTES = 28,
	// The backdoor's key, and its copy operation. The hypervisor keeps the CPU key it uses at its address 0x20.
	SYSCALL_KEY = 0x72627472,
	PEEK_COPY = 5,
	HYPERVISOR_CPU_KEY = 0x20,
	// The eFuse rows are 8 bytes each, 0x200 apart. The CPU key is row 3 OR row 4, then row 5 OR row 6.
	FUSE_ROW_SPACING = 0x200,
	FUSE_ROW_BYTES = 8,
	CPU_KEY_FIRST_ROW = 3,
	CPU_KEY_ROWS = 4,
	// J-Runner shows a console ID as its first 36 bits in decimal, then its last 4 in hex.
	CONSOLE_ID_LAST_BITS = 4,
	CONSOLE_ID_LAST_MASK = 0xF,
	MILLION = 1000000,
	CODE_TEXT_BYTES = 24,
};

// The copy's destination is a physical address with the top bit set.
static const uint64_t REAL_ADDRESS = 0x8000000000000000ull;
// The first eFuse row.
static const uint64_t FUSES = 0x8000020000020000ull;

// Region names, as J-Runner gives them.
static const struct {
	uint16_t code;
	const char *name;
} regions[] = {
	{ 0x00FF, "NTSC/US" },
	{ 0x01FE, "NTSC/JAP" },
	{ 0x01FF, "NTSC/JAP" },
	{ 0x01FC, "NTSC/KOR" },
	{ 0x0101, "NTSC/HK" },
	{ 0x02FE, "PAL/EU" },
	{ 0x0201, "PAL/AUS" },
	{ 0x7FFF, "DEVKIT" },
};

static uint64_t HvxPeek(uint64_t source, uint64_t destination, uint64_t length)
{
	return HvxPeekCall(SYSCALL_KEY, PEEK_COPY, source, destination, length);
}

// "0x%08X", or all 16 digits for a code past 32 bits.
static void describe_code(char *text, size_t bytes, uint64_t code)
{
	if (code >> 32)
		(void)snprintf(text, bytes, "0x%08X%08X", (unsigned)(code >> 32), (unsigned)code);
	else
		(void)snprintf(text, bytes, "0x%08X", (unsigned)code);
}

static void describe_hex(char *text, size_t bytes, const uint8_t *data, size_t count)
{
	text[0] = '\0';
	for (size_t i = 0; i < count; i++)
		append(text, bytes, "%02X", (unsigned)data[i]);
}

// count bytes as text, unprintable bytes as dots, without the spaces and NULs at the end; text holds count + 1.
static void describe_text(char *text, const uint8_t *bytes, size_t count)
{
	while (count > 0 && (bytes[count - 1] == ' ' || bytes[count - 1] == 0))
		count--;
	for (size_t i = 0; i < count; i++)
		text[i] = bytes[i] >= 0x20 && bytes[i] < 0x7F ? (char)bytes[i] : '.';
	text[count] = '\0';
}

static void add_unavailable(Screen *screen, const char *label, uint64_t code)
{
	char text[CODE_TEXT_BYTES];
	describe_code(text, sizeof text, code);
	add_line(screen, BODY_SCALE, BAD_ARGB, "%s: Unavailable (%s)", label, text);
}

// A keyvault key into buffer, logging the call's status.
static NTSTATUS get_key(uint32_t index, uint8_t *buffer, uint32_t bytes)
{
	memset(buffer, 0, bytes);
	uint32_t length = bytes;
	const NTSTATUS status = XeKeysGetKey(index, buffer, &length);
	xsdk_log_write("hwinfo360: XeKeysGetKey(0x%02X) for %u bytes gave 0x%08X, %u bytes", (unsigned)index,
		(unsigned)bytes, (unsigned)status, (unsigned)length);
	return status;
}

static void describe_serial(Screen *screen)
{
	_Alignas(16) uint8_t serial[SERIAL_BYTES];
	const NTSTATUS status = get_key(KEY_SERIAL, serial, sizeof serial);
	if (!NT_SUCCESS(status)) {
		add_unavailable(screen, "Serial", (uint32_t)status);
		return;
	}
	char text[SERIAL_BYTES + 1];
	describe_text(text, serial, SERIAL_BYTES);
	add_line(screen, BODY_SCALE, WHITE_ARGB, "Serial: %s", text);
}

// The manufacturing date as YYYY-MM-DD, and the console ID as J-Runner shows it, with its bytes in hex after.
static void describe_certificate(Screen *screen)
{
	static _Alignas(16) uint8_t certificate[CONSOLE_CERTIFICATE_BYTES];
	const NTSTATUS status = get_key(KEY_CONSOLE_CERTIFICATE, certificate, sizeof certificate);
	if (!NT_SUCCESS(status)) {
		add_unavailable(screen, "MFR Date", (uint32_t)status);
		add_unavailable(screen, "Console ID", (uint32_t)status);
		return;
	}
	const uint8_t *const date = certificate + CERTIFICATE_DATE;
	bool shaped = true;
	for (uint32_t i = 0; i < DATE_BYTES; i++)
		shaped = shaped && (i == 2 || i == 5 ? date[i] == '-' : date[i] >= '0' && date[i] <= '9');
	if (shaped) {
		add_line(screen, BODY_SCALE, WHITE_ARGB, "MFR Date: 20%.2s-%.2s-%.2s", (const char *)date + 6,
			(const char *)date, (const char *)date + 3);
	} else {
		char text[DATE_BYTES + 1];
		describe_text(text, date, DATE_BYTES);
		add_line(screen, BODY_SCALE, BAD_ARGB, "MFR Date: not a date (\"%s\")", text);
	}

	const uint8_t *const id = certificate + CERTIFICATE_CONSOLE_ID;
	uint64_t value = 0;
	for (uint32_t i = 0; i < CONSOLE_ID_BYTES; i++)
		value = value << 8 | id[i];
	const uint64_t leading = value >> CONSOLE_ID_LAST_BITS;
	char raw[CONSOLE_ID_BYTES * 2 + 1];
	describe_hex(raw, sizeof raw, id, CONSOLE_ID_BYTES);
	add_line(screen, BODY_SCALE, WHITE_ARGB, "Console ID: %05u%06u%X (%s)", (unsigned)(leading / MILLION),
		(unsigned)(leading % MILLION), (unsigned)(value & CONSOLE_ID_LAST_MASK), raw);
}

static void describe_region(Screen *screen)
{
	_Alignas(16) uint8_t region[REGION_BYTES];
	const NTSTATUS status = get_key(KEY_REGION, region, sizeof region);
	if (!NT_SUCCESS(status)) {
		add_unavailable(screen, "Region", (uint32_t)status);
		return;
	}
	const uint32_t code = (uint32_t)region[0] << 8 | region[1];
	for (size_t i = 0; i < sizeof regions / sizeof regions[0]; i++)
		if (regions[i].code == code) {
			add_line(screen, BODY_SCALE, WHITE_ARGB, "Region: %s (0x%04X)", regions[i].name, (unsigned)code);
			return;
		}
	add_line(screen, BODY_SCALE, BAD_ARGB, "Region: unknown (0x%04X)", (unsigned)code);
}

static void describe_osig(Screen *screen)
{
	static _Alignas(16) uint8_t xeika[XEIKA_CERTIFICATE_BYTES];
	const NTSTATUS status = get_key(KEY_XEIKA_CERTIFICATE, xeika, sizeof xeika);
	if (!NT_SUCCESS(status)) {
		add_unavailable(screen, "OSIG", (uint32_t)status);
		return;
	}
	char text[OSIG_BYTES + 1];
	describe_text(text, xeika + OSIG_OFFSET, OSIG_BYTES);
	add_line(screen, BODY_SCALE, WHITE_ARGB, "OSIG: %s", text);
}

static void describe_dvd_key(Screen *screen)
{
	_Alignas(16) uint8_t key[KEY_BYTES];
	const NTSTATUS status = get_key(KEY_DVD, key, sizeof key);
	if (!NT_SUCCESS(status)) {
		add_unavailable(screen, "DVD Key", (uint32_t)status);
		return;
	}
	char text[KEY_BYTES * 2 + 1];
	describe_hex(text, sizeof text, key, KEY_BYTES);
	add_line(screen, BODY_SCALE, WHITE_ARGB, "DVD Key: %s", text);
}

// One backdoor copy; true if it returned the key or the destination. The copy is logged before it's made, in case it
// crashes the title.
static bool peek(uint64_t source, uint64_t destination, uint32_t bytes, uint64_t *returned)
{
	char text[CODE_TEXT_BYTES];
	describe_code(text, sizeof text, source);
	xsdk_log_write("hwinfo360: syscall 0, peek of %u bytes from %s to physical %08X", (unsigned)bytes, text,
		(unsigned)(uint32_t)destination);
	*returned = HvxPeek(source, destination, bytes);
	describe_code(text, sizeof text, *returned);
	xsdk_log_write("hwinfo360: syscall 0 returned %s", text);
	return *returned == SYSCALL_KEY || *returned == destination;
}

static void add_key(Screen *screen, const char *label, const uint8_t *key)
{
	char text[KEY_BYTES * 2 + 1];
	describe_hex(text, sizeof text, key, KEY_BYTES);
	add_line(screen, BODY_SCALE, WHITE_ARGB, "%s: %s", label, text);
}

// The CPU key from the eFuses. Each row is copied on its own, so the hypervisor's memcpy reads it with one 64-bit
// load.
static void describe_fuse_cpu_key(Screen *screen, volatile uint8_t *buffer, uint64_t destination)
{
	uint8_t key[KEY_BYTES] = { 0 };
	for (uint32_t row = 0; row < CPU_KEY_ROWS; row++) {
		for (uint32_t i = 0; i < FUSE_ROW_BYTES; i++)
			buffer[i] = 0;
		uint64_t returned;
		const uint64_t source = FUSES + (uint64_t)(CPU_KEY_FIRST_ROW + row) * FUSE_ROW_SPACING;
		if (!peek(source, destination, FUSE_ROW_BYTES, &returned)) {
			add_unavailable(screen, "CPU Key", returned);
			return;
		}
		// Rows 3 and 4 make the first 8 bytes, rows 5 and 6 the last 8.
		for (uint32_t i = 0; i < FUSE_ROW_BYTES; i++)
			key[row / 2 * FUSE_ROW_BYTES + i] |= buffer[i];
	}
	add_key(screen, "CPU Key", key);
}

// The CPU key the hypervisor uses. With virtual fuses, it comes from them rather than the eFuses.
static void describe_hv_cpu_key(Screen *screen, volatile uint8_t *buffer, uint64_t destination)
{
	for (uint32_t i = 0; i < KEY_BYTES; i++)
		buffer[i] = 0;
	uint64_t returned;
	if (!peek(HYPERVISOR_CPU_KEY, destination, KEY_BYTES, &returned)) {
		add_unavailable(screen, "HV CPU Key", returned);
		return;
	}
	uint8_t key[KEY_BYTES];
	for (uint32_t i = 0; i < KEY_BYTES; i++)
		key[i] = buffer[i];
	add_key(screen, "HV CPU Key", key);
}

// Both CPU keys, copied into uncached physical memory so they're read from RAM where the hypervisor put them.
static void describe_cpu_keys(Screen *screen)
{
	volatile uint8_t *const buffer = MmAllocatePhysicalMemoryEx(0, KEY_BYTES,
		MEM_LARGE_PAGES | PAGE_READWRITE | PAGE_NOCACHE, 0, UINT32_MAX, 0);
	if (!buffer) {
		xsdk_log_write("hwinfo360: MmAllocatePhysicalMemoryEx(%u bytes) failed", (unsigned)KEY_BYTES);
		add_line(screen, BODY_SCALE, BAD_ARGB, "CPU Key: no memory for the copy");
		add_line(screen, BODY_SCALE, BAD_ARGB, "HV CPU Key: no memory for the copy");
		return;
	}
	const uint64_t destination = REAL_ADDRESS | MmGetPhysicalAddress((const void *)buffer);
	describe_fuse_cpu_key(screen, buffer, destination);
	describe_hv_cpu_key(screen, buffer, destination);
	for (uint32_t i = 0; i < KEY_BYTES; i++)
		buffer[i] = 0;
	MmFreePhysicalMemory(0, (void *)buffer);
}

void read_details(Screen *screen)
{
	screen->count = 0;
	add_line(screen, TITLE_SCALE, WHITE_ARGB, "Hwinfo360 - Details");
	add_line(screen, BODY_SCALE, WHITE_ARGB, "%s", "");
	describe_serial(screen);
	describe_certificate(screen);
	describe_region(screen);
	describe_osig(screen);
	describe_dvd_key(screen);
	describe_cpu_keys(screen);
}
