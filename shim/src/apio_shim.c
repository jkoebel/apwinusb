/*
 * apio_shim.c: a stand-in apio.dll that lets APWIN 2.24 reach a System One
 * through Audio Precision's official APIB-USB box (USB 13E4:0003).
 *
 * APWIN 2.24's own apio.dll only knows AP's ISA, PCI and PCMCIA cards. The
 * apio.dll that ships with ATS 1.60 SP1 does speak USB, but it lacks five
 * exports that APWIN's s1dll.dll and s2dll.dll import, and two of its calls
 * take different arguments. This DLL exports everything APWIN's apio.dll
 * exports and forwards each call to the user's own copy of ATS's apio.dll,
 * renamed apio_usb.dll and placed next to this one. It contains no AP code;
 * it only knows the calling conventions, which are described in README.md.
 *
 * What it does with each call:
 *   - The 20 calls the two DLLs share with the same arguments are forwarded
 *     as they are. The shim remembers the bus address each one leaves
 *     latched (ap_read_word(a) ends on a+1, the triples on a+2).
 *   - ap_read_array(buf, n) and ap_write_array(buf, n) work on the latched
 *     address in APWIN; ATS's take (addr, buf, n), so the shim passes the
 *     remembered address.
 *   - ap_write_addr(a) is ap_check_att(a) with the answer ignored: the only
 *     ATS call that latches an address without a data cycle.
 *   - ap_xilinx_block_download(buf, n, done) becomes ATS's
 *     (addr, buf, n, done), in 64-byte blocks as ATS's own s2dll.dll sends.
 *   - ap_check_pfail returns 0 (no power fail): the box can't read that line.
 *   - ap_getpcitypeandaddress returns 10 while ATS's DLL has the USB box (or
 *     a PCI card) open, else 0. s1dll.dll skips every module restore on 0.
 *   - ap_setpcitypeandaddress and ap_set_pciaddr are accepted and ignored;
 *     ap_retrievepcitypeandaddress returns 10 without touching the box,
 *     because s1dll.dll and s2dll.dll call it from their DllMain.
 *   - ap_any_ready and dsp_any_ready are forwarded (ATS's return 0) unless
 *     apio_shim.ini says otherwise.
 *   - The CApibLog functions (APWIN's built-in bus log) are stubs for an
 *     empty log. The shim keeps its own call log instead, if enabled.
 *
 * Settings come from apio_shim.ini next to this DLL; see README.md.
 *
 * Build: see shim/Makefile (i686-w64-mingw32-gcc). 32-bit only, like APWIN.
 */

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SHIM_NAME    "APWIN USB shim"
#define SHIM_VERSION "0.2.1"

/* ap_getpcitypeandaddress value while the backend has hardware open. ATS's
 * own USB transport reports 10; s1dll.dll maps 10-13 to its fourth name. */
#define PCITYPE_OPEN 10

/* Bytes per ap_xilinx_block_download block, as ATS 1.60's s2dll.dll sends. */
#define XILINX_BLOCK 64

#define MODE_FORWARD (-1)

/* ------------------------------------------------------------------ */
/* Backend: the user's own ATS 1.60 SP1 apio.dll, renamed apio_usb.dll */

typedef int (__cdecl *fn_v)(void);
typedef int (__cdecl *fn_i)(int);
typedef int (__cdecl *fn_ii)(int, int);
typedef int (__cdecl *fn_ipi)(int, void *, int);
typedef int (__cdecl *fn_iiip)(int, int, int, void *);
typedef int (__cdecl *fn_ipip)(int, void *, int, void *);
typedef int (__cdecl *fn_i6)(int, int, int, int, int, int);
typedef const char *(__cdecl *fn_s)(void);

static struct {
    HMODULE h;
    fn_v   setup_pci, reset, any_ready, dsp_any_ready, get_pciaddr;
    fn_i   check_att, read_byte, read_word, read_triple, flush_rx;
    fn_ii  write_byte, write_word, write_triple;
    fn_ipi read_array, write_array, block_write_tx;
    fn_iiip hv, write_tx;
    fn_ipip read_rx, xilinx_block_download;
    fn_i6  read_dsp_addr, write_to_dsp_addr, write_8bit_array;
    fn_s   get_ifacename;
} be;

/* ------------------------------------------------------------------ */
/* State                                                               */

static HMODULE g_self;
static CRITICAL_SECTION g_lock;
static int g_init_done;
static int g_load_tried;
static int g_setup_done;
static int g_last_addr = -1;      /* last bus address latched, -1 = none yet */
static int g_type_set = -1;       /* last value APWIN passed to the set call */
static const char *g_last_iface;  /* last name the backend reported */
static char g_dir[MAX_PATH];      /* folder this DLL was loaded from */

static struct {
    char backend[MAX_PATH];
    int  log;
    char log_path[MAX_PATH];
    int  log_max_mb;
    int  log_data;
    int  any_ready;     /* MODE_FORWARD, or the constant to return */
    int  dsp_any_ready;
    int  write_addr_latch;
    int  pci_type;      /* MODE_FORWARD = automatic */
    int  error_box;
} cfg;

static HANDLE g_log = INVALID_HANDLE_VALUE;
static long long g_log_bytes;
static LARGE_INTEGER g_qpf, g_t0;

/* ------------------------------------------------------------------ */
/* Logging                                                             */

static double now_ms(void)
{
    LARGE_INTEGER t;
    if (!g_qpf.QuadPart)
        return 0.0;
    QueryPerformanceCounter(&t);
    return (double)(t.QuadPart - g_t0.QuadPart) * 1000.0 / (double)g_qpf.QuadPart;
}

static int log_on(void) { return g_log != INVALID_HANDLE_VALUE; }

static void log_line(const char *fmt, ...)
{
    char line[1200];
    int n, m;
    va_list ap;
    DWORD wrote;

    if (!log_on())
        return;
    n = snprintf(line, sizeof line, "%12.3f %04lx ", now_ms(), GetCurrentThreadId() & 0xFFFF);
    va_start(ap, fmt);
    m = vsnprintf(line + n, sizeof line - n - 2, fmt, ap);
    va_end(ap);
    if (m < 0 || m > (int)(sizeof line) - n - 3)
        m = (int)(sizeof line) - n - 3;
    n += m;
    line[n++] = '\r';
    line[n++] = '\n';
    WriteFile(g_log, line, (DWORD)n, &wrote, NULL);
    g_log_bytes += n;
    if (cfg.log_max_mb > 0 && g_log_bytes > (long long)cfg.log_max_mb * 1024 * 1024) {
        static const char stop[] = "log size limit reached (LogMaxMB); logging stopped\r\n";
        WriteFile(g_log, stop, sizeof stop - 1, &wrote, NULL);
        CloseHandle(g_log);
        g_log = INVALID_HANDLE_VALUE;
    }
}

/* Hex dump of the first cfg.log_data bytes of buf into out. */
static const char *hexdump(char *out, size_t outsz, const void *buf, int n)
{
    const unsigned char *p = (const unsigned char *)buf;
    int i, show = n < cfg.log_data ? n : cfg.log_data;
    size_t k = 0;

    out[0] = 0;
    if (!buf || n <= 0)
        return out;
    for (i = 0; i < show && k + 4 < outsz; i++)
        k += (size_t)snprintf(out + k, outsz - k, "%s%02X", i ? " " : "", p[i]);
    if (show < n && k + 5 < outsz)
        snprintf(out + k, outsz - k, " ...");
    return out;
}

/* ------------------------------------------------------------------ */
/* Settings                                                            */

static void path_in_dir(char *out, const char *name)
{
    char tmp[MAX_PATH];
    if (!name[0]) {
        out[0] = 0;
        return;
    }
    ExpandEnvironmentStringsA(name, tmp, sizeof tmp);
    if ((tmp[0] && tmp[1] == ':') || (tmp[0] == '\\' && tmp[1] == '\\'))
        snprintf(out, MAX_PATH, "%s", tmp);
    else
        snprintf(out, MAX_PATH, "%s\\%s", g_dir, tmp);
}

static int ini_mode(const char *ini, const char *key, const char *dflt)
{
    char v[32];
    GetPrivateProfileStringA("apio_shim", key, dflt, v, sizeof v, ini);
    if (v[0] == 'f' || v[0] == 'F' || v[0] == 'a' || v[0] == 'A' || !v[0])
        return MODE_FORWARD; /* "forward" or "auto" */
    return atoi(v);
}

static void load_config(void)
{
    char ini[MAX_PATH], v[MAX_PATH], *slash;

    GetModuleFileNameA(g_self, g_dir, sizeof g_dir);
    slash = strrchr(g_dir, '\\');
    if (slash)
        *slash = 0;
    snprintf(ini, sizeof ini, "%s\\apio_shim.ini", g_dir);

    GetPrivateProfileStringA("apio_shim", "Backend", "apio_usb.dll", v, sizeof v, ini);
    path_in_dir(cfg.backend, v);
    cfg.log = (int)GetPrivateProfileIntA("apio_shim", "Log", 1, ini);
    GetPrivateProfileStringA("apio_shim", "LogFile", "%TEMP%\\apio_shim.log", v, sizeof v, ini);
    path_in_dir(cfg.log_path, v);
    cfg.log_max_mb = (int)GetPrivateProfileIntA("apio_shim", "LogMaxMB", 50, ini);
    cfg.log_data = (int)GetPrivateProfileIntA("apio_shim", "LogDataBytes", 32, ini);
    if (cfg.log_data < 0) cfg.log_data = 0;
    if (cfg.log_data > 256) cfg.log_data = 256;
    cfg.any_ready = ini_mode(ini, "AnyReady", "forward");
    cfg.dsp_any_ready = ini_mode(ini, "DspAnyReady", "forward");
    cfg.write_addr_latch = (int)GetPrivateProfileIntA("apio_shim", "WriteAddrLatch", 1, ini);
    cfg.pci_type = ini_mode(ini, "PciType", "auto");
    cfg.error_box = (int)GetPrivateProfileIntA("apio_shim", "ErrorBox", 1, ini);
}

/* Each run starts a new log and keeps the previous run's as <log>.old, so
 * the log never holds more than two runs. If the rename fails (another
 * process has the log open, say the probe while APWIN runs), append. */
static void open_log(void)
{
    char exe[MAX_PATH], old[MAX_PATH + 8];
    SYSTEMTIME st;
    DWORD disp = OPEN_ALWAYS;

    if (!cfg.log || !cfg.log_path[0])
        return;
    snprintf(old, sizeof old, "%s.old", cfg.log_path);
    if (GetFileAttributesA(cfg.log_path) == INVALID_FILE_ATTRIBUTES ||
        MoveFileExA(cfg.log_path, old, MOVEFILE_REPLACE_EXISTING))
        disp = CREATE_ALWAYS;
    g_log = CreateFileA(cfg.log_path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
                        NULL, disp, FILE_ATTRIBUTE_NORMAL, NULL);
    if (g_log == INVALID_HANDLE_VALUE)
        return;
    GetLocalTime(&st);
    GetModuleFileNameA(NULL, exe, sizeof exe);
    log_line("==== %s %s, %04d-%02d-%02d %02d:%02d:%02d, process %lu",
             SHIM_NAME, SHIM_VERSION, st.wYear, st.wMonth, st.wDay, st.wHour,
             st.wMinute, st.wSecond, GetCurrentProcessId());
    log_line("exe %s", exe);
    log_line("shim folder %s", g_dir);
    log_line("settings: Backend=%s AnyReady=%d DspAnyReady=%d WriteAddrLatch=%d PciType=%d "
             "(-1 = forward/auto)", cfg.backend, cfg.any_ready, cfg.dsp_any_ready,
             cfg.write_addr_latch, cfg.pci_type);
}

/* ------------------------------------------------------------------ */
/* Start-up                                                            */

static void init_once(void)
{
    if (g_init_done)
        return;
    g_init_done = 1;
    QueryPerformanceFrequency(&g_qpf);
    QueryPerformanceCounter(&g_t0);
    load_config();
    open_log();
}

static const char *load_error_hint(DWORD err)
{
    switch (err) {
    case ERROR_MOD_NOT_FOUND:
    case ERROR_FILE_NOT_FOUND:
    case ERROR_PATH_NOT_FOUND:
        return "The file is missing. Copy ATS 1.60 SP1's apio.dll here and rename it apio_usb.dll.";
    case ERROR_BAD_EXE_FORMAT:
        return "The file isn't a 32-bit DLL.";
    case 14001: /* ERROR_SXS_CANT_GEN_ACTCTX */
        return "Its Visual C++ 2005 runtime is missing. Install the Microsoft Visual C++ 2005 "
               "SP1 Redistributable (x86), or install ATS 1.60 SP1, which includes it.";
    default:
        return "See README.md.";
    }
}

static void load_backend(void)
{
    DWORD err;

    if (g_load_tried)
        return;
    g_load_tried = 1;
    be.h = LoadLibraryExA(cfg.backend, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!be.h) {
        err = GetLastError();
        log_line("ERROR loading backend %s: Windows error %lu. %s", cfg.backend, err,
                 load_error_hint(err));
        if (cfg.error_box) {
            char msg[1024];
            snprintf(msg, sizeof msg,
                     "apio.dll (USB shim) couldn't load\n\n%s\n\nWindows error %lu. %s\n\n"
                     "APWIN will see no hardware.", cfg.backend, err, load_error_hint(err));
            MessageBoxA(NULL, msg, SHIM_NAME, MB_OK | MB_ICONWARNING | MB_TASKMODAL);
        }
        return;
    }
#define GET(field, name) be.field = (__typeof__(be.field))(void (*)(void))GetProcAddress(be.h, name); \
    if (!be.field) log_line("backend has no %s", name)
    GET(setup_pci, "ap_setup_pci");
    GET(reset, "ap_reset");
    GET(any_ready, "ap_any_ready");
    GET(dsp_any_ready, "dsp_any_ready");
    GET(get_pciaddr, "ap_get_pciaddr");
    GET(check_att, "ap_check_att");
    GET(read_byte, "ap_read_byte");
    GET(read_word, "ap_read_word");
    GET(read_triple, "ap_read_triple");
    GET(flush_rx, "ap_flush_rx");
    GET(write_byte, "ap_write_byte");
    GET(write_word, "ap_write_word");
    GET(write_triple, "ap_write_triple");
    GET(read_array, "ap_read_array");
    GET(write_array, "ap_write_array");
    GET(block_write_tx, "ap_block_write_tx");
    GET(hv, "ap_hv");
    GET(write_tx, "ap_write_tx");
    GET(read_rx, "ap_read_rx");
    GET(xilinx_block_download, "ap_xilinx_block_download");
    GET(read_dsp_addr, "ap_read_dsp_addr");
    GET(write_to_dsp_addr, "ap_write_to_dsp_addr");
    GET(write_8bit_array, "ap_write_8bit_array");
    GET(get_ifacename, "ap_get_ifacename");
#undef GET
    if (!be.get_ifacename)
        log_line("WARNING: backend has no ap_get_ifacename; is it really ATS 1.60's apio.dll?");
    log_line("backend loaded: %s", cfg.backend);
}

static const char *iface_name(void)
{
    const char *s = be.get_ifacename ? be.get_ifacename() : NULL;
    return s ? s : "?";
}

/* Call the backend's ap_setup_pci and note which transport it opened. */
static int do_setup(const char *why)
{
    double t = now_ms();
    int r = be.setup_pci ? be.setup_pci() : 0;
    const char *name = iface_name();
    g_setup_done = 1;
    log_line("ap_setup_pci()%s = %d, interface \"%s\" [%.1f ms]", why, r, name, now_ms() - t);
    g_last_iface = name;
    return r;
}

/* Everything that touches the bus goes through here first: load the backend
 * and open the box if APWIN hasn't called ap_setup_pci yet. ATS's DLL would
 * crash on a bus call made before its own setup. Returns 1 when usable. */
static int backend_ready(void)
{
    init_once();
    load_backend();
    if (!be.h)
        return 0;
    if (!g_setup_done)
        do_setup(" (first use)");
    return 1;
}

static void lock(void) { EnterCriticalSection(&g_lock); }
static void unlock(void) { LeaveCriticalSection(&g_lock); }

#define CALL(fn, args) (be.fn ? be.fn args : 0)

/* ------------------------------------------------------------------ */
/* Bus calls                                                           */

int __cdecl ap_setup_pci(void)
{
    int r = 0;
    lock();
    init_once();
    load_backend();
    if (be.h)
        r = do_setup("");
    else
        log_line("ap_setup_pci() = 0 (no backend)");
    unlock();
    return r;
}

int __cdecl ap_reset(void)
{
    int r = 0;
    double t;
    lock();
    if (backend_ready()) {
        t = now_ms();
        r = CALL(reset, ());
        log_line("ap_reset() = %d [%.1f ms]", r, now_ms() - t);
    }
    unlock();
    return r;
}

int __cdecl ap_check_att(int addr)
{
    int r = 0;
    double t;
    lock();
    if (backend_ready()) {
        t = now_ms();
        r = CALL(check_att, (addr));
        g_last_addr = addr;
        log_line("ap_check_att(0x%02X) = %d [%.2f ms]", addr & 0xFF, r, now_ms() - t);
    }
    unlock();
    return r;
}

int __cdecl ap_write_addr(int addr)
{
    int r = 0;
    double t;
    lock();
    if (backend_ready()) {
        t = now_ms();
        if (cfg.write_addr_latch)
            r = CALL(check_att, (addr));
        g_last_addr = addr;
        log_line("ap_write_addr(0x%02X)%s [%.2f ms]", addr & 0xFF,
                 cfg.write_addr_latch ? " via ap_check_att" : " (remembered only)", now_ms() - t);
    }
    unlock();
    (void)r;
    return 0;
}

int __cdecl ap_read_byte(int addr)
{
    int r = 0;
    double t;
    lock();
    if (backend_ready()) {
        t = now_ms();
        r = CALL(read_byte, (addr));
        g_last_addr = addr;
        log_line("ap_read_byte(0x%02X) = 0x%02X [%.2f ms]", addr & 0xFF, r & 0xFF, now_ms() - t);
    }
    unlock();
    return r;
}

int __cdecl ap_write_byte(int value, int addr)
{
    int r = 0;
    double t;
    lock();
    if (backend_ready()) {
        t = now_ms();
        r = CALL(write_byte, (value, addr));
        g_last_addr = addr;
        log_line("ap_write_byte(0x%02X, 0x%02X) [%.2f ms]", value & 0xFF, addr & 0xFF, now_ms() - t);
    }
    unlock();
    return r;
}

int __cdecl ap_read_word(int addr)
{
    int r = 0;
    double t;
    lock();
    if (backend_ready()) {
        t = now_ms();
        r = CALL(read_word, (addr));
        g_last_addr = addr + 1;
        log_line("ap_read_word(0x%02X) = 0x%04X [%.2f ms]", addr & 0xFF, r & 0xFFFF, now_ms() - t);
    }
    unlock();
    return r;
}

int __cdecl ap_write_word(int value, int addr)
{
    int r = 0;
    double t;
    lock();
    if (backend_ready()) {
        t = now_ms();
        r = CALL(write_word, (value, addr));
        g_last_addr = addr + 1;
        log_line("ap_write_word(0x%04X, 0x%02X) [%.2f ms]", value & 0xFFFF, addr & 0xFF, now_ms() - t);
    }
    unlock();
    return r;
}

int __cdecl ap_read_triple(int addr)
{
    int r = 0;
    double t;
    lock();
    if (backend_ready()) {
        t = now_ms();
        r = CALL(read_triple, (addr));
        g_last_addr = addr + 2;
        log_line("ap_read_triple(0x%02X) = 0x%06X [%.2f ms]", addr & 0xFF, r & 0xFFFFFF, now_ms() - t);
    }
    unlock();
    return r;
}

int __cdecl ap_write_triple(int value, int addr)
{
    int r = 0;
    double t;
    lock();
    if (backend_ready()) {
        t = now_ms();
        r = CALL(write_triple, (value, addr));
        g_last_addr = addr + 2;
        log_line("ap_write_triple(0x%06X, 0x%02X) [%.2f ms]", value & 0xFFFFFF, addr & 0xFF, now_ms() - t);
    }
    unlock();
    return r;
}

/* APWIN: (buf, n) at the latched address. ATS: (addr, buf, n). */
int __cdecl ap_read_array(void *buf, int n)
{
    int r = 0;
    double t;
    char hex[800];
    lock();
    if (backend_ready()) {
        if (g_last_addr < 0) {
            log_line("ap_read_array(n=%d) with no address latched yet; skipped", n);
        } else if (n > 0 && buf) {
            t = now_ms();
            r = CALL(read_array, (g_last_addr, buf, n));
            log_line("ap_read_array(n=%d) at 0x%02X = %s [%.2f ms]", n, g_last_addr & 0xFF,
                     log_on() ? hexdump(hex, sizeof hex, buf, n) : "", now_ms() - t);
        }
    }
    unlock();
    return r;
}

int __cdecl ap_write_array(const void *buf, int n)
{
    int r = 0;
    double t;
    char hex[800];
    lock();
    if (backend_ready()) {
        if (g_last_addr < 0) {
            log_line("ap_write_array(n=%d) with no address latched yet; skipped", n);
        } else if (n > 0 && buf) {
            t = now_ms();
            r = CALL(write_array, (g_last_addr, (void *)buf, n));
            log_line("ap_write_array(n=%d) at 0x%02X: %s [%.2f ms]", n, g_last_addr & 0xFF,
                     log_on() ? hexdump(hex, sizeof hex, buf, n) : "", now_ms() - t);
        }
    }
    unlock();
    return r;
}

int __cdecl ap_any_ready(void)
{
    int r = 0;
    lock();
    init_once();
    if (cfg.any_ready != MODE_FORWARD)
        r = cfg.any_ready;
    else if (backend_ready())
        r = CALL(any_ready, ());
    log_line("ap_any_ready() = %d", r);
    unlock();
    return r;
}

int __cdecl dsp_any_ready(void)
{
    int r = 0;
    lock();
    init_once();
    if (cfg.dsp_any_ready != MODE_FORWARD)
        r = cfg.dsp_any_ready;
    else if (backend_ready())
        r = CALL(dsp_any_ready, ());
    log_line("dsp_any_ready() = %d", r);
    unlock();
    return r;
}

/* The box has no way to read the power-fail line; report "no power fail". */
int __cdecl ap_check_pfail(void)
{
    lock();
    init_once();
    log_line("ap_check_pfail() = 0 (not readable through the USB box)");
    unlock();
    return 0;
}

/* ------------------------------------------------------------------ */
/* Interface type and address                                          */

int __cdecl ap_getpcitypeandaddress(void)
{
    int r = 0;
    const char *name;
    lock();
    init_once();
    if (cfg.pci_type != MODE_FORWARD) {
        r = cfg.pci_type;
    } else if (backend_ready()) {
        name = iface_name();
        if (name != g_last_iface && (!g_last_iface || strcmp(name, g_last_iface))) {
            log_line("backend interface is now \"%s\"", name);
            g_last_iface = name;
        }
        /* "USB" or "PCI/PCMCIA" means ATS's DLL has hardware open; its
         * stand-in when it finds nothing is called "None". */
        r = (!strcmp(name, "USB") || !strncmp(name, "PCI", 3)) ? PCITYPE_OPEN : 0;
    }
    log_line("ap_getpcitypeandaddress() = %d", r);
    unlock();
    return r;
}

int __cdecl ap_setpcitypeandaddress(int type)
{
    lock();
    init_once();
    g_type_set = type;
    log_line("ap_setpcitypeandaddress(%d) ignored", type);
    unlock();
    return 0;
}

/* s1dll.dll and s2dll.dll call this pair from their DllMain, under the
 * loader lock, so neither may load the backend or touch the box. APWIN's
 * own version only reads win.ini; s1dll passes the answer straight back to
 * ap_setpcitypeandaddress. */
int __cdecl ap_retrievepcitypeandaddress(void)
{
    int r;
    lock();
    init_once();
    r = cfg.pci_type != MODE_FORWARD ? cfg.pci_type : PCITYPE_OPEN;
    log_line("ap_retrievepcitypeandaddress() = %d (last set: %d)", r, g_type_set);
    unlock();
    return r;
}

int __cdecl ap_set_pciaddr(int addr)
{
    lock();
    init_once();
    log_line("ap_set_pciaddr(0x%X) ignored", addr);
    unlock();
    return 0;
}

int __cdecl ap_get_pciaddr(void)
{
    int r = 0;
    lock();
    if (backend_ready())
        r = CALL(get_pciaddr, ());
    log_line("ap_get_pciaddr() = 0x%X", r);
    unlock();
    return r;
}

/* ------------------------------------------------------------------ */
/* DSP calls: same arguments in both DLLs, forwarded as they are       */

int __cdecl ap_hv(int base, int vector, int tries, unsigned short *status)
{
    int r = 0;
    double t;
    lock();
    if (backend_ready()) {
        t = now_ms();
        r = CALL(hv, (base, vector, tries, status));
        log_line("ap_hv(0x%02X, 0x%X, %d) = %d, status 0x%04X [%.2f ms]", base & 0xFF, vector, tries,
                 r, status ? *status : 0, now_ms() - t);
    }
    unlock();
    return r;
}

int __cdecl ap_write_tx(int base, int data, int tries, unsigned short *status)
{
    int r = 0;
    double t;
    lock();
    if (backend_ready()) {
        t = now_ms();
        r = CALL(write_tx, (base, data, tries, status));
        log_line("ap_write_tx(0x%02X, 0x%06X, %d) = %d, status 0x%04X [%.2f ms]", base & 0xFF,
                 data & 0xFFFFFF, tries, r, status ? *status : 0, now_ms() - t);
    }
    unlock();
    return r;
}

int __cdecl ap_read_rx(int base, int *data, int tries, unsigned short *status)
{
    int r = 0;
    double t;
    lock();
    if (backend_ready()) {
        t = now_ms();
        r = CALL(read_rx, (base, data, tries, status));
        log_line("ap_read_rx(0x%02X, %d) = %d, data 0x%06X, status 0x%04X [%.2f ms]", base & 0xFF,
                 tries, r, data ? *data & 0xFFFFFF : 0, status ? *status : 0, now_ms() - t);
    }
    unlock();
    return r;
}

int __cdecl ap_flush_rx(int base)
{
    int r = 0;
    double t;
    lock();
    if (backend_ready()) {
        t = now_ms();
        r = CALL(flush_rx, (base));
        log_line("ap_flush_rx(0x%02X) [%.2f ms]", base & 0xFF, now_ms() - t);
    }
    unlock();
    return r;
}

int __cdecl ap_block_write_tx(int base, int *data, int n)
{
    int r = 0;
    double t;
    lock();
    if (backend_ready()) {
        t = now_ms();
        r = CALL(block_write_tx, (base, data, n));
        log_line("ap_block_write_tx(0x%02X, n=%d) = %d [%.2f ms]", base & 0xFF, n, r, now_ms() - t);
    }
    unlock();
    return r;
}

/* The next three take six 32-bit arguments in both DLLs. Their meaning
 * isn't needed to forward them, so they're logged as raw values. */
int __cdecl ap_read_dsp_addr(int a, int b, int c, int d, int e, int f)
{
    int r = 0;
    double t;
    lock();
    if (backend_ready()) {
        t = now_ms();
        r = CALL(read_dsp_addr, (a, b, c, d, e, f));
        log_line("ap_read_dsp_addr(0x%X, 0x%X, 0x%X, 0x%X, 0x%X, 0x%X) = %d [%.2f ms]",
                 a, b, c, d, e, f, r, now_ms() - t);
    }
    unlock();
    return r;
}

int __cdecl ap_write_to_dsp_addr(int a, int b, int c, int d, int e, int f)
{
    int r = 0;
    double t;
    lock();
    if (backend_ready()) {
        t = now_ms();
        r = CALL(write_to_dsp_addr, (a, b, c, d, e, f));
        log_line("ap_write_to_dsp_addr(0x%X, 0x%X, 0x%X, 0x%X, 0x%X, 0x%X) = %d [%.2f ms]",
                 a, b, c, d, e, f, r, now_ms() - t);
    }
    unlock();
    return r;
}

int __cdecl ap_write_8bit_array(int a, int b, int c, int d, int e, int f)
{
    int r = 0;
    double t;
    lock();
    if (backend_ready()) {
        t = now_ms();
        r = CALL(write_8bit_array, (a, b, c, d, e, f));
        log_line("ap_write_8bit_array(0x%X, 0x%X, 0x%X, 0x%X, 0x%X, n=%d) = %d [%.2f ms]",
                 a, b, c, d, e, f, r, now_ms() - t);
    }
    unlock();
    return r;
}

/* APWIN: (buf, n, done) at the latched address, one byte at a time.
 * ATS: (addr, buf, n, done) with n up to 255 per call. Only s2dll.dll
 * (System Two) uses it. */
int __cdecl ap_xilinx_block_download(const unsigned char *buf, int n, int *done)
{
    int r = 1, off = 0, chunk, d = 0, calls = 0;
    double t;
    lock();
    if (done)
        *done = 0;
    if (!backend_ready() || !be.xilinx_block_download) {
        r = 0;
    } else if (g_last_addr < 0) {
        log_line("ap_xilinx_block_download(n=%d) with no address latched yet; failed", n);
        r = 0;
    } else {
        t = now_ms();
        while (off < n) {
            chunk = n - off < XILINX_BLOCK ? n - off : XILINX_BLOCK;
            d = 0;
            r = be.xilinx_block_download(g_last_addr, (void *)(buf + off), chunk, &d);
            calls++;
            off += chunk;
            if (!r || d)
                break;
        }
        if (done)
            *done = d ? 1 : 0;
        r = r ? 1 : 0;
        log_line("ap_xilinx_block_download(n=%d) at 0x%02X = %d, done %d, %d blocks [%.1f ms]",
                 n, g_last_addr & 0xFF, r, d, calls, now_ms() - t);
    }
    unlock();
    return r;
}

/* ------------------------------------------------------------------ */
/* CApibLog: APWIN's own small bus log. Stubs for an empty log.        */

static const char *const log_types[] = {
    "Unknown", "Any ready", "DSP ready", "Reset", "Check attention", "Read byte",
    "Write byte", "Read word", "Write word", "Read triple", "Write triple",
    "Write address", "Read array", "Write array", "Check power fail", "Enter",
    "Exit", "Comment", "End",
};
static char g_empty[1];
static char g_status[] = "Bus log not available with the USB shim; see apio_shim.log";

void __cdecl apiblog_clear_log(void) {}
int __cdecl apiblog_get_log_address(int i) { (void)i; return 0; }
int __cdecl apiblog_get_log_name(int i) { (void)i; return 0; }
int __cdecl apiblog_get_log_size(void) { return 0; }
char *__cdecl apiblog_get_log_string(int i) { (void)i; g_empty[0] = 0; return g_empty; }
char *__cdecl apiblog_get_status_string(void) { return g_status; }

char *__cdecl apiblog_get_type_string(int i)
{
    if (i < 0 || i >= (int)(sizeof log_types / sizeof log_types[0]))
        i = 0;
    return (char *)log_types[i];
}

static void apiblog_note(const char *what, const char *s)
{
    lock();
    init_once();
    log_line("APWIN log %s: %.200s", what, s ? s : "");
    unlock();
}

void __cdecl apiblog_log_comment(char *s) { apiblog_note("comment", s); }
void __cdecl apiblog_log_comment2(char *s, int x) { (void)x; apiblog_note("comment", s); }
void __cdecl apiblog_log_enter_section(char *s) { apiblog_note("enter", s); }
void __cdecl apiblog_log_exit_section(char *s) { apiblog_note("exit", s); }
void __cdecl apiblog_set_log_zero_time(int x) { (void)x; }
/* Logging never starts, so report "not running". */
int __cdecl apiblog_set_running(int on) { (void)on; return 0; }
int __cdecl apiblog_set_stop_when_full(int on) { return on & 0xFF; }
int __cdecl apiblog_set_trigger_addr(int x) { return x; }
int __cdecl apiblog_set_trigger_data(int x) { return x; }
int __cdecl apiblog_set_trigger_module(int x) { return x; }
void __cdecl apiblog_set_trigger_string(const char *s) { (void)s; }
int __cdecl apiblog_set_trigger_type(int x) { return x; }

/* ------------------------------------------------------------------ */

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID reserved)
{
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        g_self = inst;
        InitializeCriticalSection(&g_lock);
        DisableThreadLibraryCalls(inst);
    } else if (reason == DLL_PROCESS_DETACH) {
        if (log_on()) {
            log_line("shim unloading");
            CloseHandle(g_log);
            g_log = INVALID_HANDLE_VALUE;
        }
    }
    return TRUE;
}
