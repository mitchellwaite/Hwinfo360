# Hwinfo360

A tool to print information about the hardware in an Xbox 360, with a second screen that reads the memory
controller's settings and times RAM. It's an [xsdk](https://github.com/xenosworks/xsdk) title for RGH consoles: it asks
the running kernel (17559) what it knows, draws it on screen, and writes it to `hwinfo360.log` beside the `.xex`. X
opens the RAM test, and B or Back exits.

```
Hwinfo360

Board: Winchester
CPU: Oban (0x710A00)
GPU: Oban (0x5851)
RAM: 512MB 4x128MB K4J10324KG-HC14
     Vendor: 1 (Samsung) Revision: 2
DVD: HL-DT-ST DVD-ROM GDR3120L 0047

Press X for a RAM test, B or Back to exit.
```

```
RAM test (run 1)
Time base 49.875 MHz; a cached load times as <time>
4KB   read <time> (<rate>MB/s), first word <time>
64KB  read <time> (<rate>MB/s), first word <time>
Write+flush 4KB <time>, 64KB <time> (<rate>MB/s)
One line: last word <time>, dirty write-back <time>
Chained fills: <time> each in 64KB, <time> in 4MB
Row conflict: <time> at <distance> apart, best <time> at <distance>
Press A to run the test again, B to go back.
```

(Examples of the layout, not a real console's output.)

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

### DVD

The drive's answer to SCSI INQUIRY. The title sends it as the kernel's `SataCdRomInitialize` does at boot
(`12 00 00 00 24 C0`), through the CD-ROM driver's pass-through control code `0x4D014` on `\Device\CdRom0`, as
DvdPairTool does. The line is the vendor, product and revision fields (bytes 8-15, 16-31 and 32-35) without their
trailing spaces. The kernel doesn't export the reply it got at boot, and none of the driver's control codes traced in
`SataCdRomDeviceControl` hands it back.

## The RAM test

X on the information screen runs the RAM test and shows its timings on a second screen; the memory controller's and
clocks' settings go to the log. A runs it all again, and B or Back goes back to the information screen. B and Back
follow the dashboard's convention on both screens: on the information screen they end the title.

### Memory controller and clocks

The test reads these straight from the GPU's registers, at `0x7FC80000` plus the offset, with `lwbrx`, as the kernel
reads them (`HalpCaptureMemoryInitializeState`, `0x80069D00`). hwinit addresses the same registers at `0xE4000000`,
the base it gives the GPU. What each one is comes from CB_B 16128's hwinit script; the `@` numbers are instruction
indexes in it. Nothing public describes these registers' fields, so the log has them raw.

| Registers | What hwinit does with them |
|---|---|
| `0x10`, `0x14` | Keeps copies of the last two mode-register values it sent the RAM (@03A9, @03A5) |
| `0x1C`, `0x20` | The values `HalGetMemoryInformation` hands back the kernel's copies of; a check compares them |
| `0x24` | Its error code. It clears it to 0 (@08E9) and writes codes ending in `9A` when a step fails: `0x0010109A` when it doesn't know the RAM's vendor or revision, `0x0011119A` to `0x0016169A` for others. The log calls 0 no error |
| `0x2C` | A byte the SMC gives it (command `0x12`, @005D). Bits 4-6 pick PLL `0x248`'s value from an 8-entry table (@00AA), and bits 0-3 PLL `0x28C`'s from a 16-entry one (@02E6) |
| `0x18`, `0x28` | Used during training; the kernel copies them with the rest |
| `0x1600`-`0x161C` | Not written by hwinit; the kernel copies them at boot as part of the memory's initial state |
| `0x248`/`0x210`, `0x28C`/`0x284`, `0x218`/`0x244` | Three PLLs, each a control and a divider register, set by its routine at @0D05. It sets `0x28C` again after training, from the SMC's setting, just before the final timings, so it's likely the memory clock |
| `0x1A4`, `0x208`, `0x288`, `0x2A4`, `0x2800`, `0x2804` | Others it sets memory up with |
| `0x2004`-`0x20C8`, `0x2104`-`0x21C8` | The memory controller's two channels; it writes each setting to both. The log has each channel's 13 it gives set values (`0x04`-`0x28`, `0x6C`, `0x94`, `0xC8`) and 10 it works out by training (`0x80`-`0xA4`, `0xC0`, `0xC4`) |

The title never reads a channel's command (`0x00`), mode-register (`0x2C`) or data (`0x30`, `0x34`) registers, nor
`0x15E0`-`0x15F0`, which hwinit uses as a lock.

CB_B 16128 ends by writing these to both channels (@0381-@039B), so a console that booted it should have them:

| `0x08` | `0x0C` | `0x10` | `0x14` | `0x18` | `0x1C` | `0x20` | `0x24` | `0x6C` | `0x94` | `0xC8` |
|---|---|---|---|---|---|---|---|---|---|---|
| `80` | `20988088` | `7A` | `00106514` | `1` | `0128D87B` | `03820EDB` | `0C97914B` | `30` | `25` | `00210414` |

`0x04` comes from the same table entry as PLL `0x28C`'s value (`0x04113202` to `0x04163202`), with flag bits added.

Nothing catches a trap: a register read that traps ends the title. On the test's first run the log names each
register just before reading it, so the log's last line says which one it was.

### Timings

The times come from the time base, which runs at 49.875 MHz, about 20ns a tick (xsdk's `docs/HARDWARE.md`). An
`isync` before each read of it holds it until everything before has run. Where a load is timed, a `twi` on the loaded
value and an `isync` hold the second read until the value has arrived, as Linux's PowerPC `readl` does. Flushed means
`dcbf` on each 128-byte line, then `sync`: written back to RAM if dirty, and in neither cache.

The line above the times says what a load from the cache times as: the cost of the timing itself, which every
single-load time includes.

| Line | What it times |
|---|---|
| `4KB`, `64KB` read | A 4KB page, and 64KB in one 64KB page (`MmAllocatePhysicalMemoryEx`, with `MEM_LARGE_PAGES` for the 64KB), flushed, then every word loaded and summed. The median of 15 runs, and MB/s |
| first word | One load of the block's first word, its line flushed first: the wait for RAM's first response to a line fill |
| Write+flush | Storing a new word at every address of the flushed block, then flushing it. The stores miss the caches, so it takes in reading each line in for them as well as writing it out. The median of 15 runs |
| One line: last word | As first word, for the line's last word, byte 124. If RAM sends the word asked for first, the two match |
| dirty write-back | A line in the cache, dirtied by storing back the word it holds, then `dcbf` and `sync`: until the write-back is done |
| Chained fills | 512 lines linked into one loop in a random order, each line's first word holding the next one's offset, so each load waits for the one before. Flushed, then followed round once; the median of 15 runs, over 512. "In 64KB" links every line of 64KB; "in 4MB" one line in each 8KB of a 4MB block of 64KB pages |
| Row conflict | Two loads, both flushed first, and the time of the second, which starts as soon as the first arrives. The second is 128B to 2MB beyond the first, in 15 steps. A load into another row of the bank the first load opened has to wait for that row to close and its own to open, so it's slower than one into an open row. The line shows the slowest distance and the fastest; the log has all 15 |

A single-load time is the mean of the middle half of 64 samples: an interrupt in a few of them doesn't move it, and
since a load starts anywhere within a tick, it's finer than one tick.

The test checks its data as well. Each block gets a different word at every address, and a new pattern each run;
each run's sum, and every word after the last run, must match what was written, and every chain must come back round
to where it started. If one doesn't, a red line says which test read back wrong; if they all do, the screen says
nothing about it.

What the numbers don't separate out:

- The GPU keeps reading the front buffer for the display, and the title draws its frames, so other traffic shares
  the memory controller during the test. The medians and trimmed means keep most of it out.
- The 4MB chain and the longer distances span many 64KB pages, so some of those loads may also miss the CPU's
  translation caches.
- How the controller maps addresses to channels, banks and rows isn't known, so the test finds which distance is
  slowest rather than assuming one. If the controller closes each row after use, every distance times about the same.
- The reads are plain 32-bit loads on Xenon's in-order core, with no prefetching: what simple code gets from RAM,
  not its peak bandwidth.

## The log

The log has every value the title read: the hardware flags, the PCI header, the two memory values, and the lines
on screen. The information screen makes ten checks, each a PASS or FAIL line:

- the board code is one 17559 sets;
- the PVR is in the CPU table;
- the GPU's PCI vendor is Microsoft's, its device is in the GPU table, and it's the GPU the kernel picked the board by;
- `MmQueryStatistics` counts 512 MB;
- the memory summary has only bits hwinit sets;
- a part in the table is the vendor's on this board, and the chips' revision is one the table gives it;
- the DVD drive answered INQUIRY as a CD/DVD device.

Each run of the RAM test logs the memory controller's and clocks' registers, its screen, each block's times in
nanoseconds with its physical address, and the second load's time at all 15 distances. It makes four more checks:

- direct reads of registers `0x1C` and `0x20` give what `HalGetMemoryInformation` does, which also shows the
  register reads work;
- the 4KB and the 64KB block each read back what was written, every run;
- the chains came back round to where they started, every run.

Then it logs the run's counts.
