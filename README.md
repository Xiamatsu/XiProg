
# XiProg - CMSIS-DAP / ST-Link V2 programmer

This is a simple command line utility for programming ARM-based MCUs
through CMSIS-DAP or ST-Link/V2 SWD interface. It works on Linux, Mac OS X and Windows.
It was tested with  WCH-LinkE (DAP-mode), PWLink-2, easy DAP-Link (stm32f072 based), SLogic Combo8.
ST-Link/V2 (`0483:3748`), ST-Link/V2-1 (`0483:374b`, `0483:3752`) and `0483:374a`
probes are supported on Linux (SWD only).

//  based on EDBG from Alex Taradov [here](https://github.com/ataradov/edbg)

## Features

- Deleted many MCU (from based EDBG).
- Mainly support PY32  ( later N32, CW32 ).
- Retained in this version STM32G0, STM32G4, GD32F4.
- Default clock DAP-Link is 24 MHz.
- PY32 system flash rewrite.
- ST-Link/V2 and ST-Link/V2-1 support (SWD, Linux).
- Select a specific debugger version with `-d` (`1`/`2` for CMSIS-DAP, `3` for ST-Link).

## PY32

### PY32F002A,F003,F030

target: py32f002a

- renamed target from py32f0xx
- FactoryConfig checking, and intrnal tag name, memory size and mask pins are displayed (verbose).
- lock const RDP setting 0x55 instead of 0xEE.
- HSI MCU changes depending on the set DAP Clock. 

### PY32F002B

target: py32f002b

- new target.
- many differences from py32f002a, which is why it has been assigned to a separate target.
- lock is implemented via RDP, not via SDK as recommended.
- set HSI MCU is 24 MHz.

// However, there is a problem when using it with the RST signal from the programmer.

### PY32F040,F071,F072

target: py32f040

- new target.
- FactoryConfig checking, and intrnal tag name, memory size and mask pins are displayed (verbose).
- lock const RDP setting 0x55.
- HSI MCU changes depending on the set DAP Clock. 

### PY32 system flash rewrite (bootloader)

target: py32system

- new target.
- py32f002a,f003,f030 - 0x0D80( 3456) bytes at 0x1FFF0000 (page 128 byte).
- py32f040,f071,f072  - 0x2F00(12035) bytes at 0x1FFF0000 (page 256 byte).
- functions  (lock,unlock,erase,program,read,read optr)
- offset and size option is supported for erase. 

## Dependencies

The dependencies are minimal. In addition to normal development tools (GCC, make, etc)
you will need:

 * Windows: none
 * Linux: libudev-dev
 * Mac OS X: none

## Usage

``` text
Usage: xiprog [options]
Options:
  -h, --help                 print this help message and exit
  -b, --verbose              print verbose messages
  -d, --version <version>    use a specified debugger version: 1, 2 (CMSIS-DAP) or 3 (ST-Link)
  -x, --reset <duration>     assert the reset pin before any other operation (duration in ms)
  -e, --erase                perform a chip erase before programming
  -p, --program              program the chip
  -v, --verify               verify memory
  -k, --lock                 lock the chip (set security bit)
  -u, --unlock               unlock the chip (forces chip erase in most cases)
  -r, --read                 read the whole content of the chip flash
  -f, --file <file>          binary file to be programmed or verified; also read output file name
  -t, --target <name>        specify a target type (use '-t list' for a list of supported target types)
  -l, --list                 list all available debuggers
  -s, --serial <number>      use a debugger with a specified serial number
  -c, --clock <freq>         interface clock frequency in kHz (default 24000)
  -o, --offset <offset>      offset for the operation
  -z, --size <size>          size for the operation
  -F, --fuse <options>       operations on the fuses (use '-F help' for details)
```

``` text
Fuse operations format: <actions><section>,<index/range>,<value>
  <actions>     - any combination of 'r' (read), 'w' (write), 'v' (verify)
  <section>     - index of the fuse section, may be omitted if device has only
                  one section; use '-h -t <target>' for more information
  <index/range> - index of the fuse, or a range of fuses (limits separated by ':')
                  specify ':' to read all fuses
                  specify '*' to read and write values from a file
  <value>       - fuses value or file name for write and verify operations
                  immediate values must be 32 bits or less
```

Multiple operations may be specified in the same command.
They must be separated with a ';'.

Exact fuse bits locations and values are target-dependent.

## Examples

``` text
>xiprog -b -t py32f002a -F r0,:, 
XiProg version 0.10 by Xiamatsu

Debugger: wch.cn WCH-Link 79BB8F06FE56 2.0.0 (SJ, 2)
Using CMSIS-DAP v2
Clock frequency: 24.0 MHz
Real clock MCU:  24.0 MHz
Target at tag:   PY32F002AW15U6     32K flash
Target at pins:  PY32F002AW15U6
Fuses:
  reading 4 byte(s) from section 0: 0xaa 0xf0 0x55 0x0f 
done.

```

Fuse operations:

``` text
  -F w,1,1             -- set fuse bit 1
  -F w,8:7,0           -- clear fuse bits 8 and 7
  -F v,31:0,0x12345678 -- verify that fuse bits 31-0 are equal to 0x12345678
  -F wv,5,1            -- set and verify fuse bit 5
  -F r1,:,             -- read all fuses in a section 1
  -F wv,*,fuses.bin    -- write and verify all fuses from a file
  -F w0,1,1;w1,5,0     -- set fuse bit 1 in section 0 and clear fuse bit 5 in section 1
```
