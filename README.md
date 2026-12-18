# Hwinfo360

A tool to print information about the hardware in an Xbox 360, with a page that reads the memory controller's
settings and times RAM, and a page of live temperatures. It's an [xsdk](https://github.com/xenosworks/xsdk) title for
RGH consoles: it asks the running kernel (17559) what it knows, reads the bootloaders' headers from the flash, draws it
on screen, and writes it to `hwinfo360.log` beside the `.xex`. It opens on the information page, Main, with the RAM
test's page to its left and the temperatures page to its right. LB and RB turn left and right through the pages,
which go round, and the bottom of each names the pages they turn to. B or Back exits.

```
Hwinfo360

Board: Winchester
CB_A: 9188, CB_B: 16128
CPU: Oban (0x710A00)
GPU: Oban (0x5851)
RAM: 512MB 4x128MB K4J10324KG-HC14
     Vendor: 1 (Samsung) Revision: 2
DVD: HL-DT-ST DVD-ROM GDR3120L 0047


LB: RAM Test                B/Back: Exit                RB: Temperatures
```

```
Hwinfo360 - Temperatures
100 ┐
 80 ┤
 60 ┤  ▄▄▄▄                ▄▄▄▄
 40 ┤  ████      ████      ████
 20 ┤  ████      ████      ████      ████
  0 ┴────────────────────────────────────────
     <value>   <value>   <value>   <value>
       CPU       GPU      eDRAM     Board

LB: Main                    B/Back: Exit                    RB: RAM Test
```

```
Hwinfo360 - RAM Test

Run 1; time base 49.875 MHz, a cached load times as <time>
4KB   read <time> (<rate>MB/s), first word <time>
64KB  read <time> (<rate>MB/s), first word <time>
Write+flush 4KB <time>, 64KB <time> (<rate>MB/s)
One line: last word <time>, dirty write-back <time>
Chained fills: <time> each in 64KB, <time> in 4MB
Row conflict: <time> at <distance> apart, best <time> at <distance>

Press A to perform RAM test

LB: Temperatures            B/Back: Exit            RB: Main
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

Worked out from IDA databases of kernel 17559 and the decrypted CBs and SCs xeBuild ships, with the hwinit script
disassembled by `hwinit_dis.py`. Addresses are 17559's.

The title imports four exports that xsdk's import table doesn't list, through xsdk's own `tools/gen_imports.py` and
`imports.txt`: `HalReadWritePCISpace` (ordinal 37), `HalSendSMCMessage` (41), `XboxHardwareInfo` (342, a variable)
and `HalGetMemoryInformation` (684).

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

### Bootloaders

The title opens `\Device\Flash` for reading (`NtCreateFile` with `FILE_OPEN`, which `SfcxFsdCreate` takes for the
device as a whole, `0x80092510`-`0x80092580`) and reads 16-byte headers, as DashLaunch's `Nand::enumImageType` does
(`usvr/nand.cpp`; the layouts are `xkelib/kernel/keNand.h`'s `BLDR_FLASH` and `BLDR_HEADER`). The flash header at 0
gives the first bootloader's offset at byte 8. Each bootloader's header gives its magic, build, QFE, flags, entry and
size; the next bootloader starts where it ends, rounded up to 16 bytes. The headers are plaintext and the code after
them encrypted, so the builds are all a title can read. The title follows them while they are CBs (`0x4342`), SBs
(`0x5342`) or SCs (`0x5343`), and stops at the first that isn't, the CD or SD that loads the kernel:

| Bootloaders | Image | Line |
|---|---|---|
| CB | single CB | `CB: <build>` |
| CB, CB | split CB | `CB_A: <build>, CB_B: <build>` |
| CB, CB, CB | RGH3 | `CB_A: <build>, CB_X: <build>, CB_B: <build>` |
| SB, SC | devkit | `SB: <build>, SC: <build>` |
| CB, SB, SC | XDKBuild | `CB_A: <build>, SB: <build>, SC: <build>` |
| CB, CB, SB, SC | RGH3 XDKBuild | `CB_A: <build>, CB_X: <build>, SB: <build>, SC: <build>` |

Anything else is a red line with each bootloader's kind and build, and a failed check. The log has every header.

The last of them runs hwinit, the script that sets the RAM up. Single CBs, CB_Bs and SCs carry one; the CB_A
(10918), CB_X (15432) and SBs (10375, 14352) read for this title don't. Retail boards' hwinit differs by build, so the
title looks the last bootloader's build up among those read, and the RAM line takes the place and table its hwinit
leaves the vendor in (see RAM, below):

| Bootloader | Memory summary | `0x14` for Qimonda | Chosen only when PCI device 1's revision isn't 0 |
|---|---|---|---|
| CB 1888, 1940-1942 | no | `0xB8` | yes |
| CB 1897, 1902 | no | `0x08` | yes |
| CB 1903, 1920-1923, 1925-1928 | no | `0x0A` | yes |
| CB 4540, 4559-4562, 4571, 4572 | no | `0x0A` | no |
| CB 4558, 4569, 4574-4580, 5761, 5766 | no | `0x0A` for revision 0, `0x09` for others | no |
| CB 5770-5774, 6712, 6723, 6750-6754, 7373, 7375, 7377, 7378, 8192, 9188, 9230, 9231, 13121, 13180-13182, 16128 | yes | — | — |
| SC 12625, 16547, 17489 | yes | — | — |

Falcon's first CBs, 5761 and 5766, make no summary: theirs is the hwinit of Zephyr's 4558 family.

On a devkit or XDKBuild image the SC carries hwinit, and one SC build carries a different script for each board
family. xeBuild has SC 17489 for Xenon (`0x6750` bytes), for Zephyr, Falcon and Jasper (`0x6540`, "phat") and for
Trinity and Corona (`0x5BF0`, "slim"), and 16547 phat and slim, and 12625 slim. Copies of one build for one family
differ only in the 16 bytes after the header, and 16547's slim script differs from 17489's only in the version it
prints. Every one of them writes the summary as the retail CB_Bs of its day do: `0x00356CA9` with `0x02000000` to
`0x1C`, then the vendor and revision in `0x20` (17489 Xenon `@1972` and `@1987`, phat `@18F0` and `@1905`, slim
`@09BC` and `@09D1`; 12625 `@05FB` and `@0610`). They take the vendor IDs CB_B 5772 takes, 1, 2 and 6, and 16547's
and 17489's slim scripts 8 as well, as 16128 does. So an SC's build doesn't need to say which script it was: whatever
the board, it leaves a summary.

A build not read could be any of the above: the title takes the summary if there is one, and on a Xenon or Zephyr
reads `0x14` with every family's values.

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
- **Chips:** the size above over the part's, rounded to the nearest chip as the count can come up a little short, and
  only ever 4 or 8: 4x64MB on 256 MB, 8x64MB or 4x128MB on 512 MB, 8x128MB on a 1 GB development kit. A part size
  that gives neither is left out; when none gives either, or there's no size, it shows `Unknown Chip Config`.
- **Vendor and revision:** CB_B's hwinit gets the vendor by sending each GDDR3 chip an EMRS with the vendor-ID bit
  set (`0x0620C48D` into the memory controller's command register) and reading back what the chips drive. The chips it
  reads must agree. Vendor IDs are JEDEC's GDDR3 codes as AMD's `atombios.h` lists them: 1 Samsung, 2 Qimonda,
  3 Elpida, 6 Hynix, 8 Winbond. Where hwinit leaves the result depends on the CB_B, not the board, so the title looks
  in two places, newest first:
  1. **The summary, from Falcon's CB_Bs on.** `HalGetMemoryInformation` (`0x80069DF0`) returns the kernel's boot-time
     copies of GPU registers `0x1C` and `0x20` (`HalpCaptureMemoryInitializeState`, `0x80069D00`). These CB_Bs end by
     writing `0x00356CA9` with a flag in the top byte to `0x1C` (5772 `@1591`, 6752 `@159F`, 16128 `@090F`), and in
     `0x20` bits 8-11 the vendor ID, bits 12-15 the revision, and in bits 0-2 flags they set the memory controller up
     by (16128 `@0150`-`@0236` and `@090B`-`@0924`). The flags mean different things in different CB_Bs, so the title
     only logs them. The title takes the summary when `0x1C` has that signature and `0x20` names a vendor.
  2. **The extended mode register, from Xenon's and Zephyr's CBs.** These make no summary: they leave training
     results in `0x1C` and `0x20` (1942 `@09A4`, 4569 `@0F85`, `@09B1`). They do pick one setting by the vendor: the
     extended mode register they send the chips. They keep a copy of it in GPU register `0x14` (1942 `@02D0`, 1928
     `@0E9D`, 4569 `@062A`), which nothing in the kernel writes afterwards. Its low byte, leaving out bit 2, which
     follows register `0x2A4`, is, by the CB's family (see Bootloaders, above):

     | Low byte | Xenon's 1897, 1902 | 1903-1928 | 1888, 1940-1942 | Zephyr's 4540 family | 4558 family |
     |---|---|---|---|---|---|
     | `0x08` | Qimonda | — | — | — | — |
     | `0x0A` | — | Qimonda | — | Qimonda | Qimonda revision 0 |
     | `0xB8` | — | — | Qimonda | — | — |
     | `0xB9` | Hynix | Hynix | Hynix | Hynix | Hynix |
     | `0x09` | any other vendor | any other vendor | any other vendor | any other vendor | any other vendor, and Qimonda's other revisions |

     So the title names every part the board shipped with that the value allows: on a Zephyr, `0x09` gives
     `K4J52324QE-BC14` from a 4540-family CB and `K4J52324QE-BC14 / HYB18H512321BF-14` from a 4558-family one, and
     `0x0A` from a 4558-family CB gives `HYB18H512322AF-13`, revision 0. Xenon's CBs choose by vendor only when PCI
     device 1's revision isn't 0, and leave `0xB9` otherwise: they read it at `0xD0008008` (1942 `@02BE`), which is
     bus 0, device 1, function 0 to 17559's `HalReadWritePCISpace` (`0x8006A564`-`0x8006A584`). The title reads that
     revision with the same import, and doesn't take `0xB9` from a Xenon CB when it's 0. The title reads `0x14` when
     the bootloader's hwinit is one of these, or, its build not read, on a Xenon or Zephyr, with every column's values.
     Where the CB chose by vendor alone, the line says `Revision: not recorded`, and the log's revision check is left
     out. A value the CB doesn't send is a failed check, and the line is red, with the value under it.

     On the user's Zephyr, `0x14` read `0x0D802006`: `0x0620800D` with its bytes reversed. hwinit stores registers in
     the order the kernel reads them, as `0x20` shows: 4569 `@09A4`-`@09B1` make `0x0003002D`, the count from `0x24`
     with the iteration from `0x28`, and `HalGetMemoryInformation` gives that. Nothing in the kernel writes `0x14`, so
     something else stored it again, reversed; what isn't known. The title takes the value in either order, and the
     log says which.

  Register `0x14` is the information screen's only direct register read, and the log names it just before. A Xenon
  or Zephyr running a newer CB_B or an SC leaves a summary, which the title uses. Finding no summary where the
  bootloader's hwinit writes one, or, its build not read, on a later board, is a failed check, and the line is red,
  with what `HalGetMemoryInformation` gave under it.

  Zephyr's CBs (4540-4580, single-stage and CB_B alike) also keep the vendor in bits 0-3 of GPU register `0x15EC`
  and the revision in bits 4-7 (4569 `@0421`-`@0446`), and the later CB_Bs build their summary from it. The title
  doesn't use it: `0x15E0`-`0x15FC` are the GPU's eight scratch registers, `SCRATCH_REG0`-`7` (dword indices
  `0x578`-`0x57F`), and xam's D3D writes them through the command processor. In 17559's xam,
  `FinishExecutingLowPriSubmission` (`0x81851378`) sets `SCRATCH_REG3`, which is `0x15EC`, to 0 after every
  low-priority submission, and `ExecuteLowPriCommandBuffer` (`0x81851A2C`) sets it to the submission's own value. So
  by the time a title runs, the record is gone, and what's left could pass for a vendor. xam doesn't call
  `HalGetMemoryInformation` either, and does nothing with the RAM by board.

  The kernel itself never tells the RAM apart. Nothing in 17559 calls `HalGetMemoryInformation`, nothing reads its
  boot-time copies of `0x10`-`0x2C` but that function, and nothing reads or writes the memory controller's channel
  registers: hwinit sets the RAM up, and the kernel leaves it as it is.
- **Chips and part:** nothing hwinit leaves says which part, or how big the chips are. The title takes the vendor's
  parts that the board the kernel reports shipped with, then keeps the ones that can report the chips' revision. If
  none can, it keeps them all, and the log's revision check fails. Where more than one part is left, it shows all of
  them, as `W641GG2[J/K]B-14`. With no vendor at all, it gives the chip size if all the board's parts share one.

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

## Temperatures

The page to the right of the information page. As it turns up, and twice a second while it shows, the title asks the
SMC for its sensors' readings: `HalSendSMCMessage` (`0x80067F48`) with command `0x07` in a 16-byte message. The 16-byte
reply starts with the command again, then gives the CPU's, GPU's, eDRAM's and board's readings in that order, each a
little-endian 16-bit count of 1/256 °C (DashLaunch's `xkelib/kernel/keSmc.h`, `smc_query_sensor`, and
`dll/tasks/tempbcast.c`).

Each sensor's bar runs from 0 °C at the axis to 100 °C at the top, in 10 rows of the font's block elements, U+2581 to
U+2588, so its height moves in eighths of a row, 1.25 °C; a reading over 100 °C stops at the top. Faint lines mark
every 20 °C. The value below the bar is the reading to a tenth of a degree. A bar is green, and yellow once its value
is over 80 °C for the CPU, 75 °C for the GPU or 78 °C for the eDRAM; the board's stays green. If the reply doesn't
start with `0x07`, a red line gives the byte it does start with in place of the chart.

## The RAM test

The page to the left of the information page. Until the first run it says only `Press A to perform RAM test`. A runs
the test, as often as it's pressed: the page shows which run is going on, then that run's timings, with the line again
below them; the memory controller's and clocks' settings go to the log. Turning away and back keeps the last run's
results. B and Back end the title from every page, as the dashboard's convention has it at the top level.

### Memory controller and clocks

The test reads these straight from the GPU's registers, at `0x7FC80000` plus the offset, with `lwbrx`, as the kernel
reads them (`HalpCaptureMemoryInitializeState`, `0x80069D00`). hwinit addresses the same registers at `0xE4000000`,
the base it gives the GPU. What each one is comes from CB_B 16128's hwinit script; the `@` numbers are instruction
indexes in it. Nothing public describes these registers' fields, so the log has them raw.

| Registers | What hwinit does with them |
|---|---|
| `0x10`, `0x14` | Keeps copies of the last two mode-register values it sent the RAM (@03A9, @03A5). On Xenon's and Zephyr's CBs, `0x14` is the only trace of the vendor (see RAM, above) |
| `0x1C`, `0x20` | The values `HalGetMemoryInformation` hands back the kernel's copies of; a check compares them |
| `0x24` | Its error code. It clears it to 0 (@08E9) and writes codes ending in `9A` when a step fails: `0x0010109A` when it doesn't know the RAM's vendor or revision, `0x0011119A` to `0x0016169A` for others. The log calls 0 no error |
| `0x2C` | A byte the SMC gives it (command `0x12`, @005D). Bits 4-6 pick PLL `0x248`'s value from an 8-entry table (@00AA), and bits 0-3 PLL `0x28C`'s from a 16-entry one (@02E6) |
| `0x18`, `0x28` | Used during training; the kernel copies them with the rest |
| `0x1600`-`0x161C` | Not written by hwinit; the kernel copies them at boot as part of the memory's initial state |
| `0x248`/`0x210`, `0x28C`/`0x284`, `0x218`/`0x244` | Three PLLs, each a control and a divider register, set by its routine at @0D05. It sets `0x28C` again after training, from the SMC's setting, just before the final timings, so it's likely the memory clock |
| `0x1A4`, `0x208`, `0x288`, `0x2A4`, `0x2800`, `0x2804` | Others it sets memory up with |
| `0x2004`-`0x20C8`, `0x2104`-`0x21C8` | The memory controller's two channels; it writes each setting to both. The log has each channel's 13 it gives set values (`0x04`-`0x28`, `0x6C`, `0x94`, `0xC8`) and 10 it works out by training (`0x80`-`0xA4`, `0xC0`, `0xC4`) |

The title never reads a channel's command (`0x00`), mode-register (`0x2C`) or data (`0x30`, `0x34`) registers.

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

The line above the times gives the run's number and what a load from the cache times as: the cost of the timing
itself, which every single-load time includes.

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

The log has every value the title read: the hardware flags, the flash's and bootloaders' headers, the PCI header, the
two memory values, and the lines on screen. The information screen makes up to eleven checks, each a PASS or FAIL
line:

- the board code is one 17559 sets;
- the bootloaders are laid out as one of the six images;
- the PVR is in the CPU table;
- the GPU's PCI vendor is Microsoft's, its device is in the GPU table, and it's the GPU the kernel picked the board by;
- if there's a memory summary, the bootloader's hwinit writes one (or its build wasn't read), and it has only bits
  hwinit sets and names a vendor; if there's none, the bootloader's hwinit writes none (or, its build not read, the
  board is a Xenon or Zephyr);
- if the title read `0x14`, it holds a value the bootloader's hwinit sends;
- once hwinit's summary or extended mode register names the vendor, a part in the table is the vendor's on this
  board, and, unless hwinit kept no revision, the chips' revision is one the table gives it;
- the DVD drive answered INQUIRY as a CD/DVD device.

Each run of the RAM test logs the memory controller's and clocks' registers, its screen, each block's times in
nanoseconds with its physical address, and the second load's time at all 15 distances. It makes four more checks:

- direct reads of registers `0x1C` and `0x20` give what `HalGetMemoryInformation` does, which also shows the
  register reads work;
- the 4KB and the 64KB block each read back what was written, every run;
- the chains came back round to where they started, every run.

Then it logs the run's counts.

The temperatures page's first query makes one more check, that the SMC answered it. The log has the reply's 16 bytes,
and the four readings when it answered, for that first query and whenever the SMC stops or starts answering; the
readings in between go only to the screen.
