// hwinfo360: the main page (the console's board, bootloaders, CPU, GPU, RAM and DVD drive), the page loop, and the
// screen drawing the pages share. The other pages are in details.c, ramtest.c and temps.c.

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

// The kernel's description of the hardware. The top 4 bits of flags are the board's code.
typedef struct {
	uint32_t flags;
	uint8_t processor_count;
	uint8_t pci_bridge_revision;
	uint8_t reserved[6];
	uint16_t bootloader_magic;
	uint16_t bootloader_flags;
} XBOX_HARDWARE_INFO;

// The DVD drive's SCSI pass-through request. data_in is non-zero for data from the drive.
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
// Copies PCI configuration space into buffer, little-endian.
void HalReadWritePCISpace(uint32_t bus, uint32_t device, uint32_t function, uint32_t offset, void *buffer,
	uint32_t bytes, uint32_t write);

enum {
	BUFFERS = 2,
	SWAP_INTERVAL = 1,
	// Long enough for the Guide's first opening, which can hold a frame up for a few seconds.
	BEGIN_TIMEOUT_MS = 5000,
	CLEAR_ARGB = 0xFF101C2C,
	// How often the temperatures page asks the SMC again.
	TEMPERATURE_READS_PER_SECOND = 2,
};

// The pages, left to right. LB and RB wrap round at the ends.
typedef enum {
	PAGE_RAM_TEST,
	PAGE_DETAILS,
	PAGE_INFO,
	PAGE_TEMPERATURES,
	PAGES,
} Page;

// The pages' names in the controls.
static const char *const page_names[PAGES] = {
	[PAGE_RAM_TEST] = "RAM Test",
	[PAGE_DETAILS] = "Details",
	[PAGE_INFO] = "Main",
	[PAGE_TEMPERATURES] = "Temperatures",
};

static Page page_left(Page page)
{
	return (Page)((page + PAGES - 1) % PAGES);
}

static Page page_right(Page page)
{
	return (Page)((page + 1) % PAGES);
}

// Board codes, from the top 4 bits of XboxHardwareInfo->flags.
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

// The GPU is PCI device 2 on bus 0, with Microsoft's vendor ID.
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
	// The memory summary hwinit leaves in register 0x20: flags in bits 0-2, vendor ID in 8-11, revision in 12-15.
	SUMMARY_BITS = 0x0000FF07,
	SUMMARY_VENDOR_SHIFT = 8,
	SUMMARY_REVISION_SHIFT = 12,
	// From Falcon's CBs on, hwinit marks the summary with this in register 0x1C. Xenon's and Zephyr's leave none.
	SUMMARY_SIGNATURE = 0x00356CA9,
	SUMMARY_SIGNATURE_MASK = 0x00FFFFFF,
	// Xenon's and Zephyr's CBs leave the extended mode register they send the chips in register 0x14, chosen by vendor.
	// Its low byte is 0x08, 0x0A or 0xB8 for Qimonda (by CB build), 0xB9 for Hynix and 0x09 for the rest. Bit 2 doesn't
	// depend on the vendor. Some consoles have it byte-reversed, so either order is taken.
	REGISTER_EMRS = 0x14,
	EMRS_SHAPE_MASK = 0xFFFFFF00,
	EMRS_SHAPE = 0x06208000,
	EMRS_VENDOR_MASK = 0xFB,
	EMRS_OTHER = 0x09,
	EMRS_QIMONDA_1902 = 0x08,
	EMRS_QIMONDA = 0x0A,
	EMRS_QIMONDA_1940 = 0xB8,
	EMRS_HYNIX = 0xB9,
	// Xenon's CBs only choose by vendor when PCI device 1's revision isn't 0, and leave 0xB9 otherwise.
	PCI_HWINIT_DEVICE = 1,
	NIBBLE = 0xF,
	// MmQueryStatistics counts 4 KB pages.
	PAGES_PER_MB = 256,
	PARTS_MAX = 8,
	// Parts' names this much alike are shown as one name with what differs in brackets.
	SHARED_HEAD_MIN = 4,
};

// GDDR3 vendor IDs.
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

// The kernel can't tell Jasper from Tonasket, Corona from Waitsburg or Stingray, or Winchester from Barracuda. It also
// sets code 8, which has no name.
static const char *const board_names[BOARD_CODES] = {
	[0] = "Xenon",
	[1] = "Zephyr",
	[2] = "Falcon",
	[3] = "Jasper",
	[4] = "Trinity",
	[5] = "Corona",
	[6] = "Winchester",
};

// The flash header's entry is the first bootloader's offset. Each bootloader's header gives its size, and the next
// starts where it ends, rounded up to 16 bytes. The headers are plaintext and big-endian.
enum {
	BOOTLOADER_HEADER_BYTES = 16,
	BOOTLOADER_MAGIC = 0,
	BOOTLOADER_BUILD = 2,
	BOOTLOADER_QFE = 4,
	BOOTLOADER_FLAGS = 6,
	BOOTLOADER_ENTRY = 8,
	BOOTLOADER_SIZE = 12,
	BOOTLOADER_ALIGN_MASK = 0xF,
	// The most bootloaders a layout below has before the one that loads the kernel.
	BOOTLOADERS_MAX = 4,
	MAGIC_CB = 0x4342,
	MAGIC_SB = 0x5342,
	MAGIC_SC = 0x5343,
};

// The whole flash, read without the NAND's spare bytes.
static const char FLASH_DEVICE[] = "\\Device\\Flash";

// The bootloaders' names by their kinds in flash order (C for a CB, B for an SB, S for an SC): a single CB, a split
// CB, RGH3, a devkit's, XDKBuild and RGH3 XDKBuild. The last one runs hwinit.
static const struct {
	const char *kinds;
	const char *names[BOOTLOADERS_MAX];
} layouts[] = {
	{ "C", { "CB" } },
	{ "CC", { "CB_A", "CB_B" } },
	{ "CCC", { "CB_A", "CB_X", "CB_B" } },
	{ "BS", { "SB", "SC" } },
	{ "CBS", { "CB_A", "SB", "SC" } },
	{ "CCBS", { "CB_A", "CB_X", "SB", "SC" } },
};

// What the last bootloader's hwinit leaves for the RAM line to read.
typedef enum {
	// A build not in hwinit_builds: any of the below.
	HWINIT_UNKNOWN,
	// The memory summary in 0x1C and 0x20: CBs from 5770 on, and the SCs.
	HWINIT_SUMMARY,
	// No summary; 0x14 chosen by vendor while PCI device 1's revision isn't 0, with 0x08 for Qimonda...
	HWINIT_XENON_08,
	// ...0x0A...
	HWINIT_XENON_0A,
	// ...or 0xB8.
	HWINIT_XENON_B8,
	// No summary; 0x14 always chosen by vendor, with 0x0A for Qimonda...
	HWINIT_ZEPHYR,
	// ...or 0x0A for Qimonda revision 0 only. Falcon's first CBs, 5761 and 5766, do this too.
	HWINIT_ZEPHYR_REVISION,
} Hwinit;

static const char *const hwinit_descriptions[] = {
	[HWINIT_UNKNOWN] = "not a build read for this title",
	[HWINIT_SUMMARY] = "leaves the memory summary",
	[HWINIT_XENON_08] = "no summary; 0x14 0x08 for Qimonda while PCI device 1's revision isn't 0",
	[HWINIT_XENON_0A] = "no summary; 0x14 0x0A for Qimonda while PCI device 1's revision isn't 0",
	[HWINIT_XENON_B8] = "no summary; 0x14 0xB8 for Qimonda while PCI device 1's revision isn't 0",
	[HWINIT_ZEPHYR] = "no summary; 0x14 0x0A for Qimonda",
	[HWINIT_ZEPHYR_REVISION] = "no summary; 0x14 0x0A for Qimonda revision 0, 0x09 for its others",
};

// The CB and SC builds whose hwinit is known.
static const struct {
	uint16_t magic;
	uint16_t first;
	uint16_t last;
	Hwinit hwinit;
} hwinit_builds[] = {
	{ MAGIC_CB, 1888, 1888, HWINIT_XENON_B8 },
	{ MAGIC_CB, 1897, 1897, HWINIT_XENON_08 },
	{ MAGIC_CB, 1902, 1902, HWINIT_XENON_08 },
	{ MAGIC_CB, 1903, 1903, HWINIT_XENON_0A },
	{ MAGIC_CB, 1920, 1923, HWINIT_XENON_0A },
	{ MAGIC_CB, 1925, 1928, HWINIT_XENON_0A },
	{ MAGIC_CB, 1940, 1942, HWINIT_XENON_B8 },
	{ MAGIC_CB, 4540, 4540, HWINIT_ZEPHYR },
	{ MAGIC_CB, 4558, 4558, HWINIT_ZEPHYR_REVISION },
	{ MAGIC_CB, 4559, 4562, HWINIT_ZEPHYR },
	{ MAGIC_CB, 4569, 4569, HWINIT_ZEPHYR_REVISION },
	{ MAGIC_CB, 4571, 4572, HWINIT_ZEPHYR },
	{ MAGIC_CB, 4574, 4580, HWINIT_ZEPHYR_REVISION },
	{ MAGIC_CB, 5761, 5761, HWINIT_ZEPHYR_REVISION },
	{ MAGIC_CB, 5766, 5766, HWINIT_ZEPHYR_REVISION },
	{ MAGIC_CB, 5770, 5774, HWINIT_SUMMARY },
	{ MAGIC_CB, 6712, 6712, HWINIT_SUMMARY },
	{ MAGIC_CB, 6723, 6723, HWINIT_SUMMARY },
	{ MAGIC_CB, 6750, 6754, HWINIT_SUMMARY },
	{ MAGIC_CB, 7373, 7373, HWINIT_SUMMARY },
	{ MAGIC_CB, 7375, 7375, HWINIT_SUMMARY },
	{ MAGIC_CB, 7377, 7378, HWINIT_SUMMARY },
	{ MAGIC_CB, 8192, 8192, HWINIT_SUMMARY },
	{ MAGIC_CB, 9188, 9188, HWINIT_SUMMARY },
	{ MAGIC_CB, 9230, 9231, HWINIT_SUMMARY },
	{ MAGIC_CB, 13121, 13121, HWINIT_SUMMARY },
	{ MAGIC_CB, 13180, 13182, HWINIT_SUMMARY },
	{ MAGIC_CB, 16128, 16128, HWINIT_SUMMARY },
	{ MAGIC_SC, 12625, 12625, HWINIT_SUMMARY },
	{ MAGIC_SC, 16547, 16547, HWINIT_SUMMARY },
	{ MAGIC_SC, 17489, 17489, HWINIT_SUMMARY },
};

typedef struct {
	uint32_t id;
	const char *name;
} Name;

// CPU PVRs and GPU PCI device IDs.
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
	// The revisions the part can report.
	uint16_t revisions;
	const char *part;
} RamPart;

// The parts each board shipped with. Tonasket counts as Jasper, Waitsburg and Stingray as Corona, and Barracuda as
// Winchester, as the kernel can't tell them apart.
static const RamPart ram_parts[] = {
	{ VENDOR_SAMSUNG, 64, BOARD_XENON, ANY_REVISION, "K4J52324QC-BC14" },
	{ VENDOR_SAMSUNG, 64, BOARD_ZEPHYR, ANY_REVISION, "K4J52324QE-BC14" },
	// Jasper's and Trinity's CBs take Samsung revisions 1 and 4 only.
	{ VENDOR_SAMSUNG, 128, BOARD_JASPER, REVISION(1) | REVISION(4), "K4J10324QD-HC14" },
	{ VENDOR_SAMSUNG, 128, BOARD_TRINITY | BOARD_CORONA, REVISION(1) | REVISION(4), "K4J10324KE-HC14" },
	// Corona's CBs add revision 2, for KG.
	{ VENDOR_SAMSUNG, 128, BOARD_CORONA | BOARD_WINCHESTER, REVISION(2), "K4J10324KG-HC14" },
	// The AF parts report revision 0, and BF revision 3.
	{ VENDOR_QIMONDA, 64, BOARD_XENON, REVISION(0), "HYB18H512321AF-13" },
	{ VENDOR_QIMONDA, 64, BOARD_ZEPHYR, REVISION(0), "HYB18H512322AF-13" },
	{ VENDOR_QIMONDA, 64, BOARD_ZEPHYR | BOARD_FALCON, REVISION(3), "HYB18H512321BF-14" },
	// Falcon's CBs single out Qimonda revision 4; Jasper's take 4 and 5.
	{ VENDOR_QIMONDA, 128, BOARD_FALCON | BOARD_JASPER, REVISION(4) | REVISION(5), "HYB18H1G321AF-14" },
	{ VENDOR_HYNIX, 64, BOARD_ZEPHYR | BOARD_FALCON, ANY_REVISION, "HY5RS123235BFP-14" },
	// On Jasper, Hynix revision 4 is the 128 MB part.
	{ VENDOR_HYNIX, 64, BOARD_JASPER, ANY_REVISION & ~REVISION(4), "H5RS5223CFR-14C" },
	{ VENDOR_HYNIX, 128, BOARD_JASPER | BOARD_TRINITY | BOARD_CORONA, REVISION(4), "H5RS1H23MFR-14C" },
	{ VENDOR_ELPIDA, 128, BOARD_TRINITY, ANY_REVISION, "U1032AABG-14-F" },
	// Corona's first CBs take Winbond revision 0 only; later ones add 8, for KB.
	{ VENDOR_WINBOND, 128, BOARD_CORONA, REVISION(0), "W641GG2JB-14" },
	{ VENDOR_WINBOND, 128, BOARD_CORONA | BOARD_WINCHESTER, REVISION(8), "W641GG2KB-14" },
};

// The DVD drive's INQUIRY, 12 00 00 00 24 C0 as the kernel sends it, through the SCSI pass-through control code.
enum {
	IOCTL_SCSI_PASS_THROUGH_DIRECT = 0x4D014,
	OBJ_CASE_INSENSITIVE = 0x40,
	SCSI_INQUIRY = 0x12,
	INQUIRY_BYTES = 36,
	INQUIRY_CONTROL = 0xC0,
	// The kernel takes no sense buffer or one of at least 0x12 bytes.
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
	// The kernel picks code 8 by Corona's GPU and PCI bridge, so its RAM is taken to be Corona's.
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

static uint32_t big_endian16(const uint8_t *bytes)
{
	return (uint32_t)bytes[0] << 8 | bytes[1];
}

static uint32_t big_endian32(const uint8_t *bytes)
{
	return big_endian16(bytes) << 16 | big_endian16(bytes + 2);
}

// A header's bytes at offset in the flash.
static NTSTATUS read_flash(HANDLE flash, uint32_t offset, uint8_t *header)
{
	IO_STATUS_BLOCK io_status = { 0 };
	const uint64_t position = offset;
	NTSTATUS status = NtReadFile(flash, 0, NULL, NULL, &io_status, header, BOOTLOADER_HEADER_BYTES, &position);
	if (NT_SUCCESS(status) && io_status.information != BOOTLOADER_HEADER_BYTES)
		status = STATUS_END_OF_FILE;
	if (!NT_SUCCESS(status))
		xsdk_log_write("hwinfo360: reading the flash at 0x%X failed: 0x%08X", (unsigned)offset, (unsigned)status);
	return status;
}

typedef struct {
	uint32_t magic;
	uint32_t build;
} Bootloader;

// The bootloaders from the flash header's entry on, while they are CBs, SBs or SCs, up to BOOTLOADERS_MAX + 1. A failed
// read past the first only ends the walk.
static NTSTATUS read_bootloaders(Bootloader *found, uint32_t *count)
{
	*count = 0;
	const ANSI_STRING name = { sizeof FLASH_DEVICE - 1, sizeof FLASH_DEVICE, FLASH_DEVICE };
	const OBJECT_ATTRIBUTES attributes = { 0, &name, OBJ_CASE_INSENSITIVE };
	IO_STATUS_BLOCK io_status = { 0 };
	HANDLE flash = 0;
	NTSTATUS status = NtCreateFile(&flash, GENERIC_READ | SYNCHRONIZE, &attributes, &io_status, NULL, 0,
		FILE_SHARE_READ | FILE_SHARE_WRITE, FILE_OPEN, FILE_SYNCHRONOUS_IO_NONALERT);
	if (!NT_SUCCESS(status)) {
		xsdk_log_write("hwinfo360: NtCreateFile(%s) failed: 0x%08X", FLASH_DEVICE, (unsigned)status);
		return status;
	}
	_Alignas(16) uint8_t header[BOOTLOADER_HEADER_BYTES];
	status = read_flash(flash, 0, header);
	uint32_t offset = big_endian32(header + BOOTLOADER_ENTRY);
	if (NT_SUCCESS(status))
		xsdk_log_write("hwinfo360: flash header: magic %04X, build %u, first bootloader at 0x%X",
			(unsigned)big_endian16(header + BOOTLOADER_MAGIC), (unsigned)big_endian16(header + BOOTLOADER_BUILD),
			(unsigned)offset);
	while (NT_SUCCESS(status) && *count <= BOOTLOADERS_MAX) {
		status = read_flash(flash, offset, header);
		if (!NT_SUCCESS(status)) {
			if (*count)
				status = STATUS_SUCCESS;
			break;
		}
		const uint32_t magic = big_endian16(header + BOOTLOADER_MAGIC);
		const uint32_t build = big_endian16(header + BOOTLOADER_BUILD);
		const uint32_t size = big_endian32(header + BOOTLOADER_SIZE);
		xsdk_log_write("hwinfo360: bootloader at 0x%X: magic %04X, build %u, QFE %u, flags %04X, entry 0x%X, size 0x%X",
			(unsigned)offset, (unsigned)magic, (unsigned)build, (unsigned)big_endian16(header + BOOTLOADER_QFE),
			(unsigned)big_endian16(header + BOOTLOADER_FLAGS), (unsigned)big_endian32(header + BOOTLOADER_ENTRY),
			(unsigned)size);
		if ((magic != MAGIC_CB && magic != MAGIC_SB && magic != MAGIC_SC) || size == 0)
			break;
		found[(*count)++] = (Bootloader){ magic, build };
		offset += (size + BOOTLOADER_ALIGN_MASK) & ~(uint32_t)BOOTLOADER_ALIGN_MASK;
	}
	(void)NtClose(flash);
	return status;
}

// The kind's letter in layouts, and its name.
static char bootloader_kind(uint32_t magic)
{
	return magic == MAGIC_CB ? 'C' : magic == MAGIC_SB ? 'B' : 'S';
}

static const char *bootloader_kind_name(uint32_t magic)
{
	return magic == MAGIC_CB ? "CB" : magic == MAGIC_SB ? "SB" : "SC";
}

static Hwinit find_hwinit(uint32_t magic, uint32_t build)
{
	for (size_t i = 0; i < sizeof hwinit_builds / sizeof hwinit_builds[0]; i++)
		if (hwinit_builds[i].magic == magic && build >= hwinit_builds[i].first && build <= hwinit_builds[i].last)
			return hwinit_builds[i].hwinit;
	return HWINIT_UNKNOWN;
}

// The bootloaders' builds by their names, "CB_A: 9188, CB_B: 16128", and what the hwinit of the last leaves.
static Hwinit describe_bootloaders(Screen *screen)
{
	xsdk_log_write("hwinfo360: XboxHardwareInfo bootloader magic %04X, flags %04X",
		(unsigned)XboxHardwareInfo->bootloader_magic, (unsigned)XboxHardwareInfo->bootloader_flags);
	Bootloader found[BOOTLOADERS_MAX + 1];
	uint32_t count = 0;
	const NTSTATUS status = read_bootloaders(found, &count);
	char kinds[BOOTLOADERS_MAX + 2] = "";
	for (uint32_t i = 0; i < count; i++)
		kinds[i] = bootloader_kind(found[i].magic);
	const char *const *names = NULL;
	for (size_t i = 0; i < sizeof layouts / sizeof layouts[0]; i++)
		if (!strcmp(kinds, layouts[i].kinds))
			names = layouts[i].names;
	check("the flash's bootloaders are a single CB, a split CB, RGH3, a devkit's, XDKBuild or RGH3 XDKBuild",
		NT_SUCCESS(status) && names);
	if (!NT_SUCCESS(status)) {
		add_line(screen, BODY_SCALE, BAD_ARGB, "Bootloaders: flash not read (0x%08X)", (unsigned)status);
		return HWINIT_UNKNOWN;
	}
	char line[LINE_BYTES] = "";
	for (uint32_t i = 0; i < count; i++)
		if (names)
			append(line, sizeof line, "%s%s: %u", i ? ", " : "", names[i], (unsigned)found[i].build);
		else
			append(line, sizeof line, "%s%s %u", i ? ", " : "", bootloader_kind_name(found[i].magic),
				(unsigned)found[i].build);
	if (!names) {
		if (count)
			add_line(screen, BODY_SCALE, BAD_ARGB, "Bootloaders: %s, layout not known", line);
		else
			add_line(screen, BODY_SCALE, BAD_ARGB, "Bootloaders: none found");
		return HWINIT_UNKNOWN;
	}
	add_line(screen, BODY_SCALE, WHITE_ARGB, "%s", line);
	const Bootloader *const last = &found[count - 1];
	const Hwinit hwinit = find_hwinit(last->magic, last->build);
	xsdk_log_write("hwinfo360: hwinit is %s %u's: %s", names[count - 1], (unsigned)last->build,
		hwinit_descriptions[hwinit]);
	return hwinit;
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

// Whether the GPU is the one the kernel picks this board code by. It picks codes 0 and 1 by other parts.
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

typedef struct {
	// The vendor ID and revision hwinit kept in its summary...
	bool kept;
	uint32_t vendor;
	uint32_t revision;
	// ...or, from register 0x14, the revisions each vendor's chips may have, none for a vendor it rules out.
	uint16_t revisions[16];
	// GPU register 0x14 as read, when it was.
	bool emrs_read;
	uint32_t emrs;
} RamFound;

typedef enum {
	RAM_FOUND,
	// hwinit didn't choose by vendor: Xenon's CBs with PCI device 1 at revision 0.
	RAM_NOT_CHOSEN,
	// hwinit left what it doesn't leave, or nothing where it leaves something.
	RAM_WRONG,
} RamTold;

// The board's parts that fit what was found. With a summary, that's the vendor's parts that can report its revision,
// or all the vendor's parts if none can; *revision_fits says which.
static uint32_t matching_parts(const RamFound *ram, uint32_t board, const RamPart **found, bool *revision_fits)
{
	const uint32_t boards = board_mask(board);
	uint32_t count = 0;
	for (size_t i = 0; i < sizeof ram_parts / sizeof ram_parts[0] && count < PARTS_MAX; i++) {
		const RamPart *const part = &ram_parts[i];
		const bool vendor_fits = ram->kept ? part->vendor == ram->vendor : ram->revisions[part->vendor] != 0;
		if (vendor_fits && part->boards & boards)
			found[count++] = part;
	}
	uint32_t narrowed = 0;
	for (uint32_t i = 0; i < count; i++) {
		const uint32_t revisions = ram->kept ? REVISION(ram->revision) : ram->revisions[found[i]->vendor];
		if (found[i]->revisions & revisions)
			found[narrowed++] = found[i];
	}
	*revision_fits = narrowed > 0;
	return ram->kept && !narrowed ? count : narrowed;
}

// Every part the board shipped with, of any vendor; found has room for all of ram_parts.
static uint32_t board_parts(uint32_t board, const RamPart **found)
{
	const uint32_t boards = board_mask(board);
	uint32_t count = 0;
	for (size_t i = 0; i < sizeof ram_parts / sizeof ram_parts[0]; i++)
		if (ram_parts[i].boards & boards)
			found[count++] = &ram_parts[i];
	return count;
}

// How many chips of chip_mb make up total_mb, rounded as MmQueryStatistics can come up short: 4 or 8, or 0 for neither.
static uint32_t chips_in(uint32_t total_mb, uint32_t chip_mb)
{
	const uint32_t chips = (total_mb + chip_mb / 2) / chip_mb;
	return chips == 4 || chips == 8 ? chips : 0;
}

// "4x128MB", or "8x64MB or 4x128MB" when more than one chip size fits the total; "Unknown Chip Config" when none does.
static void describe_chips(char *text, size_t bytes, uint32_t total_mb, const RamPart *const *parts, uint32_t count)
{
	text[0] = 0;
	for (uint32_t i = 0; i < count; i++) {
		bool seen = false;
		for (uint32_t j = 0; j < i; j++)
			seen = seen || parts[j]->chip_mb == parts[i]->chip_mb;
		const uint32_t chips = chips_in(total_mb, parts[i]->chip_mb);
		if (seen || !chips)
			continue;
		append(text, bytes, "%s%ux%uMB", text[0] ? " or " : "", (unsigned)chips, (unsigned)parts[i]->chip_mb);
	}
	if (!text[0])
		append(text, bytes, "Unknown Chip Config");
}

// One part as it is; several as "K4J10324[QD/KE/KG]-HC14", or in full split by slashes when they share too little.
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

static bool xenon_hwinit(Hwinit hwinit)
{
	return hwinit == HWINIT_XENON_08 || hwinit == HWINIT_XENON_0A || hwinit == HWINIT_XENON_B8;
}

// Whether register 0x14 tells the vendor: hwinit leaves no summary, or the bootloader isn't known and the board is a
// Xenon or Zephyr.
static bool emrs_hwinit(Hwinit hwinit, uint32_t board)
{
	return hwinit == HWINIT_UNKNOWN ? board == 0 || board == 1 : hwinit != HWINIT_SUMMARY;
}

// What register 0x14 says of the chips, given the hwinit that chose it; an unknown one could be any of them.
static RamTold emrs_vendors(RamFound *ram, Hwinit hwinit)
{
	// Zeros, so a stub that reads nothing reads as revision 0.
	_Alignas(4) uint8_t header[PCI_HEADER_BYTES] = { 0 };
	HalReadWritePCISpace(PCI_BUS, PCI_HWINIT_DEVICE, 0, 0, header, sizeof header, 0);
	const uint32_t device_revision = header[PCI_REVISION];
	xsdk_log_write("hwinfo360: PCI %u:%u.0 vendor %04X, device %04X, revision %02X", (unsigned)PCI_BUS,
		(unsigned)PCI_HWINIT_DEVICE, (unsigned)little_endian16(header), (unsigned)little_endian16(header + 2),
		(unsigned)device_revision);
	const uint32_t read = read_gpu_register(REGISTER_EMRS, true);
	ram->emrs_read = true;
	ram->emrs = read;
	const uint32_t reversed = __builtin_bswap32(read);
	const bool as_read = (read & EMRS_SHAPE_MASK) == EMRS_SHAPE;
	const bool as_reversed = (reversed & EMRS_SHAPE_MASK) == EMRS_SHAPE;
	xsdk_log_write("hwinfo360: hwinit's extended mode register, GPU register 0x%02X: %08X%s", (unsigned)REGISTER_EMRS,
		(unsigned)read, as_read ? "" : as_reversed ? ", byte-reversed" : "");
	const bool any = hwinit == HWINIT_UNKNOWN;
	const uint32_t vendor_bits = (as_read ? read : as_reversed ? reversed : 0) & EMRS_VENDOR_MASK;
	bool sent = as_read || as_reversed;
	bool chosen = true;
	switch (vendor_bits) {
	case EMRS_QIMONDA_1902:
		sent = sent && (any || hwinit == HWINIT_XENON_08);
		ram->revisions[VENDOR_QIMONDA] = ANY_REVISION;
		break;
	case EMRS_QIMONDA:
		sent = sent &&
			(any || hwinit == HWINIT_XENON_0A || hwinit == HWINIT_ZEPHYR || hwinit == HWINIT_ZEPHYR_REVISION);
		ram->revisions[VENDOR_QIMONDA] = hwinit == HWINIT_ZEPHYR_REVISION ? REVISION(0) : ANY_REVISION;
		break;
	case EMRS_QIMONDA_1940:
		sent = sent && (any || hwinit == HWINIT_XENON_B8);
		ram->revisions[VENDOR_QIMONDA] = ANY_REVISION;
		break;
	case EMRS_HYNIX:
		chosen = !((any || xenon_hwinit(hwinit)) && device_revision == 0);
		if (sent && !chosen)
			xsdk_log_write("hwinfo360: with PCI device 1 at revision 0, Xenon's CBs leave that for any vendor");
		ram->revisions[VENDOR_HYNIX] = ANY_REVISION;
		break;
	case EMRS_OTHER:
		for (uint32_t vendor = 0; vendor < sizeof ram->revisions / sizeof ram->revisions[0]; vendor++)
			ram->revisions[vendor] = ANY_REVISION;
		ram->revisions[VENDOR_HYNIX] = 0;
		ram->revisions[VENDOR_QIMONDA] = any || hwinit == HWINIT_ZEPHYR_REVISION ? ANY_REVISION & ~REVISION(0) : 0;
		break;
	default:
		sent = false;
		break;
	}
	check("register 0x14 holds an extended mode register its hwinit sends", sent);
	return !sent ? RAM_WRONG : chosen ? RAM_FOUND : RAM_NOT_CHOSEN;
}

// The chips' vendor and revision from what hwinit left: the summary in register 0x20 if there is one, or else the
// extended mode register in 0x14.
static RamTold find_vendor(uint32_t board, Hwinit hwinit, uint32_t config, uint32_t summary, RamFound *ram)
{
	const bool emrs_table = emrs_hwinit(hwinit, board);
	ram->kept = true;
	if ((config & SUMMARY_SIGNATURE_MASK) == SUMMARY_SIGNATURE) {
		check("the bootloader that ran hwinit writes the memory summary, or isn't one read",
			hwinit == HWINIT_UNKNOWN || hwinit == HWINIT_SUMMARY);
		ram->vendor = summary >> SUMMARY_VENDOR_SHIFT & NIBBLE;
		ram->revision = summary >> SUMMARY_REVISION_SHIFT & NIBBLE;
		const bool named = summary_shaped(summary) && ram->vendor;
		check("hwinit's memory summary is shaped as its results and names a vendor", named);
		if (named)
			return RAM_FOUND;
	} else {
		xsdk_log_write("hwinfo360: no memory summary from hwinit");
		check("the bootloader that ran hwinit writes no memory summary, or isn't one read and the board is a "
			"Xenon or Zephyr", emrs_table);
	}
	ram->kept = false;
	return emrs_table ? emrs_vendors(ram, hwinit) : RAM_WRONG;
}

static void describe_ram(Screen *screen, uint32_t board, Hwinit hwinit)
{
	// Zeros, so a stub that writes nothing back reads as not reported.
	uint32_t config = 0;
	uint32_t summary = 0;
	HalGetMemoryInformation(&config, &summary);
	xsdk_log_write("hwinfo360: HalGetMemoryInformation gave %08X, %08X", (unsigned)config, (unsigned)summary);
	const uint32_t total_mb = total_ram_mb();
	char size[16] = "?MB";
	if (total_mb)
		(void)snprintf(size, sizeof size, "%uMB", (unsigned)total_mb);

	RamFound ram = { 0 };
	const RamTold told = find_vendor(board, hwinit, config, summary, &ram);
	if (told != RAM_FOUND) {
		// The chips' size still follows from the board's parts.
		const RamPart *parts[sizeof ram_parts / sizeof ram_parts[0]];
		const uint32_t count = board_parts(board, parts);
		char chips[32];
		describe_chips(chips, sizeof chips, total_mb, parts, count);
		add_line(screen, BODY_SCALE, told == RAM_NOT_CHOSEN ? WHITE_ARGB : BAD_ARGB, "RAM: %s %s, part not reported",
			size, chips);
		if (told == RAM_WRONG && ram.emrs_read)
			add_line(screen, BODY_SCALE, GREY_ARGB, "     GPU register 0x%02X gave %08X", (unsigned)REGISTER_EMRS,
				(unsigned)ram.emrs);
		else if (told == RAM_WRONG)
			add_line(screen, BODY_SCALE, GREY_ARGB, "     HalGetMemoryInformation gave %08X %08X", (unsigned)config,
				(unsigned)summary);
		return;
	}
	const RamPart *parts[PARTS_MAX];
	bool revision_fits = false;
	const uint32_t count = matching_parts(&ram, board, parts, &revision_fits);
	check("a part in the table is the RAM's vendor's on this board", count > 0);
	if (ram.kept)
		check("the chips' revision is one the table gives that part", revision_fits);
	// The vendor's name, or when hwinit didn't keep the ID, those of the parts left: "Samsung or Qimonda".
	char vendors[LINE_BYTES] = "";
	uint32_t vendors_named = 0;
	uint32_t named_vendor = 0;
	if (ram.kept) {
		(void)snprintf(vendors, sizeof vendors, "%s", vendor_name(ram.vendor));
	} else {
		for (uint32_t vendor = 0; vendor < sizeof ram.revisions / sizeof ram.revisions[0]; vendor++) {
			bool named = false;
			for (uint32_t i = 0; i < count; i++)
				named = named || parts[i]->vendor == vendor;
			if (named || (!count && ram.revisions[vendor] && vendor_names[vendor])) {
				append(vendors, sizeof vendors, "%s%s", vendors[0] ? " or " : "", vendor_names[vendor]);
				vendors_named++;
				named_vendor = vendor;
			}
		}
	}
	// A single vendor whose hwinit chose by one revision, such as Qimonda's 0.
	const uint32_t chosen_revisions = vendors_named == 1 ? ram.revisions[named_vendor] : 0;
	const bool one_revision = chosen_revisions && !(chosen_revisions & (chosen_revisions - 1));
	if (count) {
		char chips[32];
		char names[LINE_BYTES];
		describe_chips(chips, sizeof chips, total_mb, parts, count);
		describe_parts(names, sizeof names, parts, count);
		add_line(screen, BODY_SCALE, WHITE_ARGB, "RAM: %s %s %s", size, chips, names);
	} else {
		add_line(screen, BODY_SCALE, BAD_ARGB, "RAM: %s, a %s part not in the table", size, vendors);
	}
	if (ram.kept)
		add_line(screen, BODY_SCALE, WHITE_ARGB, "     Vendor: %u (%s) Revision: %u", (unsigned)ram.vendor, vendors,
			(unsigned)ram.revision);
	else if (one_revision)
		add_line(screen, BODY_SCALE, WHITE_ARGB, "     Vendor: %s Revision: %u", vendors,
			(unsigned)__builtin_ctz(chosen_revisions));
	else
		add_line(screen, BODY_SCALE, WHITE_ARGB, "     Vendor: %s Revision: not recorded", vendors);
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

// The reply's vendor, product and revision: "HL-DT-ST DVD-ROM GDR3120L 0047".
static void describe_inquiry(char *text, size_t bytes, const uint8_t *reply)
{
	char vendor[INQUIRY_VENDOR_BYTES + 1];
	char product[INQUIRY_PRODUCT_BYTES + 1];
	char revision[INQUIRY_REVISION_BYTES + 1];
	inquiry_field(vendor, reply + INQUIRY_VENDOR, INQUIRY_VENDOR_BYTES);
	inquiry_field(product, reply + INQUIRY_PRODUCT, INQUIRY_PRODUCT_BYTES);
	inquiry_field(revision, reply + INQUIRY_REVISION, INQUIRY_REVISION_BYTES);
	(void)snprintf(text, bytes, "%s %s %s", vendor, product, revision);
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
	char drive[LINE_BYTES];
	describe_inquiry(drive, sizeof drive, reply);
	add_line(screen, BODY_SCALE, WHITE_ARGB, "DVD: %s", drive);
	check("the DVD drive answered INQUIRY as a CD/DVD device",
		(reply[0] & INQUIRY_DEVICE_TYPE_MASK) == DEVICE_TYPE_CD_DVD);
}

// The line's scale at the display's width, made smaller until every line of that scale fits.
static uint32_t fitted_scale(const Screen *screen, uint32_t scale, uint32_t width, uint32_t room)
{
	uint32_t fitted = display_scale(scale, width);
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

// Draws the lines scaled to the display, leaving bottom pixels clear above the bottom margin. The gaps between lines
// shrink if they wouldn't fit otherwise.
static void draw_lines(const Screen *screen, uint32_t width, uint32_t height, uint32_t bottom)
{
	const int32_t margin = (int32_t)(width / MARGIN_FRACTION);
	const uint32_t room = width - 2 * (uint32_t)margin;
	const uint32_t top = height / MARGIN_FRACTION;
	uint32_t scales[LINES];
	uint32_t tall = 0;
	for (uint32_t i = 0; i < screen->count; i++) {
		scales[i] = fitted_scale(screen, screen->scale[i], width, room);
		tall += scales[i] * XSDK_TEXT_CELL_HEIGHT;
	}
	uint32_t gap = LINE_GAP_PIXELS;
	const uint32_t space = height - 2 * top - bottom;
	if (screen->count > 1 && tall + gap * (screen->count - 1) > space)
		gap = tall < space ? (space - tall) / (screen->count - 1) : 0;
	int32_t y = (int32_t)top;
	for (uint32_t i = 0; i < screen->count; i++) {
		xsdk_text_draw(margin, y, scales[i], screen->argb[i], screen->text[i]);
		y += (int32_t)(scales[i] * XSDK_TEXT_CELL_HEIGHT + gap);
	}
}

// The controls along the bottom: LB's page at the left, B/Back in the middle, RB's page at the right.
static void draw_controls(Page page, uint32_t width, uint32_t height)
{
	const uint32_t scale = display_scale(CONTROLS_SCALE, width);
	const int32_t margin = (int32_t)(width / MARGIN_FRACTION);
	const int32_t y = (int32_t)(height - height / MARGIN_FRACTION - scale * XSDK_TEXT_CELL_HEIGHT);
	char left[LINE_BYTES];
	char right[LINE_BYTES];
	(void)snprintf(left, sizeof left, "LB: %s", page_names[page_left(page)]);
	(void)snprintf(right, sizeof right, "RB: %s", page_names[page_right(page)]);
	static const char middle[] = "B/Back: Exit";
	uint32_t text_width = 0;
	uint32_t text_height = 0;
	xsdk_text_draw(margin, y, scale, GREY_ARGB, left);
	xsdk_text_measure(middle, scale, &text_width, &text_height);
	xsdk_text_draw((int32_t)(width - text_width) / 2, y, scale, GREY_ARGB, middle);
	xsdk_text_measure(right, scale, &text_width, &text_height);
	xsdk_text_draw((int32_t)width - margin - (int32_t)text_width, y, scale, GREY_ARGB, right);
}

// Starts the next frame, the display its target; false if no frame came.
static bool begin_frame(uint32_t *address, uint32_t width, uint32_t height)
{
	const NTSTATUS status = xsdk_present_begin(address, BEGIN_TIMEOUT_MS);
	if (!NT_SUCCESS(status)) {
		xsdk_log_write("hwinfo360: xsdk_present_begin failed: 0x%08X", (unsigned)status);
		return false;
	}
	xsdk_gpu_set_target(width, height);
	return true;
}

static void end_frame(uint32_t address, uint32_t width, uint32_t height)
{
	// The resolve copies eDRAM into the front buffer, then clears eDRAM for the next frame.
	xsdk_gpu_resolve(address, width, height, CLEAR_ARGB);
	xsdk_present_end();
}

// Draws the page and its controls into the next frame; false if no frame came.
static bool present_page(Page page, const Screen *screen, const Temperatures *temperatures, uint32_t width,
	uint32_t height)
{
	uint32_t address;
	if (!begin_frame(&address, width, height))
		return false;
	switch (page) {
	case PAGE_RAM_TEST:
	case PAGE_DETAILS:
	case PAGE_INFO:
		draw_lines(screen, width, height,
			display_scale(CONTROLS_SCALE, width) * XSDK_TEXT_CELL_HEIGHT + LINE_GAP_PIXELS);
		break;
	case PAGE_TEMPERATURES:
		draw_temperatures(temperatures, width, height);
		break;
	case PAGES:
		break;
	}
	draw_controls(page, width, height);
	end_frame(address, width, height);
	return true;
}

// The page loop. LB and RB turn the pages, B or Back exits, and A on the RAM test's page runs the test. A button counts
// once, when it goes down. The Details page is read the first time it's shown; the temperatures page asks the SMC as
// it turns up, then TEMPERATURE_READS_PER_SECOND times a second.
static void run(const Screen *info, uint32_t width, uint32_t height)
{
	static Screen ram;
	static Screen running;
	static Screen details;
	static Temperatures temperatures;
	ram_test_ready(&ram);
	Page page = PAGE_INFO;
	bool details_read = false;
	bool read_due = true;
	uint32_t read_at = 0;
	uint32_t runs = 0;
	uint32_t held = 0;
	for (;;) {
		INPUT_STATE input = { 0 };
		const uint32_t buttons = XamInputGetState(0, 0, &input) == ERROR_SUCCESS ? input.gamepad.buttons : 0;
		const uint32_t pressed = buttons & ~held;
		held = buttons;
		if (pressed & (INPUT_GAMEPAD_B | INPUT_GAMEPAD_BACK))
			return;
		const Page before = page;
		if (pressed & INPUT_GAMEPAD_LEFT_SHOULDER)
			page = page_left(page);
		if (pressed & INPUT_GAMEPAD_RIGHT_SHOULDER)
			page = page_right(page);
		read_due = read_due || page != before;
		if (page == PAGE_RAM_TEST && page == before && pressed & INPUT_GAMEPAD_A) {
			runs++;
			ram_test_running(&running, runs);
			if (!present_page(page, &running, &temperatures, width, height))
				return;
			ram_test(&ram, runs);
		}
		if (page == PAGE_DETAILS && !details_read) {
			read_details(&details);
			details_read = true;
		}
		// The time base's low word wraps every 86 s; a page change sets read_due, so a long absence still reads at once.
		if (page == PAGE_TEMPERATURES &&
			(read_due || time_base() - read_at >= TIME_BASE_HZ / TEMPERATURE_READS_PER_SECOND)) {
			read_temperatures(&temperatures);
			read_at = time_base();
			read_due = false;
		}
		const Screen *const lines = page == PAGE_RAM_TEST ? &ram : page == PAGE_DETAILS ? &details : info;
		if (!present_page(page, lines, &temperatures, width, height))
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
	xsdk_log_write("hwinfo360: the display is %ux%u; press LB or RB to turn the pages, A on the RAM test's to run it, B "
				   "or Back to end",
		(unsigned)width, (unsigned)height);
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
	const Hwinit hwinit = describe_bootloaders(&screen);
	describe_cpu(&screen);
	describe_gpu(&screen, board);
	describe_ram(&screen, board, hwinit);
	describe_dvd(&screen);
	xsdk_log_write("checks: %u passed, %u failed", (unsigned)passed_count, (unsigned)failed_count);
	return show(&screen);
}
