# apwinusb

A replacement `apio.dll` that lets Audio Precision's APWIN 2.24 talk to an
Audio Precision System One through the official AP USB-APIB box.

## What it does

APWIN 2.24 predates the USB-APIB box and has no USB support. This shim sits
where APWIN expects `apio.dll`, translates APWIN's calls to the box, and
forwards the USB traffic through AP's own newer `apio.dll`, which you supply.

# APWIN 2.24 shim for AP's official USB-APIB box

APWIN 2.24 can't see a System One behind Audio Precision's own USB-APIB box
(USB `13E4:0003`), because its `apio.dll` predates USB. The `apio.dll` in
ATS 1.60 SP1 does speak USB but doesn't fit APWIN as it is. This folder builds
a small stand-in `apio.dll` that APWIN loads instead. It hands every call to
your own copy of ATS's `apio.dll`, renamed `apio_usb.dll`, and fixes up the
differences on the way.

The shim contains no Audio Precision code. `dist/` holds only files built
from `src/`. ATS's DLL, AP's USB driver and the Visual C++ 2005 runtime are
yours to supply from your own downloads; none of them is redistributed here.

## Status

**Version 0.2.1. Works on hardware.** Initial testing:

- On a System One SYS-22A with the W&F option, APWIN found the hardware, the meters
  ran and APWIN's analog self-test passed every test.
- On a System One with DSP SYS-222A, every Digital Analyzer program loaded and an FFT
  of a 1 kHz tone ran, plus passing analog self-test. Every DSP call succeeded.
- Application and bus logs did not show any errors.

**Next:** Needs further testing on other models (SYS-322A, switchers, DCX, serial interface adapter, etc.)

## What's here

| Path | What it is |
|---|---|
| `dist/apio.dll` | The shim, 32-bit. Goes in APWIN's folder. |
| `dist/apio_shim.ini` | Its settings, with the defaults. Goes next to it. |
| `dist/apio_probe.exe` | Check that talks to the box without APWIN. Read-only, except that `--reset` adds one instrument reset, as APWIN does at start. |
| `src/` | Source: `apio_shim.c`, the export list `apio.def`, `apio_probe.c`. |
| `test/` | Tests that run under Wine against a fake ATS DLL and APWIN's real `s1dll.dll`. |

## What you need on the APWIN PC

1. **AP's USB driver for the box**, bound to "APIB USB Device". Download it from Audio Precision, then in Device Manager:
   right-click the device, Update driver, Browse my computer, pick that
   folder. You may have to use the Windows boot menu and select 
   "Disable driver signature enforcement" depending on your settings. This is because of how AP signs their driver.
2. **ATS 1.60 SP1's `apio.dll`** (94,208 bytes, dated 2007-07-16). It's
   available free from Audio Precision. Install or extract ATS 1.6 SP1 to get it.
   (AP2700 3.30 SP2's `apio.dll` looks to be the same and will probably work, too, but hasn't been tested.)
3. **Microsoft Visual C++ 2005 SP1 Redistributable (x86)**, which ATS's DLL
   links against. Installing ATS installs it. Otherwise get
   `vcredist_x86.exe` for "Visual C++ 2005 Service Pack 1 Redistributable
   Package MFC Security Update" from Microsoft. Without it the shim shows a
   message saying so, and APWIN sees no hardware.

## Install

1. Close APWIN.
2. Find the folder that holds `Apwin.exe`. This may be something like
   `C:\Program Files (x86)\Audio Precision\Apwin200`. If you're not sure
   which `apio.dll` APWIN uses, search the whole drive for `apio.dll` and
   note every copy. A copy in APWIN's own folder is used first if you a library copy in
   `C:\Windows\SysWOW64`.
3. Rename the `apio.dll` in APWIN's folder so you can switch back. If it's
   the s1usb adapter's DLL (Properties > Details names it), call it
   `apio_s1usb.dll`; if it's AP's original, `apio_apwin.dll`.
4. Copy into APWIN's folder:
   - `shim\dist\apio.dll`
   - `shim\dist\apio_shim.ini`
   - `shim\dist\apio_probe.exe`
5. Make a copy of ATS's `apio.dll`, rename it to **`apio_usb.dll`** and put this renamed copy in the APWIN folder next to the apio.dll you got from here.
6. Check the names with `dir apio*` in a Command Prompt in that folder. If
   Explorer hides file extensions, typing `apio_usb.dll` as the new name gives
   `apio_usb.dll.dll`.
7. Start APWIN. Its normal start resets the instrument and rewrites every
   setting, so the relays click again.

If APWIN's folder is under `C:\Program Files (x86)`, Windows asks for
administrator rights to change files there.

**Switching back to the s1usb adapter or to an ISA/PCI/PCMCIA card:** close APWIN, delete (or rename)
`apio.dll` and rename the old `apio_s1usb.dll` or `apio_apwin.dll` back to `apio.dll`. The other shim
files can stay; nothing else loads them.

## Did it load?

The shim writes a call log to `%TEMP%\apio_shim.log` (type `%TEMP%` in
Explorer's address bar). Each run starts a new log and keeps the previous
run's as `apio_shim.log.old`. A run starts with a line like

```
       2.014 2760 ==== APWIN USB shim 0.2.0-beta, 2026-12-01 13:25:25, process 9284
```

followed by the program path, the settings, whether `apio_usb.dll` loaded,
and which interface ATS's DLL opened: `"USB"` is the box, `"None"` means it
found nothing. After that comes one line per call with its arguments, result
and time. No log file at all means APWIN didn't load the shim. Properties >
Details on `apio.dll` also shows "ApWin Interface Shim for USB-APIB" by
Retrovoltage.

## If something goes wrong

| What you see | Likely cause |
|---|---|
| Probe: `file: not found` and `Windows error 126` | `apio_usb.dll` is missing or misnamed. Check with `dir apio*`. |
| Probe: `file: ... bytes` and then `Windows error 126` or `14001` | The Visual C++ 2005 SP1 x86 runtime is missing. |
| Probe: `interface: "None"` | Windows doesn't see the box, or AP's driver isn't bound to it. Check Device Manager. |
| Probe: every module "not present" after `--reset` | The System One is off, or the APIB cable isn't seated. |
| Probe or APWIN hangs at start | The box never answered after its firmware load. Unplug it, plug it back in, and try again. AP's DLL waits indefinitely here. |
| APWIN: no hardware / demo mode | Look at the end of `%TEMP%\apio_shim.log` for `ERROR` and for the `interface` line. |
| A message box titled "APWIN USB shim" | It says which file it couldn't load and why. |

## Settings

`apio_shim.ini` sits next to `apio.dll`. APWIN reads it once at start-up.

| Key | Default | Meaning |
|---|---|---|
| `Backend` | `apio_usb.dll` | ATS's DLL. A bare name means next to the shim. |
| `Log` | `1` | Call log on (1) or off (0). APWIN polls constantly, so the log grows about 2.7 MB a minute; set 0 for everyday use. |
| `LogFile` | `%TEMP%\apio_shim.log` | Where the log goes. Each run starts a new file and keeps the previous run's as `apio_shim.log.old`. |
| `LogMaxMB` | `50` | Logging stops when the file gets this big (about 18 minutes of APWIN). |
| `LogDataBytes` | `32` | How many bytes of each array transfer to show. |
| `AnyReady` | `forward` | `forward` passes on ATS's answer, which is always 0. `1` reports "a module is ready" every time. APWIN never called it in testing. |
| `DspAnyReady` | `forward` | The same for `dsp_any_ready`, also never called in testing. |
| `WriteAddrLatch` | `1` | `1`: `ap_write_addr` latches the address on the bus, through `ap_check_att` (about 16 ms). `0`: only remember it. |
| `PciType` | `auto` | What `ap_getpcitypeandaddress` returns. `auto`: 10 while the box is open, 0 when ATS found nothing. A number forces it. |
| `ErrorBox` | `1` | Show a message box when `apio_usb.dll` won't load. |

## What the shim does with each call

APWIN's `apio.dll` has 48 exports, the shim has the same 48
names at the same ordinals; `s1dll.dll` imports 23 of them and `s2dll.dll`
27. The shim passes most calls along unaltered to the USB-APIB interface;
a handful get light logic cleanup. Details below:

| APWIN call | Shim does | On hardware |
|---|---|---|
| `ap_reset`, `ap_check_att(a)`, `ap_read_byte(a)`, `ap_write_byte(v, a)`, `ap_read_word`, `ap_write_word`, `ap_setup_pci` | Forward. Remember the address left latched: `a`, `a+1` for words. | Yes |
| `ap_read_triple`, `ap_write_triple`, `ap_get_pciaddr` | Forward; `a+2` for triples. | Not called |
| `ap_hv`, `ap_write_tx`, `ap_read_rx`, `ap_flush_rx` | Forward with every argument as it is (DSP module). | Yes, all succeeded |
| `ap_read_dsp_addr`, `ap_write_to_dsp_addr`, `ap_write_8bit_array`, `ap_block_write_tx` | The same. | Not called |
| `ap_write_addr(a)` | Call ATS's `ap_check_att(a)` and ignore the answer. `s1dll.dll` calls it only before an array transfer. | Yes, once (DSP) |
| `ap_write_array(buf, n)` | Call ATS's `(addr, buf, n)` with the remembered address. | Yes, 6,147 bytes (DSP) |
| `ap_read_array(buf, n)` | The same. | Not called |
| `ap_any_ready`, `dsp_any_ready` | Forward (ATS returns 0), or the `AnyReady` / `DspAnyReady` constant. | Not called |
| `ap_xilinx_block_download(buf, n, done)` | Call ATS's `(addr, buf, n, done)` in blocks of 64 at the remembered address, as ATS's own `s2dll.dll` does. | Not called (System Two only) |
| `ap_check_pfail` | Return 0, no power fail. The box can't read that line. | Yes |
| `ap_getpcitypeandaddress` | Return 10 while ATS's DLL reports "USB" (or a PCI card), else 0. `s1dll.dll` skips every module restore on 0. | Yes |
| `ap_retrievepcitypeandaddress` | Return 10 without touching the box: `s1dll.dll` and `s2dll.dll` call it from their `DllMain`. | Yes |
| `ap_setpcitypeandaddress`, `ap_set_pciaddr` | Log and ignore. | The first, from `DllMain` |
| The 19 `CApibLog` functions (APWIN's own little bus log) | Stubs for an empty, stopped log. The shim's file log replaces it. | Not logged |

ATS's DLL crashes on any bus call made before its `ap_setup_pci`, so the shim
calls that first on its own if APWIN hasn't yet. Calls are serialised with a
lock, so the remembered address can't be mixed up between threads.

## Speed

It runs at about the same speed as any other USB solution, and everything is responsive.
- Initializing the USB-APIB interface takes about 0.7s.
- `ap_read_byte` takes 0.09 to 0.18 ms at the median.
- `ap_hv` and `ap_write_tx` take about 0.1 ms.
- `ap_check_att` takes about 16 ms, because ATS sends it twice with a pause
  between.
- Block writes run at about 5.3 µs a byte.

In testing, a few hundred out of half a million calls took over 5 ms, the longest 151 ms,
with no visible effect on the self-test or the FFT. Each DSP program load
shows APWIN's "Loading DSP Program" message for a moment.

## Building

On Linux with mingw-w64 (`apt install gcc-mingw-w64-i686`):

```
cd shim
make          # dist/apio.dll, dist/apio_probe.exe, dist/apio_shim.ini
make test     # needs 32-bit Wine (wine32); see test/run_tests.sh
make release  # build/apwinusb-0.2.1.zip
```

On Windows, MSYS2's `mingw32` shell works with `make CROSS=`, and `make test`
then runs the tests natively instead of under Wine.

Two test cases use Audio Precision's own DLLs, which this repository doesn't
include. To run them, set `APWIN_DIR` to the folder holding APWIN 2.24's
`s1dll.dll` and `s2dll.dll`, and `ATS_DIR` to the folder holding ATS 1.60
SP1's `apio.dll`. Without them those two cases are skipped.

The release zip holds `apio.dll`, `apio_shim.ini`, `apio_probe.exe`,
`README.md` and `LICENSE` only. Nothing here comes from AP. Bump
`VERSION` in the Makefile together with `SHIM_VERSION` in `src/apio_shim.c`
and the version resource in `src/apio_shim.rc`; `make release` refuses to
run if they disagree.

`make test` checks:

- the export table: all 48 names at APWIN's ordinals;
- each call's translation, against `test/mock_ats.c`, a fake ATS DLL that
  records what it's asked;
- other settings, and a missing `apio_usb.dll`;
- that APWIN's real `s1dll.dll` and `s2dll.dll` load against the shim, that
  their `DllMain` doesn't open the box, and that `apw_low_setup`,
  `apw_exist`, `apw_read_byte` and `gen_restore` come through right;
- the probe's `--reset`: one reset, before the module probe;
- that each run starts a new log and keeps the last one as `.old`;
- that ATS's real `apio.dll` loads behind the shim and, with no box under
  Wine, reports "None", so the shim reports no hardware.

## Known limits

- The box can't read the power-fail, any-ready or DSP-ready lines. APWIN gets
  "no power fail" and whatever `AnyReady` says. In testing APWIN never asked
  for either ready line.
- This is officially unsupported by AP, but the bus timing appears to work well enough.
- If the box never answers the sync byte after its firmware load, ATS's DLL
  waits for ever, and APWIN hangs at start. Unplugging and replugging the USB-APIB box
  clears it.
- Limited testing so far. No SYS-322A, any SYS-1, DCX, Switcher, or SIA.

## Reporting

You can leave comments, questions, feature requests, and bug reports as Issues on this repo. 

When making a report, please send:
- the output of `apio_probe.exe --reset > probe.txt`;
- `%TEMP%\apio_shim.log` and `apio_shim.log.old`, zipped;
- your System One model and options, your Windows version, and what you did.

## Help keep this going

If you'd like to support this development effort, and other [Retrovoltage](https://www.retrovoltage.com/) projects, you can:
- Donate hardware. SYS-1, SYS--1A, SYS-322A, DCX, Switchers, SIA, and any option cards other than W&F and IMD are all untested. (They probably work, but it's not guaranteed.)
- [Buy me a coffee.](https://buymeacoffee.com/retrovoltage) One can never have too much coffee.
- Contribute code. I'll review requests, but it may take some time - this isn't my day job.

## Audio Precision software and trademarks

This is an independent, unofficial project. It is not made, endorsed, or
supported by Audio Precision. "Audio Precision", "APWIN", "System One" and
related names belong to their owners and are used here only to describe what
the software works with. You are responsible for following the license terms
of any Audio Precision software you install.

## License

MIT. See [LICENSE](LICENSE). The license covers only the code and
documentation in this repository.

## History

| PR | What |
|---|---|
| #1 | 0.2.1, first public release |
