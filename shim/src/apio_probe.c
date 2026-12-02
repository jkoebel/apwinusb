/*
 * apio_probe.c: read-only first contact with a System One through an
 * apio.dll, without APWIN.
 *
 *   apio_probe                     uses apio_usb.dll next to this program
 *   apio_probe --dll apio.dll      goes through the shim instead (its log
 *                                  then records the same calls)
 *   apio_probe --dll C:\path\to\apio.dll
 *   apio_probe --reset             also resets the instrument once, as
 *                                  APWIN does at start (relays click)
 *
 * It opens the interface (for the official box that loads the box's
 * firmware into its RAM and syncs, nothing more), asks which interface the
 * DLL found, probes each module base with ap_check_att, and reads the same
 * analyzer registers that tools/readonly_check.py reads through the s1usb
 * adapter. Without --reset it never calls ap_reset, never writes a register
 * and never sends a DSP command, so no relay should move and no setting
 * should change.
 *
 * --reset adds one ap_reset after the open. On the official box that is
 * command 0x03: the firmware drives its port A control lines low for 100 ms
 * and leaves them at 0x08, where after power-up they sit at 0x88. The port
 * changes state only on a reset, so if modules don't answer without one,
 * this shows whether the reset is what enables the bus.
 */

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <string.h>

typedef int (__cdecl *fn_v)(void);
typedef int (__cdecl *fn_i)(int);
typedef const char *(__cdecl *fn_s)(void);

static const struct { const char *name; int base; } modules[] = {
    { "analyzer", 0x00 },
    { "DIS (analyzer option)", 0x10 },
    { "generator", 0x20 },
    { "DSP", 0x30 },
    { "DCX-127", 0xB0 },
    { "switchers", 0xE0 },
};

static const struct { int reg; const char *label; } range_regs[] = {
    { 0x00, "input range A" },
    { 0x01, "input range B" },
    { 0x02, "gain range / polarity" },
};

static fn_i read_byte;

static double ms_since(LARGE_INTEGER t0)
{
    LARGE_INTEGER t, f;
    QueryPerformanceCounter(&t);
    QueryPerformanceFrequency(&f);
    return (double)(t.QuadPart - t0.QuadPart) * 1000.0 / (double)f.QuadPart;
}

/* Read like s1dll.dll does: sequence nibble, register, sequence nibble. */
static int consistent_read(int reg, int *seq_out)
{
    int i, seq, v;
    for (i = 0; i < 20; i++) {
        seq = read_byte(0x0D) & 0x0F;
        if (seq == 0x0F) {
            Sleep(10);
            continue;
        }
        v = read_byte(reg);
        if ((read_byte(0x0D) & 0x0F) == seq) {
            *seq_out = seq;
            return v & 0xFF;
        }
    }
    return -1;
}

static void print_file_info(const char *path)
{
    WIN32_FILE_ATTRIBUTE_DATA a;
    SYSTEMTIME st;
    if (!GetFileAttributesExA(path, GetFileExInfoStandard, &a)) {
        printf("  file: not found (Windows error %lu). Check the name with: dir apio*\n",
               GetLastError());
        return;
    }
    FileTimeToSystemTime(&a.ftLastWriteTime, &st);
    printf("  file: %lu bytes, modified %04d-%02d-%02d\n", a.nFileSizeLow, st.wYear, st.wMonth, st.wDay);
}

int main(int argc, char **argv)
{
    char path[MAX_PATH], *slash;
    const char *dll = NULL;
    HMODULE h;
    fn_v setup_pci, gettype, reset;
    fn_i check_att;
    fn_s ifacename;
    LARGE_INTEGER t0;
    int i, k, r, seq, do_reset = 0;

    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--dll") && i + 1 < argc)
            dll = argv[++i];
        else if (!strcmp(argv[i], "--reset"))
            do_reset = 1;
        else {
            printf("usage: apio_probe [--dll path] [--reset]\n");
            return 64;
        }
    }
    if (!dll || !strchr(dll, '\\')) {
        GetModuleFileNameA(NULL, path, sizeof path);
        slash = strrchr(path, '\\');
        if (slash)
            slash[1] = 0;
        strncat(path, dll ? dll : "apio_usb.dll", sizeof path - strlen(path) - 1);
    } else {
        snprintf(path, sizeof path, "%s", dll);
    }

    if (do_reset)
        printf("apio_probe: check with one instrument reset (no register writes, no DSP commands)\n\n");
    else
        printf("apio_probe: read-only check (no reset, no register writes, no DSP commands)\n\n");
    printf("1. Load %s\n", path);
    print_file_info(path);
    h = LoadLibraryExA(path, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!h) {
        DWORD err = GetLastError();
        printf("   FAILED, Windows error %lu", err);
        if (err == 14001)
            printf(" (the Visual C++ 2005 SP1 x86 runtime is missing)");
        else if (err == 126 || err == 2)
            printf(" (file or one of its DLLs not found)");
        printf("\n");
        return 1;
    }
#define GET(var, type, name) var = (type)(void (*)(void))GetProcAddress(h, name)
    GET(setup_pci, fn_v, "ap_setup_pci");
    GET(gettype, fn_v, "ap_getpcitypeandaddress");
    GET(check_att, fn_i, "ap_check_att");
    GET(read_byte, fn_i, "ap_read_byte");
    GET(ifacename, fn_s, "ap_get_ifacename");
    GET(reset, fn_v, "ap_reset");
#undef GET
    if (!setup_pci || !check_att || !read_byte || (do_reset && !reset)) {
        printf("   This DLL lacks ap_setup_pci, ap_check_att, ap_read_byte or ap_reset.\n");
        return 1;
    }
    printf("   loaded; exports ap_get_ifacename: %s, ap_getpcitypeandaddress: %s\n",
           ifacename ? "yes" : "no", gettype ? "yes" : "no");

    printf("\n2. Open the interface (ap_setup_pci)\n");
    QueryPerformanceCounter(&t0);
    r = setup_pci();
    printf("   returned %d after %.0f ms\n", r, ms_since(t0));
    if (ifacename) {
        const char *n = ifacename();
        printf("   interface: \"%s\"\n", n ? n : "(null)");
        if (n && !strcmp(n, "None")) {
            printf("   No box or card found. Check Device Manager: \"APIB USB Device\" should use\n"
                   "   AP's apibusb driver (from Driver64). Stopping here.\n");
            return 2;
        }
    }
    if (gettype) {
        r = gettype();
        printf("   ap_getpcitypeandaddress: %d%s\n", r, r ? "" : " (no hardware)");
        if (!r)
            return 2;
    }
    /* ATS's DLL keeps a healthy connection and returns at once from a second
     * ap_setup_pci; after a failed firmware sync it reopens the box, which
     * takes 100 ms or more. */
    QueryPerformanceCounter(&t0);
    setup_pci();
    {
        double ms = ms_since(t0);
        printf("   second ap_setup_pci: %.1f ms (%s)\n", ms,
               ms < 50 ? "kept the connection: the box answered the firmware sync"
                       : "reopened the box: the first sync may have failed");
    }

    if (do_reset) {
        printf("\n2b. Reset the instrument (ap_reset), as APWIN does at start\n");
        QueryPerformanceCounter(&t0);
        r = reset();
        printf("   returned %d after %.0f ms; waiting 200 ms\n", r, ms_since(t0));
        Sleep(200);
    }

    printf("\n3. Module probe (ap_check_att: latch the base address, read the attention bit)\n");
    for (i = 0; i < (int)(sizeof modules / sizeof modules[0]); i++) {
        QueryPerformanceCounter(&t0);
        r = check_att(modules[i].base);
        printf("   %-22s base 0x%02X: %d -> %s  [%.1f ms]\n", modules[i].name, modules[i].base, r,
               r ? "present" : "not present", ms_since(t0));
    }

    printf("\n4. Analyzer registers that APWIN only ever reads\n");
    for (k = 0x0C; k <= 0x0F; k++) {
        int v[3];
        for (i = 0; i < 3; i++)
            v[i] = read_byte(k) & 0xFF;
        printf("   reg 0x%02X: 0x%02X 0x%02X 0x%02X  (low nibble: %X %X %X)\n", k, v[0], v[1], v[2],
               v[0] & 15, v[1] & 15, v[2] & 15);
    }
    for (i = 0; i < (int)(sizeof range_regs / sizeof range_regs[0]); i++) {
        r = consistent_read(range_regs[i].reg, &seq);
        if (r < 0)
            printf("   reg 0x%02X %-22s: no stable reading\n", range_regs[i].reg, range_regs[i].label);
        else
            printf("   reg 0x%02X %-22s: 0x%02X (sequence %X)\n", range_regs[i].reg, range_regs[i].label,
                   r, seq);
    }

    printf("\n5. Timing: 200 reads of analyzer register 0x0D\n");
    QueryPerformanceCounter(&t0);
    for (i = 0; i < 200; i++)
        read_byte(0x0D);
    printf("   %.3f ms per read\n", ms_since(t0) / 200.0);

    if (do_reset)
        printf("\nDone. The only write was the reset; nothing else was written.\n");
    else
        printf("\nDone. Nothing was written to the instrument.\n");
    return 0;
}
