/*
 * test_shim.c: checks the shim's export table and its translation of each
 * APWIN call into the ATS-style call it should make, against mock_ats.c.
 *
 *   test_shim            default settings (apio_shim.ini with logging on)
 *   test_shim --alt      run in a folder whose apio_shim.ini sets
 *                        WriteAddrLatch=0, AnyReady=1, DspAnyReady=1, PciType=7
 *   test_shim --nobackend  run in a folder with no apio_usb.dll
 *
 * Runs under Wine on Linux (see run_tests.sh) or on Windows.
 */

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <string.h>

typedef int (__cdecl *fn_v)(void);
typedef int (__cdecl *fn_i)(int);
typedef int (__cdecl *fn_ii)(int, int);
typedef int (__cdecl *fn_pi)(void *, int);
typedef int (__cdecl *fn_pip)(void *, int, int *);
typedef int (__cdecl *fn_iiip)(int, int, int, void *);
typedef int (__cdecl *fn_ipip)(int, void *, int, void *);
typedef int (__cdecl *fn_ipi)(int, void *, int);
typedef char *(__cdecl *fn_s_i)(int);
typedef const char *(__cdecl *fn_log)(void);
typedef void (__cdecl *fn_void)(void);
typedef void (__cdecl *fn_set_iface)(const char *);
typedef void (__cdecl *fn_set_reg)(int, int);

static const char *const names[48] = {
    "?ClearLog@CApibLog@@SAXXZ", "?GetLogAddress@CApibLog@@SAGH@Z",
    "?GetLogName@CApibLog@@SA?AW4LOGTYPE@1@H@Z", "?GetLogSize@CApibLog@@SAHXZ",
    "?GetLogString@CApibLog@@SAPADH@Z", "?GetStatusString@CApibLog@@SAPADXZ",
    "?GetTypeString@CApibLog@@SAPADH@Z", "?LogComment@CApibLog@@SAXPAD@Z",
    "?LogComment@CApibLog@@SAXPADH@Z", "?LogEnterSection@CApibLog@@SAXPAD@Z",
    "?LogExitSection@CApibLog@@SAXPAD@Z", "?SetLogZeroTime@CApibLog@@SAXH@Z",
    "?SetRunning@CApibLog@@SA_N_N@Z", "?SetStopWhenFull@CApibLog@@SA_N_N@Z",
    "?SetTriggerAddr@CApibLog@@SAHH@Z", "?SetTriggerData@CApibLog@@SAHH@Z",
    "?SetTriggerModule@CApibLog@@SAHH@Z", "?SetTriggerString@CApibLog@@SAXPBD@Z",
    "?SetTriggerType@CApibLog@@SAHW4LOGTYPE@1@@Z",
    "ap_any_ready", "ap_block_write_tx", "ap_check_att", "ap_check_pfail", "ap_flush_rx",
    "ap_get_pciaddr", "ap_getpcitypeandaddress", "ap_hv", "ap_read_array", "ap_read_byte",
    "ap_read_dsp_addr", "ap_read_rx", "ap_read_triple", "ap_read_word", "ap_reset",
    "ap_retrievepcitypeandaddress", "ap_set_pciaddr", "ap_setpcitypeandaddress", "ap_setup_pci",
    "ap_write_8bit_array", "ap_write_addr", "ap_write_array", "ap_write_byte",
    "ap_write_to_dsp_addr", "ap_write_triple", "ap_write_tx", "ap_write_word",
    "ap_xilinx_block_download", "dsp_any_ready",
};

static HMODULE shim, mock;
static int failures, checks;
static fn_log mock_log;
static fn_void mock_clear;

static void *sym(HMODULE m, const char *n)
{
    void *p = (void *)(void (*)(void))GetProcAddress(m, n);
    if (!p) {
        printf("FAIL: missing export %s\n", n);
        failures++;
    }
    return p;
}

#define S(type, name) ((type)sym(shim, name))

static void check(int cond, const char *what)
{
    checks++;
    if (!cond) {
        failures++;
        printf("FAIL: %s\n", what);
    }
}

/* The mock's call log since the last clear must equal want exactly. */
static void expect(const char *want, const char *what)
{
    const char *got = mock ? mock_log() : "";
    checks++;
    if (strcmp(got, want)) {
        failures++;
        printf("FAIL: %s\n  want:\n%s  got:\n%s\n", what, want, got);
    }
    if (mock)
        mock_clear();
}

static void test_exports(void)
{
    int i;
    for (i = 0; i < 48; i++) {
        void *by_name = (void *)(void (*)(void))GetProcAddress(shim, names[i]);
        void *by_ord = (void *)(void (*)(void))GetProcAddress(shim, MAKEINTRESOURCEA(i + 1));
        char msg[160];
        snprintf(msg, sizeof msg, "export %s at ordinal %d", names[i], i + 1);
        check(by_name && by_name == by_ord, msg);
    }
    check(GetProcAddress(shim, MAKEINTRESOURCEA(49)) == NULL, "no export past ordinal 48");
}

static void test_default(void)
{
    unsigned char buf[300];
    unsigned short st = 0;
    int d = 0, r, i;

    mock_clear();
    r = S(fn_v, "ap_getpcitypeandaddress")();
    check(r == 10, "pcitype is 10 while the backend reports USB");
    expect("setup_pci\n", "first use opens the backend once");

    ((fn_set_iface)(void (*)(void))GetProcAddress(mock, "mock_set_iface"))("None");
    check(S(fn_v, "ap_getpcitypeandaddress")() == 0, "pcitype is 0 when the backend found nothing");
    ((fn_set_iface)(void (*)(void))GetProcAddress(mock, "mock_set_iface"))("PCI/PCMCIA");
    check(S(fn_v, "ap_getpcitypeandaddress")() == 10, "pcitype is 10 for a PCI card");
    ((fn_set_iface)(void (*)(void))GetProcAddress(mock, "mock_set_iface"))("USB");
    expect("", "pcitype makes no bus calls");

    S(fn_i, "ap_write_addr")(0x31);
    memset(buf, 0, sizeof buf);
    S(fn_pi, "ap_read_array")(buf, 4);
    check(buf[0] == 0xA0 && buf[3] == 0xA3, "read_array fills the caller's buffer");
    expect("check_att 31\nread_array 31 n=4\n", "write_addr latches; read_array uses that address");

    S(fn_i, "ap_read_word")(0x24);
    buf[0] = 1; buf[1] = 2; buf[2] = 3;
    S(fn_pi, "ap_write_array")(buf, 3);
    expect("read_word 24\nwrite_array 25 n=3 01 02 03\n", "read_word leaves a+1 latched");

    S(fn_ii, "ap_write_word")(0xBEEF, 0x50);
    S(fn_pi, "ap_read_array")(buf, 1);
    S(fn_ii, "ap_write_triple")(0x112233, 0x40);
    S(fn_pi, "ap_read_array")(buf, 1);
    S(fn_i, "ap_read_triple")(0x60);
    S(fn_pi, "ap_read_array")(buf, 2);
    expect("write_word BEEF 50\nread_array 51 n=1\nwrite_triple 112233 40\nread_array 42 n=1\n"
           "read_triple 60\nread_array 62 n=2\n", "words end on a+1, triples on a+2");

    ((fn_set_reg)(void (*)(void))GetProcAddress(mock, "mock_set_reg"))(0x0D, 0x5A);
    r = S(fn_i, "ap_read_byte")(0x0D);
    check(r == 0x5A, "read_byte returns the backend's value");
    S(fn_pi, "ap_read_array")(buf, 0);
    S(fn_ii, "ap_write_byte")(0x77, 0x55);
    S(fn_pi, "ap_write_array")(buf, 1);
    expect("read_byte 0D\nwrite_byte 77 55\nwrite_array 55 n=1 A0\n",
           "byte calls latch their address; zero-length arrays are skipped");

    check(S(fn_i, "ap_check_att")(0x20) == 1, "check_att forwards the answer (present)");
    check(S(fn_i, "ap_check_att")(0x30) == 0, "check_att forwards the answer (absent)");
    S(fn_pi, "ap_read_array")(buf, 1);
    expect("check_att 20\ncheck_att 30\nread_array 30 n=1\n", "check_att latches its address");

    check(S(fn_v, "ap_check_pfail")() == 0, "check_pfail reports no power fail");
    check(S(fn_v, "ap_any_ready")() == 0, "any_ready forwards ATS's 0");
    check(S(fn_v, "dsp_any_ready")() == 0, "dsp_any_ready forwards ATS's 0");
    expect("any_ready\ndsp_any_ready\n", "pfail is local; any_ready calls are forwarded");

    /* Xilinx: 150 bytes go out as 64 + 64 + 22 at the latched address. */
    S(fn_i, "ap_write_addr")(0x5F);
    for (i = 0; i < 150; i++)
        buf[i] = (unsigned char)i;
    buf[0xDD] = 0;
    d = 7;
    r = S(fn_pip, "ap_xilinx_block_download")(buf, 150, &d);
    check(r == 1 && d == 0, "xilinx download without done");
    expect("check_att 5F\nxilinx 5F n=64\nxilinx 5F n=64\nxilinx 5F n=22\n", "xilinx blocks of 64");
    buf[100] = 0xDD;
    r = S(fn_pip, "ap_xilinx_block_download")(buf, 150, &d);
    check(r == 1 && d == 1, "xilinx download stops when the backend says done");
    expect("xilinx 5F n=64\nxilinx 5F n=64\n", "xilinx stops after the done block");

    r = S(fn_iiip, "ap_hv")(0x30, 5, 10, &st);
    check(r == 1 && st == 0x1234, "hv passes the status pointer through");
    r = S(fn_iiip, "ap_write_tx")(0x30, 0x123456, 10, &st);
    check(r == 1 && st == 2, "write_tx passes through");
    r = S(fn_ipip, "ap_read_rx")(0x30, &d, 10, &st);
    check(r == 1 && d == 0xABCDEF && st == 1, "read_rx passes the data pointer through");
    S(fn_i, "ap_flush_rx")(0x30);
    {
        int words[2] = { 0x111111, 0x222222 };
        S(fn_ipi, "ap_block_write_tx")(0x30, words, 2);
    }
    ((int (__cdecl *)(int, int, int, int, int, int))S(void *, "ap_read_dsp_addr"))(1, 2, 3, 4, 5, 6);
    ((int (__cdecl *)(int, int, int, int, int, int))S(void *, "ap_write_to_dsp_addr"))(6, 5, 4, 3, 2, 1);
    ((int (__cdecl *)(int, int, int, int, int, int))S(void *, "ap_write_8bit_array"))(9, 8, 7, 6, 5, 4);
    expect("hv 30 5 10\nwrite_tx 30 123456 10\nread_rx 30 10\nflush_rx 30\n"
           "block_write_tx 30 n=2 first=111111\nread_dsp_addr 1 2 3 4 5 6\n"
           "write_to_dsp_addr 6 5 4 3 2 1\nwrite_8bit_array 9 8 7 6 5 4\n",
           "DSP calls forward every argument in order");

    S(fn_i, "ap_setpcitypeandaddress")(3);
    check(S(fn_v, "ap_retrievepcitypeandaddress")() == 10, "retrieve returns the current type");
    S(fn_i, "ap_set_pciaddr")(0x238);
    expect("", "set and retrieve make no bus calls");

    S(fn_v, "ap_get_pciaddr")();
    S(fn_v, "ap_setup_pci")();
    S(fn_v, "ap_reset")();
    expect("get_pciaddr\nsetup_pci\nreset\n", "setup_pci, reset and get_pciaddr forward");

    check(S(fn_v, "?GetLogSize@CApibLog@@SAHXZ")() == 0, "CApibLog: empty log");
    check(S(fn_i, "?SetRunning@CApibLog@@SA_N_N@Z")(1) == 0, "CApibLog: never running");
    check(strcmp(S(fn_s_i, "?GetTypeString@CApibLog@@SAPADH@Z")(5), "Read byte") == 0,
          "CApibLog: type names");
    check(S(fn_s_i, "?GetTypeString@CApibLog@@SAPADH@Z")(999) != NULL, "CApibLog: bad index is safe");
    check(S(fn_s_i, "?GetLogString@CApibLog@@SAPADH@Z")(0)[0] == 0, "CApibLog: empty strings");
    ((void (__cdecl *)(char *))S(void *, "?LogComment@CApibLog@@SAXPAD@Z"))("hello");
    expect("", "CApibLog makes no bus calls");
}

static void test_alt(void)
{
    unsigned char buf[4];
    mock_clear();
    check(S(fn_v, "ap_getpcitypeandaddress")() == 7, "PciType=7 overrides");
    check(S(fn_v, "ap_any_ready")() == 1, "AnyReady=1");
    check(S(fn_v, "dsp_any_ready")() == 1, "DspAnyReady=1");
    expect("", "forced values make no backend calls");
    S(fn_i, "ap_write_addr")(0x44);
    S(fn_pi, "ap_read_array")(buf, 2);
    expect("setup_pci\nread_array 44 n=2\n", "WriteAddrLatch=0 only remembers the address");
}

static void test_nobackend(void)
{
    unsigned char buf[4];
    check(S(fn_v, "ap_setup_pci")() == 0, "setup without backend");
    check(S(fn_v, "ap_getpcitypeandaddress")() == 0, "no hardware without backend");
    check(S(fn_i, "ap_read_byte")(0x0D) == 0, "reads return 0 without backend");
    S(fn_ii, "ap_write_byte")(1, 2);
    S(fn_i, "ap_write_addr")(3);
    S(fn_pi, "ap_read_array")(buf, 2);
    check(S(fn_v, "ap_any_ready")() == 0, "any_ready 0 without backend");
    check(S(fn_v, "ap_check_pfail")() == 0, "pfail 0 without backend");
}

int main(int argc, char **argv)
{
    const char *mode = argc > 1 ? argv[1] : "";
    shim = LoadLibraryA("apio.dll");
    if (!shim) {
        printf("FAIL: can't load apio.dll (error %lu)\n", GetLastError());
        return 1;
    }
    test_exports();
    if (!strcmp(mode, "--nobackend")) {
        test_nobackend();
    } else {
        /* Load the mock first; the shim's own load of the same file then
         * gets this module, so the hooks see every call from the start. */
        mock = LoadLibraryA("apio_usb.dll");
        if (!mock) {
            printf("FAIL: can't load apio_usb.dll (error %lu)\n", GetLastError());
            return 1;
        }
        mock_log = (fn_log)(void (*)(void))GetProcAddress(mock, "mock_log");
        mock_clear = (fn_void)(void (*)(void))GetProcAddress(mock, "mock_clear");
        if (!strcmp(mode, "--alt"))
            test_alt();
        else
            test_default();
    }
    printf("%s %s: %d checks, %d failures\n", failures ? "FAIL" : "ok", mode[0] ? mode : "default",
           checks, failures);
    return failures ? 1 : 0;
}
