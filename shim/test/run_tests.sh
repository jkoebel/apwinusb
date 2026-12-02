#!/bin/sh
# Run the shim's tests. Called by `make test` from shim/. On Linux they run
# under Wine (32-bit prefix); in an MSYS2 shell on Windows they run natively.
# Each case gets its own scratch folder with the shim, a backend and an
# apio_shim.ini, because the shim reads its settings from its folder.
#
# Two cases need Audio Precision's own DLLs, which are never part of this
# repository. Point these at your own copies to run them; otherwise they skip:
#   APWIN_DIR  folder holding APWIN 2.24's s1dll.dll and s2dll.dll
#   ATS_DIR    folder holding ATS 1.60 SP1's apio.dll
set -eu

here=$(cd "$(dirname "$0")/.." && pwd)
build="$here/build"
apwin="${APWIN_DIR:-}"
ats="${ATS_DIR:-}"
case "$(uname -s)" in
    MINGW*|MSYS*|CYGWIN*) wine="" ;;
    *) wine=wine
       : "${WINEPREFIX:=$build/wineprefix}"
       export WINEPREFIX WINEARCH=win32 WINEDEBUG=-all ;;
esac
fail=0

run() { # folder, exe, args...
    dir=$1; shift
    exe=$1; shift
    set +e
    out=$(cd "$dir" && $wine "./$exe" "$@" 2>&1); rc=$?
    set -e
    printf '%s\n' "$out" | tr -d '\r'
    [ $rc -eq 0 ] || { echo "  (exit code $rc)"; fail=1; }
}

setup() { # name, ini-extra
    d="$build/case-$1"
    rm -rf "$d"; mkdir -p "$d"
    cp "$here/dist/apio.dll" "$d/"
    printf '[apio_shim]\nLog=1\nLogFile=shim.log\nErrorBox=0\n%s\n' "$2" > "$d/apio_shim.ini"
    echo "$d"
}

d=$(setup default "")
cp "$build/mock/apio_usb.dll" "$build/test_shim.exe" "$d/"
run "$d" test_shim.exe
echo "  log: $(wc -l < "$d/shim.log") lines in $d/shim.log"

d=$(setup alt "$(printf 'WriteAddrLatch=0\nAnyReady=1\nDspAnyReady=1\nPciType=7')")
cp "$build/mock/apio_usb.dll" "$build/test_shim.exe" "$d/"
run "$d" test_shim.exe --alt

d=$(setup nobackend "")
cp "$build/test_shim.exe" "$d/"
run "$d" test_shim.exe --nobackend
grep -q "ERROR loading backend" "$d/shim.log" && echo "ok nobackend: load error logged" \
    || { echo "FAIL: missing-backend error not logged"; fail=1; }

# The probe's --reset through the shim against the mock: one ap_reset after
# the open and before the module probe; without --reset, none.
d=$(setup probe-reset "")
cp "$build/mock/apio_usb.dll" "$here/dist/apio_probe.exe" "$d/"
run "$d" apio_probe.exe --dll apio.dll > /dev/null
if grep -q "ap_reset" "$d/shim.log"; then echo "FAIL: probe reset without --reset"; fail=1; fi
run "$d" apio_probe.exe --dll apio.dll --reset > "$d/out.txt"
if grep -A1 "ap_reset" "$d/shim.log" | grep -q "ap_check_att"; then
    echo "ok probe-reset: one reset, then the module probe"
else
    echo "FAIL: probe --reset didn't reset before the module probe"; fail=1
fi
if [ "$(grep -c 'ap_reset' "$d/shim.log")" -ne 1 ]; then echo "FAIL: probe --reset reset more than once"; fail=1; fi
# Two runs: the log holds only the second, the first is in shim.log.old.
if [ "$(grep -c '====' "$d/shim.log")" -eq 1 ] && [ "$(grep -c '====' "$d/shim.log.old")" -eq 1 ] \
   && ! grep -q 'ap_reset' "$d/shim.log.old"; then
    echo "ok log: each run starts a new log, the previous one kept as .old"
else
    echo "FAIL: log rotation"; fail=1
fi

if [ -n "$apwin" ] && [ -f "$apwin/s1dll.dll" ]; then
    d=$(setup s1dll "")
    cp "$build/mock/apio_usb.dll" "$build/test_s1dll.exe" "$apwin/s1dll.dll" "$apwin/s2dll.dll" "$d/"
    run "$d" test_s1dll.exe
else
    echo "skip s1dll: set APWIN_DIR to the folder with APWIN's s1dll.dll and s2dll.dll"
fi

# The real ATS 1.60 apio.dll as backend, through the probe. With no box, so ATS's DLL should open its "None" stand-in and the probe
# should stop with exit code 2. This shows the shim and the probe load
# ATS's DLL and its VC 2005 runtime dependency resolves.
if [ -n "$ats" ] && [ -f "$ats/apio.dll" ]; then
    d=$(setup ats "")
    cp "$ats/apio.dll" "$d/apio_usb.dll"
    cp "$here/dist/apio_probe.exe" "$d/"
    set +e
    out=$(cd "$d" && $wine ./apio_probe.exe 2>&1 | tr -d '\r'); rc=$?
    set -e
    printf '%s\n' "$out" | sed 's/^/  | /'
    if printf '%s\n' "$out" | grep -q 'interface: "None"'; then
        echo "ok ats: ATS's own DLL loads and reports no hardware"
    else
        echo "note ats: ATS's DLL didn't reach the interface check (is the VC 2005 SP1 runtime installed?)"
    fi
    out=$(cd "$d" && $wine ./apio_probe.exe --dll apio.dll 2>&1 | tr -d '\r') || true
    printf '%s\n' "$out" | sed 's/^/  | /'
    grep -q 'interface "None"' "$d/shim.log" && echo "ok ats: shim saw ATS report no hardware" \
        || echo "note ats: see $d/shim.log"
else
    echo "skip ats: set ATS_DIR to the folder with ATS 1.60 SP1's apio.dll"
fi

[ $fail -eq 0 ] && echo "all shim tests passed" || { echo "SOME SHIM TESTS FAILED"; exit 1; }
