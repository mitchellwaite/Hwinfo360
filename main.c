// hwinfo360: the console's board, CPU, GPU, RAM and DVD drive as the kernel reports them, shown on screen and written
// to the log. X opens the RAM test (ramtest.c), and B or Back ends the title. README.md says where each value comes
// from.

#include <assert.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "cpu.h"
#include "hwinfo.h"
#include "xsdk/gpu.h"
#include "xsdk/kernel.h"
#include "xsdk/log.h"
#include "xsdk/present.h"
#include "xsdk/text.h"

// The kernel's description of the hardware (DashLaunch:xkelib/kernel/_kernelext.h). Kernel 17559's
// VdDetectSystemType puts the board's code in the top 4 bits of flags (0x8015EB40).
typedef struct {
	uint32_t flags;
	uint8_t processor_count;
	uint8_t pci_bridge_revision;
	uint8_t reserved[6];
	uint16_t bootloader_magic;
	uint16_t bootloader_flags;
} XBOX_HARDWARE_INFO;

// What SataCdRomStartScsiPassThrough takes: length 0x24, data_in non-zero for data from the drive, an even
// data_bytes of at most 0x20000 at an even address (17559 0x8009B568; DvdPairTool:DvdPair.cpp, ODD_SCSI_REQUEST).
typedef struct {
	uint16_t length;
	uint8_t reserved[5];
	uint8_t data_in;
	uint32_t data_bytes;
	uint32_t timeout;
	void *data;
	uint8_t cdb[16];
} SCSI_PASS_THROUGH_DIRECT;
static_assert(sizeof(SCSI_PASS_THROUGH_DIRECT) == 0x24, "the kernel checks the request's size");

// Exports xsdk's import table doesn't list, imported through imports.txt.
extern const XBOX_HARDWARE_INFO *const XboxHardwareInfo;
// Copies PCI configuration space into buffer, in the bus's byte order (17559 0x8006A558; VdDetectSystemType reads
// its result with lhbrx).
void HalReadWritePCISpace(uint32_t bus, uint32_t device, uint32_t function, uint32_t offset, void *buffer,
	uint32_t bytes, uint32_t write);

enum {
	BUFFERS = 2,
	SWAP_INTERVAL = 1,
	// The Guide's first opening held a frame up 2.7 s (xsdk:docs/HARDWARE.md, "The Guide, milestone 37").
	BEGIN_TIMEOUT_MS = 5000,
	FULL_WIDTH = 1280,
	LINE_GAP_PIXELS = 8,
	CLEAR_ARGB = 0xFF101C2C,
};

// Board codes: the top 4 bits of XboxHardwareInfo->flags (17559 VdDetectSystemType, 0x8015EBF0-0x8015ED10).
enum {
	BOARD_SHIFT = 28,
	BOARD_CODES = 16,
	BOARD_XENON = 1 << 0,
	BOARD_ZEPHYR = 1 << 1,
	BOARD_FALCON = 1 << 2,
	BOARD_JASPER = 1 << 3,
	BOARD_TRINITY = 1 << 4,
	BOARD_CORONA = 1 << 5,
	BOARD_WINCHESTER = 1 << 6,
	BOARD_ANY = 0x7F,
};

// The GPU is PCI device 2 on bus 0, and its vendor ID is Microsoft's, 0x1414 (17559 VdDetectSystemType,
// 0x8015EB54-0x8015EBB0).
enum {
	PCI_BUS = 0,
	PCI_GPU_DEVICE = 2,
	PCI_HEADER_BYTES = 16,
	PCI_REVISION = 8,
	PCI_VENDOR_MICROSOFT = 0x1414,
	GPU_C1 = 0x5811,
	GPU_C2 = 0x5821,
	GPU_GUNGA = 0x5831,
	GPU_VEJLE = 0x5841,
	GPU_OBAN = 0x5851,
};

enum {
	// The bits of register 0x20 hwinit sets: flags 0-2, vendor ID 8-11, revision 12-15 (CB_B 16128 hwinit @0910).
	SUMMARY_BITS = 0x0000FF07,
	SUMMARY_VENDOR_SHIFT = 8,
	SUMMARY_REVISION_SHIFT = 12,
	NIBBLE = 0xF,
	// Every retail console has 512 MB; MmQueryStatistics counts 4 KB pages (xsdk:src/sbrk.c).
	RETAIL_RAM_MB = 512,
	PAGES_PER_MB = 256,
	PARTS_MAX = 8,
	// Parts' names this much alike are shown as one name with what differs in brackets.
	SHARED_HEAD_MIN = 4,
};

// GDDR3 vendor IDs as AMD lists them (linux:drivers/gpu/drm/amd/include/atombios.h, SAMSUNG to MICRON).
enum {
	VENDOR_SAMSUNG = 0x1,
	VENDOR_QIMONDA = 0x2,
	VENDOR_ELPIDA = 0x3,
	VENDOR_HYNIX = 0x6,
	VENDOR_WINBOND = 0x8,
};

static const char *const vendor_names[16] = {
	[0x1] = "Samsung",
	[0x2] = "Qimonda",
	[0x3] = "Elpida",
	[0x4] = "Etron",
	[0x5] = "Nanya",
	[0x6] = "Hynix",
	[0x7] = "Mosel",
	[0x8] = "Winbond",
	[0x9] = "ESMT",
	[0xF] = "Micron",
};

// xkelib's names for the codes (DashLaunch:xkelib/kernel/console_type.h). The kernel can't tell Jasper from Tonasket,
// Corona from Waitsburg or Stingray, or Winchester from Barracuda. It also sets 8, which has no name there.
static const char *const board_names[BOARD_CODES] = {
	[0] = "Xenon",
	[1] = "Zephyr",
	[2] = "Falcon",
	[3] = "Jasper",
	[4] = "Trinity",
	[5] = "Corona",
	[6] = "Winchester",
};

typedef struct {
	uint32_t id;
	const char *name;
} Name;

// The CPUs' PVRs and the GPUs' PCI device IDs, from the user.
static const Name cpu_names[] = {
	{ 0x00710100, "DD1" },
	{ 0x00710200, "DD2" },
	{ 0x00710300, "DD3" },
	{ 0x00710500, "Loki" },
	{ 0x00710800, "Vejle" },
	{ 0x00710A00, "Oban" },
};

static const Name gpu_names[] = {
	{ GPU_C1, "Xenos C1" },
	{ GPU_C2, "Xenos C2" },
	{ GPU_GUNGA, "Gunga" },
	{ GPU_VEJLE, "Vejle" },
	{ GPU_OBAN, "Oban" },
};

// A set of revisions, a bit for each.
#define REVISION(n) (1u << (n))
enum { ANY_REVISION = 0xFFFF };

typedef struct {
	uint8_t vendor;
	uint8_t chip_mb;
	uint8_t boards;
	// The revisions the part can report, from the user or the CB_Bs it shipped with (README.md, "Revisions").
	uint16_t revisions;
	const char *part;
} RamPart;

// The parts each board shipped with, from the user. Tonasket counts as Jasper, Waitsburg and Stingray as Corona, and
// Barracuda as Winchester, as the kernel counts them.
static const RamPart ram_parts[] = {
	{ VENDOR_SAMSUNG, 64, BOARD_XENON, ANY_REVISION, "K4J52324QC-BC14" },
	{ VENDOR_SAMSUNG, 64, BOARD_ZEPHYR, ANY_REVISION, "K4J52324QE-BC14" },
	// Jasper's CB_Bs (6751-6754) take Samsung revisions 1 and 4 only, and so do Trinity's (9188-9231).
	{ VENDOR_SAMSUNG, 128, BOARD_JASPER, REVISION(1) | REVISION(4), "K4J10324QD-HC14" },
	{ VENDOR_SAMSUNG, 128, BOARD_TRINITY | BOARD_CORONA, REVISION(1) | REVISION(4), "K4J10324KE-HC14" },
	// Corona's CB_Bs (13121 on) add revision 2, and KG is the Samsung part that came with them.
	{ VENDOR_SAMSUNG, 128, BOARD_CORONA | BOARD_WINCHESTER, REVISION(2), "K4J10324KG-HC14" },
	// The 512 Mbit AF parts report 0 and BF 3 (the user), the two Qimonda revisions Zephyr's CB_Bs (4569-4580) give
	// their own timing.
	{ VENDOR_QIMONDA, 64, BOARD_XENON, REVISION(0), "HYB18H512321AF-13" },
	{ VENDOR_QIMONDA, 64, BOARD_ZEPHYR, REVISION(0), "HYB18H512322AF-13" },
	{ VENDOR_QIMONDA, 64, BOARD_ZEPHYR | BOARD_FALCON, REVISION(3), "HYB18H512321BF-14" },
	// Falcon's CB_Bs (5771-5774) single out Qimonda revision 4; Jasper's, for which this is the only Qimonda part,
	// take 4 and 5.
	{ VENDOR_QIMONDA, 128, BOARD_FALCON | BOARD_JASPER, REVISION(4) | REVISION(5), "HYB18H1G321AF-14" },
	{ VENDOR_HYNIX, 64, BOARD_ZEPHYR | BOARD_FALCON, ANY_REVISION, "HY5RS123235BFP-14" },
	// Jasper's CB_Bs single out Hynix revision 4 as they do every 128 MB part they take.
	{ VENDOR_HYNIX, 64, BOARD_JASPER, ANY_REVISION & ~REVISION(4), "H5RS5223CFR-14C" },
	{ VENDOR_HYNIX, 128, BOARD_JASPER | BOARD_TRINITY | BOARD_CORONA, REVISION(4), "H5RS1H23MFR-14C" },
	{ VENDOR_ELPIDA, 128, BOARD_TRINITY, ANY_REVISION, "U1032AABG-14-F" },
	// Corona's 13121 takes Winbond revision 0 only; 13182 adds 8, for KB (the user).
	{ VENDOR_WINBOND, 128, BOARD_CORONA, REVISION(0), "W641GG2JB-14" },
	{ VENDOR_WINBOND, 128, BOARD_CORONA | BOARD_WINCHESTER, REVISION(8), "W641GG2KB-14" },
};

// The DVD drive's INQUIRY, sent as the kernel's SataCdRomInitialize sends it, 12 00 00 00 24 C0, through the SCSI
// pass-through control code (DvdPairTool:DvdPair.cpp, Odd_DetectDrive and IOCTL_ODD_RAW_CMD).
enum {
	IOCTL_SCSI_PASS_THROUGH_DIRECT = 0x4D014,
	OBJ_CASE_INSENSITIVE = 0x40,
	SCSI_INQUIRY = 0x12,
	INQUIRY_BYTES = 36,
	INQUIRY_CONTROL = 0xC0,
	// The kernel takes no sense buffer or one of at least 0x12 bytes (17559 0x8009B580-0x8009B590).
	SENSE_BYTES = 18,
	SENSE_PRESENT_MASK = 0x7E,
	SENSE_PRESENT = 0x70,
	INQUIRY_DEVICE_TYPE_MASK = 0x1F,
	DEVICE_TYPE_CD_DVD = 5,
	INQUIRY_VENDOR = 8,
	INQUIRY_VENDOR_BYTES = 8,
	INQUIRY_PRODUCT = 16,
	INQUIRY_PRODUCT_BYTES = 16,
	INQUIRY_REVISION = 32,
	INQUIRY_REVISION_BYTES = 4,
};

static const char DVD_DEVICE[] = "\\Device\\CdRom0";

uint32_t passed_count;
uint32_t failed_count;

void check(const char *name, bool passed)
{
	xsdk_log_write("%s: hwinfo360: %s", passed ? "PASS" : "FAIL", name);
	passed_count += passed;
	failed_count += !passed;
}

void add_line(Screen *screen, uint32_t scale, uint32_t argb, const char *format, ...)
{
	assert(screen->count < LINES);
	char *const line = screen->text[screen->count];
	va_list arguments;
	va_start(arguments, format);
	(void)vsnprintf(line, LINE_BYTES, format, arguments);
	va_end(arguments);
	screen->scale[screen->count] = scale;
	screen->argb[screen->count] = argb;
	screen->count++;
	if (line[0])
		xsdk_log_write("hwinfo360: %s", line);
}

void append(char *text, size_t bytes, const char *format, ...)
{
	const size_t used = strlen(text);
	va_list arguments;
	va_start(arguments, format);
	(void)vsnprintf(text + used, bytes - used, format, arguments);
	va_end(arguments);
}

static const char *find_name(const Name *names, size_t count, uint32_t id)
{
	for (size_t i = 0; i < count; i++)
		if (names[i].id == id)
			return names[i].name;
	return NULL;
}

static uint32_t board_mask(uint32_t board)
{
	// The kernel picks 8 by Corona's GPU and PCI bridge (VdDetectSystemType), so its RAM is taken to be Corona's.
	if (board == 8)
		return BOARD_CORONA;
	return board_names[board] ? 1u << board : BOARD_ANY;
}

static uint32_t describe_board(Screen *screen)
{
	const uint32_t flags = XboxHardwareInfo->flags;
	const uint32_t board = flags >> BOARD_SHIFT;
	xsdk_log_write("hwinfo360: XboxHardwareInfo flags %08X, PCI bridge revision %02X", (unsigned)flags,
		(unsigned)XboxHardwareInfo->pci_bridge_revision);
	if (board_names[board])
		add_line(screen, BODY_SCALE, WHITE_ARGB, "Board: %s", board_names[board]);
	else
		add_line(screen, BODY_SCALE, BAD_ARGB, "Board: unknown (code %u)", (unsigned)board);
	check("the board code is one kernel 17559 sets, 0-6 or 8", board <= 6 || board == 8);
	return board;
}

static void describe_cpu(Screen *screen)
{
	const uint32_t pvr = read_pvr();
	const char *const name = find_name(cpu_names, sizeof cpu_names / sizeof cpu_names[0], pvr);
	add_line(screen, BODY_SCALE, name ? WHITE_ARGB : BAD_ARGB, "CPU: %s (0x%X)", name ? name : "unknown",
		(unsigned)pvr);
	check("the CPU's PVR is one in the table", name != NULL);
}

static uint32_t little_endian16(const uint8_t *bytes)
{
	return bytes[0] | (uint32_t)bytes[1] << 8;
}

// Whether the GPU is the one kernel 17559 picks the board by: 2 for 0x5821, 3 for 0x5831, 4, 5 and 8 for 0x5841, and 6
// for any other; it picks 0 and 1 by the video encoder and the CPU (VdDetectSystemType, 0x8015EC20-0x8015ECE4).
static bool gpu_fits_board(uint32_t board, uint32_t device)
{
	switch (board) {
	case 0:
	case 1:
		return true;
	case 2:
		return device == GPU_C2;
	case 3:
		return device == GPU_GUNGA;
	case 4:
	case 5:
	case 8:
		return device == GPU_VEJLE;
	case 6:
		return device != GPU_C2 && device != GPU_GUNGA && device != GPU_VEJLE;
	default:
		return false;
	}
}

static void describe_gpu(Screen *screen, uint32_t board)
{
	// Zeros, so a stub that reads nothing reads as no GPU.
	_Alignas(4) uint8_t header[PCI_HEADER_BYTES] = { 0 };
	HalReadWritePCISpace(PCI_BUS, PCI_GPU_DEVICE, 0, 0, header, sizeof header, 0);
	const uint32_t vendor = little_endian16(header);
	const uint32_t device = little_endian16(header + 2);
	const uint32_t revision = header[PCI_REVISION];
	xsdk_log_write("hwinfo360: PCI %u:%u.0 vendor %04X, device %04X, revision %02X", (unsigned)PCI_BUS,
		(unsigned)PCI_GPU_DEVICE, (unsigned)vendor, (unsigned)device, (unsigned)revision);
	const char *const name = find_name(gpu_names, sizeof gpu_names / sizeof gpu_names[0], device);
	if (vendor != PCI_VENDOR_MICROSOFT)
		add_line(screen, BODY_SCALE, BAD_ARGB, "GPU: not found (PCI vendor 0x%04X)", (unsigned)vendor);
	else
		add_line(screen, BODY_SCALE, name ? WHITE_ARGB : BAD_ARGB, "GPU: %s (0x%04X)", name ? name : "unknown",
			(unsigned)device);
	check("the GPU's PCI vendor is Microsoft's, 0x1414", vendor == PCI_VENDOR_MICROSOFT);
	check("the GPU's device ID is one in the table", name != NULL);
	check("the GPU is the one the kernel picked the board by", gpu_fits_board(board, device));
}

// Whether the value is one hwinit could have left: some bit set, and none it never sets.
static bool summary_shaped(uint32_t summary)
{
	return summary != 0 && (summary & ~(uint32_t)SUMMARY_BITS) == 0;
}

static const char *vendor_name(uint32_t vendor)
{
	return vendor_names[vendor & NIBBLE] ? vendor_names[vendor & NIBBLE] : "unknown";
}

static uint32_t total_ram_mb(void)
{
	MM_QUERY_STATISTICS_RESULT statistics = { .size = sizeof statistics };
	const NTSTATUS status = MmQueryStatistics(&statistics);
	if (!NT_SUCCESS(status)) {
		xsdk_log_write("hwinfo360: MmQueryStatistics failed: 0x%08X", (unsigned)status);
		return 0;
	}
	return statistics.total_physical_pages / PAGES_PER_MB;
}

// The vendor's parts this board shipped with, narrowed to those that can report this revision. When none of them can,
// all of them stay, as the revisions are worked out from CB_Bs rather than read from datasheets; *revision_fits says
// which it was.
static uint32_t matching_parts(
	uint32_t vendor, uint32_t revision, uint32_t board, const RamPart **found, bool *revision_fits)
{
	const uint32_t boards = board_mask(board);
	uint32_t count = 0;
	for (size_t i = 0; i < sizeof ram_parts / sizeof ram_parts[0] && count < PARTS_MAX; i++)
		if (ram_parts[i].vendor == vendor && ram_parts[i].boards & boards)
			found[count++] = &ram_parts[i];
	uint32_t narrowed = 0;
	for (uint32_t i = 0; i < count; i++)
		if (found[i]->revisions & REVISION(revision))
			found[narrowed++] = found[i];
	*revision_fits = narrowed > 0;
	return narrowed ? narrowed : count;
}

// "4x128MB", or each count when the parts come in more than one size, "8x64MB or 4x128MB".
static void describe_chips(char *text, size_t bytes, uint32_t total_mb, const RamPart *const *parts, uint32_t count)
{
	text[0] = 0;
	for (uint32_t i = 0; i < count; i++) {
		bool seen = false;
		for (uint32_t j = 0; j < i; j++)
			seen = seen || parts[j]->chip_mb == parts[i]->chip_mb;
		if (seen)
			continue;
		const char *const separator = text[0] ? " or " : "";
		if (total_mb)
			append(text, bytes, "%s%ux%uMB", separator, (unsigned)(total_mb / parts[i]->chip_mb),
				(unsigned)parts[i]->chip_mb);
		else
			append(text, bytes, "%s?x%uMB", separator, (unsigned)parts[i]->chip_mb);
	}
}

// One part as it is; several as the head and tail they share around what differs, "K4J10324[QD/KE/KG]-HC14", or in
// full, split by slashes, when they share too little.
static void describe_parts(char *text, size_t bytes, const RamPart *const *parts, uint32_t count)
{
	const char *const first = parts[0]->part;
	size_t head = strlen(first);
	size_t shortest = head;
	for (uint32_t i = 1; i < count; i++) {
		const char *const name = parts[i]->part;
		size_t same = 0;
		while (same < head && name[same] == first[same])
			same++;
		head = same;
		if (strlen(name) < shortest)
			shortest = strlen(name);
	}
	size_t tail = 0;
	for (bool same = true; same && head + tail < shortest;) {
		const char last = first[strlen(first) - tail - 1];
		for (uint32_t i = 1; i < count && same; i++)
			same = parts[i]->part[strlen(parts[i]->part) - tail - 1] == last;
		tail += same;
	}
	text[0] = 0;
	if (count == 1 || head < SHARED_HEAD_MIN) {
		for (uint32_t i = 0; i < count; i++)
			append(text, bytes, "%s%s", i ? " / " : "", parts[i]->part);
		return;
	}
	append(text, bytes, "%.*s[", (int)head, first);
	for (uint32_t i = 0; i < count; i++) {
		const char *const name = parts[i]->part;
		append(text, bytes, "%s%.*s", i ? "/" : "", (int)(strlen(name) - head - tail), name + head);
	}
	append(text, bytes, "]%s", first + strlen(first) - tail);
}

static void describe_ram(Screen *screen, uint32_t board)
{
	// Zeros, so a stub that writes nothing back reads as not reported.
	uint32_t config = 0;
	uint32_t summary = 0;
	HalGetMemoryInformation(&config, &summary);
	xsdk_log_write("hwinfo360: HalGetMemoryInformation gave %08X, %08X", (unsigned)config, (unsigned)summary);
	const uint32_t total_mb = total_ram_mb();
	check("MmQueryStatistics counts 512 MB", total_mb == RETAIL_RAM_MB);
	char size[16] = "?MB";
	if (total_mb)
		(void)snprintf(size, sizeof size, "%uMB", (unsigned)total_mb);

	const bool shaped = summary_shaped(summary);
	check("HalGetMemoryInformation's second value is shaped as hwinit's memory results", shaped);
	if (!shaped) {
		add_line(screen, BODY_SCALE, BAD_ARGB, "RAM: %s, chips not reported", size);
		add_line(screen, BODY_SCALE, GREY_ARGB, "     HalGetMemoryInformation gave %08X %08X", (unsigned)config,
			(unsigned)summary);
		return;
	}
	const uint32_t vendor = summary >> SUMMARY_VENDOR_SHIFT & NIBBLE;
	const uint32_t revision = summary >> SUMMARY_REVISION_SHIFT & NIBBLE;
	const RamPart *parts[PARTS_MAX];
	bool revision_fits = false;
	const uint32_t count = matching_parts(vendor, revision, board, parts, &revision_fits);
	check("a part in the table is the RAM's vendor's on this board", count > 0);
	check("the chips' revision is one the table gives that part", revision_fits);
	if (count) {
		char chips[32];
		char names[LINE_BYTES];
		describe_chips(chips, sizeof chips, total_mb, parts, count);
		describe_parts(names, sizeof names, parts, count);
		add_line(screen, BODY_SCALE, WHITE_ARGB, "RAM: %s %s %s", size, chips, names);
	} else {
		add_line(screen, BODY_SCALE, BAD_ARGB, "RAM: %s, a %s part not in the table", size, vendor_name(vendor));
	}
	add_line(screen, BODY_SCALE, WHITE_ARGB, "     Vendor: %u (%s) Revision: %u", (unsigned)vendor,
		vendor_name(vendor), (unsigned)revision);
}

// Sends the drive INQUIRY and waits for its reply; a reply with sense data is a refusal.
static NTSTATUS read_inquiry(uint8_t *reply)
{
	const ANSI_STRING name = { sizeof DVD_DEVICE - 1, sizeof DVD_DEVICE, DVD_DEVICE };
	uint32_t object = 0;
	NTSTATUS status = ObReferenceObjectByName(&name, OBJ_CASE_INSENSITIVE, IoDeviceObjectType, NULL, &object);
	if (!NT_SUCCESS(status) || !object) {
		xsdk_log_write("hwinfo360: ObReferenceObjectByName(%s) failed: 0x%08X", DVD_DEVICE, (unsigned)status);
		return NT_SUCCESS(status) ? STATUS_UNSUCCESSFUL : status;
	}
	SCSI_PASS_THROUGH_DIRECT request = {
		.length = sizeof request,
		.data_in = 1,
		.data_bytes = INQUIRY_BYTES,
		.data = reply,
		.cdb = { SCSI_INQUIRY, 0, 0, 0, INQUIRY_BYTES, INQUIRY_CONTROL },
	};
	_Alignas(4) uint8_t sense[SENSE_BYTES] = { 0 };
	status = IoSynchronousDeviceIoControlRequest(
		IOCTL_SCSI_PASS_THROUGH_DIRECT, object, &request, sizeof request, sense, sizeof sense, NULL);
	(void)ObDereferenceObject(object);
	if (!NT_SUCCESS(status)) {
		xsdk_log_write("hwinfo360: INQUIRY failed: 0x%08X", (unsigned)status);
		return status;
	}
	if ((sense[0] & SENSE_PRESENT_MASK) == SENSE_PRESENT) {
		xsdk_log_write("hwinfo360: INQUIRY refused: sense key %X, ASC %02X, ASCQ %02X", sense[2] & NIBBLE, sense[12],
			sense[13]);
		return STATUS_UNSUCCESSFUL;
	}
	return STATUS_SUCCESS;
}

// An INQUIRY field without its trailing spaces, unprintable bytes as dots.
static void inquiry_field(char *text, const uint8_t *bytes, size_t count)
{
	while (count > 0 && bytes[count - 1] == ' ')
		count--;
	for (size_t i = 0; i < count; i++)
		text[i] = bytes[i] >= 0x20 && bytes[i] < 0x7F ? (char)bytes[i] : '.';
	text[count] = 0;
}

static void describe_dvd(Screen *screen)
{
	_Alignas(4) uint8_t reply[INQUIRY_BYTES] = { 0 };
	const NTSTATUS status = read_inquiry(reply);
	if (!NT_SUCCESS(status)) {
		add_line(screen, BODY_SCALE, BAD_ARGB, "DVD: no answer (0x%08X)", (unsigned)status);
		check("the DVD drive answered INQUIRY as a CD/DVD device", false);
		return;
	}
	char vendor[INQUIRY_VENDOR_BYTES + 1];
	char product[INQUIRY_PRODUCT_BYTES + 1];
	char revision[INQUIRY_REVISION_BYTES + 1];
	inquiry_field(vendor, reply + INQUIRY_VENDOR, INQUIRY_VENDOR_BYTES);
	inquiry_field(product, reply + INQUIRY_PRODUCT, INQUIRY_PRODUCT_BYTES);
	inquiry_field(revision, reply + INQUIRY_REVISION, INQUIRY_REVISION_BYTES);
	add_line(screen, BODY_SCALE, WHITE_ARGB, "DVD: %s %s %s", vendor, product, revision);
	check("the DVD drive answered INQUIRY as a CD/DVD device",
		(reply[0] & INQUIRY_DEVICE_TYPE_MASK) == DEVICE_TYPE_CD_DVD);
}

// The line's scale at the display's width, made smaller until every line of that scale fits.
static uint32_t fitted_scale(const Screen *screen, uint32_t scale, uint32_t width, uint32_t room)
{
	uint32_t fitted = scale * width / FULL_WIDTH;
	if (fitted == 0)
		fitted = 1;
	for (uint32_t i = 0; i < screen->count; i++) {
		if (screen->scale[i] != scale)
			continue;
		for (;;) {
			uint32_t line_width = 0;
			uint32_t line_height = 0;
			xsdk_text_measure(screen->text[i], fitted, &line_width, &line_height);
			if (line_width <= room || fitted == 1)
				break;
			fitted--;
		}
	}
	return fitted;
}

// Text scaled to the display, which is 640 wide on an interlaced output (xsdk:docs/GUIDE.md, "A title's life"). The
// gaps between lines shrink if the lines wouldn't fit the height otherwise.
static void draw(const Screen *screen, uint32_t address, uint32_t width, uint32_t height)
{
	xsdk_gpu_set_target(width, height);
	const int32_t margin = (int32_t)(width / 20);
	const uint32_t room = width - 2 * (uint32_t)margin;
	const uint32_t top = height / 20;
	uint32_t scales[LINES];
	uint32_t tall = 0;
	for (uint32_t i = 0; i < screen->count; i++) {
		scales[i] = fitted_scale(screen, screen->scale[i], width, room);
		tall += scales[i] * XSDK_TEXT_CELL_HEIGHT;
	}
	uint32_t gap = LINE_GAP_PIXELS;
	const uint32_t space = height - 2 * top;
	if (screen->count > 1 && tall + gap * (screen->count - 1) > space)
		gap = tall < space ? (space - tall) / (screen->count - 1) : 0;
	int32_t y = (int32_t)top;
	for (uint32_t i = 0; i < screen->count; i++) {
		xsdk_text_draw(margin, y, scales[i], screen->argb[i], screen->text[i]);
		y += (int32_t)(scales[i] * XSDK_TEXT_CELL_HEIGHT + gap);
	}
	// The resolve copies eDRAM into the front buffer, then clears eDRAM for the next frame.
	xsdk_gpu_resolve(address, width, height, CLEAR_ARGB);
}

// Draws the screen into the next frame; false if no frame came.
static bool present(const Screen *screen, uint32_t width, uint32_t height)
{
	uint32_t address;
	const NTSTATUS status = xsdk_present_begin(&address, BEGIN_TIMEOUT_MS);
	if (!NT_SUCCESS(status)) {
		xsdk_log_write("hwinfo360: xsdk_present_begin failed: 0x%08X", (unsigned)status);
		return false;
	}
	draw(screen, address, width, height);
	xsdk_present_end();
	return true;
}

// The two screens. B and Back go back on both, as the dashboard's convention has it: on the information screen they
// end the title, and X runs the RAM test; on the RAM test's they return to the information screen, and A runs the
// test again. A button counts once, when it goes down.
static void run(const Screen *info, uint32_t width, uint32_t height)
{
	static Screen ram;
	static Screen running;
	const Screen *shown = info;
	uint32_t runs = 0;
	uint32_t held = 0;
	for (;;) {
		INPUT_STATE input = { 0 };
		const uint32_t buttons = XamInputGetState(0, 0, &input) == ERROR_SUCCESS ? input.gamepad.buttons : 0;
		const uint32_t pressed = buttons & ~held;
		held = buttons;
		bool test = false;
		if (shown == info) {
			if (pressed & (INPUT_GAMEPAD_B | INPUT_GAMEPAD_BACK))
				return;
			test = pressed & INPUT_GAMEPAD_X;
		} else if (pressed & (INPUT_GAMEPAD_B | INPUT_GAMEPAD_BACK)) {
			shown = info;
		} else {
			test = pressed & INPUT_GAMEPAD_A;
		}
		if (test) {
			runs++;
			running.count = 0;
			add_line(&running, TITLE_SCALE, WHITE_ARGB, "RAM test");
			add_line(&running, BODY_SCALE, WHITE_ARGB, "Running the test (run %u)...", (unsigned)runs);
			if (!present(&running, width, height))
				return;
			ram_test(&ram, runs);
			shown = &ram;
		}
		if (!present(shown, width, height))
			return;
	}
}

static int show(const Screen *screen)
{
	NTSTATUS status = xsdk_gpu_open();
	if (!NT_SUCCESS(status)) {
		xsdk_log_write("hwinfo360: xsdk_gpu_open failed: 0x%08X", (unsigned)status);
		return 1;
	}
	uint32_t width = 0;
	uint32_t height = 0;
	status = xsdk_present_open(XSDK_DISPLAY_720P, BUFFERS, SWAP_INTERVAL, &width, &height);
	if (!NT_SUCCESS(status)) {
		// The title's exit gives the GPU back.
		xsdk_log_write("hwinfo360: xsdk_present_open failed: 0x%08X", (unsigned)status);
		return 1;
	}
	status = xsdk_text_open();
	if (!NT_SUCCESS(status)) {
		xsdk_log_write("hwinfo360: xsdk_text_open failed: 0x%08X", (unsigned)status);
		return 1;
	}
	xsdk_log_write("hwinfo360: the display is %ux%u; press X for the RAM test, B or Back to end", (unsigned)width,
		(unsigned)height);
	run(screen, width, height);
	xsdk_present_close();
	xsdk_text_close();
	status = xsdk_gpu_close();
	if (!NT_SUCCESS(status))
		xsdk_log_write("hwinfo360: xsdk_gpu_close failed: 0x%08X", (unsigned)status);
	return 0;
}

int main(void)
{
	Screen screen = { 0 };
	add_line(&screen, TITLE_SCALE, WHITE_ARGB, "Hwinfo360");
	add_line(&screen, BODY_SCALE, WHITE_ARGB, "%s", "");
	const uint32_t board = describe_board(&screen);
	describe_cpu(&screen);
	describe_gpu(&screen, board);
	describe_ram(&screen, board);
	describe_dvd(&screen);
	add_line(&screen, BODY_SCALE, WHITE_ARGB, "%s", "");
	add_line(&screen, SMALL_SCALE, GREY_ARGB, "Press X for a RAM test, B or Back to exit.");
	xsdk_log_write("checks: %u passed, %u failed", (unsigned)passed_count, (unsigned)failed_count);
	return show(&screen);
}
