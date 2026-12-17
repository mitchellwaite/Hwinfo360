# Hwinfo360

A tool to print information about the hardware in an Xbox 360, and test how fast its RAM reads back. It's an
[xsdk](https://github.com/xenosworks/xsdk) title for RGH consoles: it asks the running kernel (17559) what it knows,
times reads from RAM, draws it all on screen, and writes it to `hwinfo360.log` beside the `.xex`. Back exits.

```
Hwinfo360

Board: Winchester
CPU: Oban (0x710A00)
GPU: Oban (0x5851)
RAM: 512MB 4x128MB K4J10324KG-HC14
     Vendor: 1 (Samsung) Revision: 2
DVD: HL-DT-ST DVD-ROM GDR3120L 0047
RAM test: 4KB  read <time> (<rate>MB/s), latency <time>
          64KB read <time> (<rate>MB/s), latency <time>
          Data read back right
```

(An example of the layout, not a real console's output.)

## Building

In WSL Debian, with xsdk built at `~/xsdk` and its toolchain at `~/xsdk-gcc`:

```
cmake -S . -B build -G Ninja -DCMAKE_TOOLCHAIN_FILE=$HOME/xsdk/cmake/xsdk.cmake -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build
```

That makes `build/hwinfo360.xex`. Copy it to the console over FTP and launch it from the dashboard.

## Where each line comes from

Worked out from IDA databases of kernel 17559 and the decrypted CB_Bs xeBuild ships, with the hwinit script
disassembled by `hwinit_dis.py`. Addresses are 17559's.

The title imports three exports that xsdk's import table doesn't list, through xsdk's own `tools/gen_imports.py` and
`imports.txt`: `HalReadWritePCISpace` (ordinal 37), `XboxHardwareInfo` (342, a variable) and
`HalGetMemoryInformation` (684).

### Board

`XboxHardwareInfo->Flags >> 28`. `VdDetectSystemType` (`0x8015EB40`, called from `HalInitializeSystemPhase1`) picks
the code:

| Code | When | Name |
|---|---|---|
| 0 | the video encoder's version is below 0x11 (ANA) | Xenon |
| 1 | HANA, and the CPU's PVR is 0x710200 or 0x710300 | Zephyr |
| 2 | GPU device 0x5821 | Falcon |
| 3 | GPU device 0x5831 | Jasper |
| 4 | GPU device 0x5841, PCI bridge revision below 0x70 | Trinity |
| 5 | GPU device 0x5841, bridge 0x70 or above, bit 2 of the halfword at `0x8E038608` clear | Corona |
| 8 | the same, with that bit set | (unknown) |
| 6 | any other GPU | Winchester |

The names are DashLaunch's (`xkelib/kernel/console_type.h`). The kernel can't tell Jasper from Tonasket, Corona from
Waitsburg or Stingray, or Winchester from Barracuda, so neither can the title. Code 8 has no name there; the title
shows it as "unknown (code 8)". As the kernel picks it by Corona's GPU and PCI bridge, the title looks its RAM up as
Corona's.

### CPU

The PVR, read with `mfpvr` as `VdDetectSystemType` reads it:

| PVR | CPU |
|---|---|
| 0x710100 | DD1 |
| 0x710200 | DD2 |
| 0x710300 | DD3 |
| 0x710500 | Loki |
| 0x710800 | Vejle |
| 0x710A00 | Oban |

Any other PVR shows as "unknown".

### GPU

The PCI device ID of bus 0, device 2, read with `HalReadWritePCISpace` as `VdDetectSystemType` reads it (vendor
0x1414, Microsoft's; the log also has the revision):

| Device | Shown as | What it is |
|---|---|---|
| 0x5811 | Xenos C1 | C1 (Y1) |
| 0x5821 | Xenos C2 | C2 (Y2 and Rhea) |
| 0x5831 | Gunga | Gunga (Zeus and Kronos) |
| 0x5841 | Vejle | Vejle's integrated GPU |
| 0x5851 | Oban | Oban's integrated GPU |

### RAM

- **Size:** `MmQueryStatistics`' count of physical pages.
- **Vendor and revision:** `HalGetMemoryInformation` (`0x80069DF0`) returns the kernel's boot-time copies of GPU
  registers `0x1C` and `0x20` (`HalpCaptureMemoryInitializeState`, `0x80069D00`). CB_B's hwinit gets the vendor by
  sending each GDDR3 chip an EMRS with the vendor-ID bit set (`0x0620C48D` into the memory controller's command
  register) and reading back what the chips drive. The chips it reads must agree. It then packs the result into register
  `0x20`: bits 8-11 the vendor ID, bits 12-15 the revision, and in bits 0-2 flags it uses to set up the memory
  controller (CB_B 16128 hwinit `@0150`-`@0236` and `@090B`-`@0924`). The flags mean different things in different
  CB_Bs, so the title only logs them. Vendor IDs are JEDEC's GDDR3 codes as AMD's `atombios.h` lists them: 1 Samsung,
  2 Qimonda, 3 Elpida, 6 Hynix, 8 Winbond.
- **Chips and part:** nothing the kernel keeps says which part, or how big the chips are. The title takes the vendor's
  parts that the board the kernel reports shipped with, then keeps the ones that can report the chips' revision. If
  none can, it keeps them all, and the log's revision check fails. Where more than one part is left, it shows all of
  them, as `W641GG2[J/K]B-14`.

What each board shipped with, from the user. Tonasket uses Jasper's CB_B and only the 4x128MB parts. Waitsburg and
Stingray use Corona's 13121 or 13182, and Barracuda uses Winchester's 16128.

| Board (as the kernel counts it) | Parts |
|---|---|
| Xenon | 8x64MB Qimonda HYB18H512321AF-13; 8x64MB Samsung K4J52324QC-BC14 |
| Zephyr | 8x64MB Hynix HY5RS123235BFP-14; 8x64MB Qimonda HYB18H512322AF-13 or HYB18H512321BF-14; 8x64MB Samsung K4J52324QE-BC14 |
| Falcon | 8x64MB Hynix HY5RS123235BFP-14; 8x64MB Qimonda HYB18H512321BF-14; 4x128MB Qimonda HYB18H1G321AF-14 |
| Jasper, Tonasket | 8x64MB Hynix H5RS5223CFR-14C; 4x128MB Hynix H5RS1H23MFR-14C; 4x128MB Qimonda HYB18H1G321AF-14; 4x128MB Samsung K4J10324QD-HC14 |
| Trinity | 4x128MB Elpida U1032AABG-14-F; 4x128MB Hynix H5RS1H23MFR-14C; 4x128MB Samsung K4J10324KE-HC14 |
| Corona, Waitsburg, Stingray | 4x128MB Hynix H5RS1H23MFR-14C; 4x128MB Samsung K4J10324KE-HC14 or K4J10324KG-HC14; 4x128MB Winbond W641GG2JB-14 or W641GG2KB-14 |
| Winchester, Barracuda | 4x128MB Samsung K4J10324KG-HC14; 4x128MB Winbond W641GG2KB-14 |

Corona itself had KE and JB, Waitsburg added KG, and Stingray had KG and KB. The kernel calls all three Corona.

#### Revisions

No datasheet has been checked yet. Apart from Qimonda's 512 Mbit parts, which the user gave, the revisions below are
worked out from which ones each board's CB_B takes, read from the decrypted CB_Bs xeBuild ships:

| CB_B | Samsung | Qimonda | Hynix | Winbond | Other vendors |
|---|---|---|---|---|---|
| Xenon 1888–1942 | not checked | not checked | not checked | — | not checked |
| Zephyr 4569–4580 | default timing | 0 and 3 get their own timing | own timing | — | default timing |
| Falcon 5771–5774 | 4 singled out | 4 singled out | any | — | taken |
| Jasper 6751–6754 | 1, 4 | 4, 5 | 4 singled out, others taken | — | taken |
| Trinity 9188–9231 | 1, 4 | 5 | 4, 1, 2 | — | error |
| Corona 13121–13181 | 1, 2, 4 | 5 | 4, 1, 2 | 0 | error |
| 13182, 16128 | 1, 2, 4 | 5 | 4, 1, 2 | 0, 8 | error |

"Error" means the CB_B records `0x0010109A` in GPU register `0x24` and carries on. From that:

| Part | Revision | Why |
|---|---|---|
| Winbond W641GG2JB-14 | 0 | Corona's 13121 takes only 0, and Corona shipped JB |
| Winbond W641GG2KB-14 | 8 | 13182 adds 8 for KB (the user), and Barracuda's 16128 has it |
| Samsung K4J10324KG-HC14 | 2 | Corona's CB_Bs add 2, and KG is the Samsung part that came with them |
| Samsung K4J10324QD-HC14, K4J10324KE-HC14 | 1 or 4 | Jasper's and Trinity's CB_Bs take only 1 and 4 |
| Qimonda HYB18H512321AF-13, HYB18H512322AF-13 | 0 | The user; Zephyr's CB_Bs give 0 its own timing |
| Qimonda HYB18H512321BF-14 | 3 | The user; Zephyr's CB_Bs give 3 the same timing as 0 |
| Qimonda HYB18H1G321AF-14 | 4 or 5 | Falcon's CB_B singles out 4; Jasper's, whose only Qimonda part it is, takes 4 and 5 |
| Hynix H5RS1H23MFR-14C | 4 | Jasper's CB_B singles out 4, as it does every 128MB part it takes |

If the inferred revisions hold, the title can tell every board's parts apart. Trinity's CB_Bs don't take Elpida
(vendor 3) at all, so an Elpida Trinity boots with that error recorded, unless its chips give another vendor ID.

### RAM test

The title tests two blocks of RAM: one 4KB page, and 64KB in one 64KB page (`MmAllocatePhysicalMemoryEx` with
`MEM_LARGE_PAGES`). It fills each with a word that differs at every address, then runs 15 times:

1. **Flush:** `dcbf` over every 128-byte line, then `sync`, so the data is in RAM and in neither cache.
2. **Latency:** the time base, one load of the block's first word, then the time base again. A `twi` on the loaded
   word and an `isync` hold the second read until the word has arrived, as Linux's PowerPC `readl` does. This is the
   wait for RAM's first response.
3. **Flush** again.
4. **Read:** the time to load every word of the block, summing them so that no load can be skipped, up to the last
   load's arrival.

The screen shows the median of the 15 runs, and the read time as MB/s. The test also checks that every run's sum,
and every word after the last run, is what was written. The time base runs at 49.875 MHz (xsdk's `docs/HARDWARE.md`),
so times are in steps of about 20ns. The latency line includes the cost of the two time base reads. The log gives the
same load from the cache for comparison, and each run's fastest and slowest times.

The read loop is plain 32-bit loads on Xenon's in-order core, with no prefetching, so it shows what simple code gets
from RAM, not its peak bandwidth.

### DVD

The drive's answer to SCSI INQUIRY. The title sends it as the kernel's `SataCdRomInitialize` does at boot
(`12 00 00 00 24 C0`), through the CD-ROM driver's pass-through control code `0x4D014` on `\Device\CdRom0`, as
DvdPairTool does. The line is the vendor, product and revision fields (bytes 8-15, 16-31 and 32-35) without their
trailing spaces. The kernel doesn't export the reply it got at boot, and none of the driver's control codes traced in
`SataCdRomDeviceControl` hands it back.

## The log

The log has every value the title read: the hardware flags, the PCI header, the two memory values, the RAM test's
times in time base ticks, and the lines on screen. It also has twelve checks, each a PASS or FAIL line:

- the board code is one 17559 sets;
- the PVR is in the CPU table;
- the GPU's PCI vendor is Microsoft's, its device is in the GPU table, and it's the GPU the kernel picked the board by;
- `MmQueryStatistics` counts 512 MB;
- the memory summary has only bits hwinit sets;
- a part in the table is the vendor's on this board, and the chips' revision is one the table gives it;
- the DVD drive answered INQUIRY as a CD/DVD device;
- the RAM test's 4KB and 64KB blocks each read back what was written, in every run.
