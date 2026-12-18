# Hwinfo360

A tool to print information about the hardware in an Xbox 360, with pages for the keyvault's details and the CPU keys,
a RAM test, and live temperatures. It's an [xsdk](https://github.com/xenosworks/xsdk) title for RGH consoles: it asks
the running kernel (17559) what it knows, reads the bootloaders' headers from the flash, draws it on screen, and
writes it to `hwinfo360.log` beside the `.xex`. It opens on the Main page. To its left are the Details page, then the
RAM test; to its right, the temperatures page. LB and RB turn through the pages, which wrap round, and the bottom of
each names the pages they turn to. B or Back exits.

```
Hwinfo360

Board: Winchester
CB_A: 9188, CB_B: 16128
CPU: Oban (0x710A00)
GPU: Oban (0x5851)
RAM: 512MB 4x128MB K4J10324KG-HC14
     Vendor: 1 (Samsung) Revision: 2
DVD: HL-DT-ST DVD-ROM GDR3120L 0047


LB: Details                 B/Back: Exit                RB: Temperatures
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

LB: Temperatures            B/Back: Exit            RB: Details
```

```
Hwinfo360 - Details

Serial: <serial number>
MFR Date: 2014-06-15
Console ID: <12 digits> (<10 hex digits>)
Region: PAL/EU (0x02FE)
OSIG: PLDS    DG-16D5S        1175
DVD Key: Unavailable (0xC8000002)
CPU Key: <32 hex digits>
HV CPU Key: <32 hex digits>


LB: RAM Test                B/Back: Exit                    RB: Main
```

## Features

### Main Screen

- Board type (Xenon, Zephyr, Falcon, Jasper, Trinity, Corona or Winchester), as the kernel detects it
- Bootloader builds from the flash, named by the image's layout, e.g. `CB_A: 9188, CB_B: 16128`
- CPU revision (DD1, DD2, DD3, Loki, Vejle or Oban) and its PVR
- GPU (Xenos C1, Xenos C2, Gunga, Vejle or Oban) and its PCI device ID
- RAM: total size, chip layout and part number, with the vendor and revision the bootloader's memory setup recorded
- DVD drive: vendor, model and firmware revision
- Anything unexpected shows in red, and the log has a PASS or FAIL line for each check

### Details Screen

- Serial number, manufacturing date (YYYY-MM-DD), console ID, region and OSIG from the keyvault
- DVD key
- CPU Key, read from the CPU's eFuses
- HV CPU Key, the key the hypervisor is using
- Read the first time the page is opened. An entry the hypervisor refuses shows `Unavailable (<error code>)`

### Temperatures Screen

- Live bar graph of the CPU, GPU, eDRAM and board temperatures from 0 to 100 °C, updated twice a second
- Each bar's reading below it, to a tenth of a degree

### RAM Test Screen

- Press A to run the test, as many times as you like; each run's results replace the last
- Times block reads and writes (4KB and 64KB), single loads, a dirty line's write-back, chained line fills across
  64KB and 4MB, and pairs of loads at 15 distances to find the slowest row conflict
- Checks that every block and chain reads back what was written, and shows a red line for any that didn't
- Logs the memory controller's and clocks' registers on each run

## Building

With xsdk built at `~/xsdk` and its toolchain at `~/xsdk-gcc`:

```
cmake -S . -B build -G Ninja -DCMAKE_TOOLCHAIN_FILE=$HOME/xsdk/cmake/xsdk.cmake -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build
```

That makes `build/hwinfo360.xex`. Copy it to the console and launch it from the dashboard.
