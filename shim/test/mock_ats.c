/*
 * mock_ats.c: a stand-in for ATS 1.60's apio.dll, used only by the shim's
 * tests. It has ATS's 28 exports with ATS's argument order, records every
 * call as a line of text, and answers reads from a small register file.
 * Build it as apio_usb.dll next to the shim.
 */

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static char g_log[65536];
static size_t g_len;
static unsigned char g_regs[256];
static const char *g_iface = "USB";
static int g_setups;

static void rec(const char *fmt, ...)
{
    va_list ap;
    int n;
    if (g_len + 200 >= sizeof g_log)
        return;
    va_start(ap, fmt);
    n = vsnprintf(g_log + g_len, sizeof g_log - g_len, fmt, ap);
    va_end(ap);
    if (n > 0)
        g_len += (size_t)n;
    g_log[g_len++] = '\n';
    g_log[g_len] = 0;
}

/* Test hooks */
__declspec(dllexport) const char *__cdecl mock_log(void) { return g_log; }
__declspec(dllexport) void __cdecl mock_clear(void) { g_len = 0; g_log[0] = 0; }
__declspec(dllexport) void __cdecl mock_set_iface(const char *s) { g_iface = s; }
__declspec(dllexport) void __cdecl mock_set_reg(int a, int v) { g_regs[a & 0xFF] = (unsigned char)v; }
__declspec(dllexport) int __cdecl mock_setups(void) { return g_setups; }

int __cdecl ap_setup_pci(void) { g_setups++; rec("setup_pci"); return 1; }
int __cdecl ap_restore_connection(void) { rec("restore_connection"); return 1; }
const char *__cdecl ap_get_ifacename(void) { return g_iface; }
int __cdecl ap_get_pciaddr(void) { rec("get_pciaddr"); return 0; }
int __cdecl ap_reset(void) { rec("reset"); return 0; }
int __cdecl ap_any_ready(void) { rec("any_ready"); return 0; }
int __cdecl dsp_any_ready(void) { rec("dsp_any_ready"); return 0; }
int __cdecl ap_check_att(int a) { rec("check_att %02X", a & 0xFF); return a == 0x20 || a == 0x00; }
int __cdecl ap_read_byte(int a) { rec("read_byte %02X", a & 0xFF); return g_regs[a & 0xFF]; }
int __cdecl ap_write_byte(int v, int a) { rec("write_byte %02X %02X", v & 0xFF, a & 0xFF); g_regs[a & 0xFF] = (unsigned char)v; return 0; }
int __cdecl ap_read_word(int a) { rec("read_word %02X", a & 0xFF); return g_regs[a & 0xFF] | g_regs[(a + 1) & 0xFF] << 8; }
int __cdecl ap_write_word(int v, int a) { rec("write_word %04X %02X", v & 0xFFFF, a & 0xFF); return 0; }
int __cdecl ap_read_triple(int a) { rec("read_triple %02X", a & 0xFF); return 0x123456; }
int __cdecl ap_write_triple(int v, int a) { rec("write_triple %06X %02X", v & 0xFFFFFF, a & 0xFF); return 0; }

int __cdecl ap_read_array(int a, unsigned char *buf, int n)
{
    int i;
    rec("read_array %02X n=%d", a & 0xFF, n);
    for (i = 0; i < n; i++)
        buf[i] = (unsigned char)(0xA0 + i);
    return 0;
}

int __cdecl ap_write_array(int a, const unsigned char *buf, int n)
{
    char hex[64] = "";
    int i;
    for (i = 0; i < n && i < 8; i++)
        sprintf(hex + strlen(hex), " %02X", buf[i]);
    rec("write_array %02X n=%d%s", a & 0xFF, n, hex);
    return 0;
}

int __cdecl ap_hv(int base, int vec, int tries, unsigned short *st) { rec("hv %02X %X %d", base, vec, tries); *st = 0x1234; return 1; }
int __cdecl ap_write_tx(int base, int d, int tries, unsigned short *st) { rec("write_tx %02X %06X %d", base, d, tries); *st = 2; return 1; }
int __cdecl ap_read_rx(int base, int *d, int tries, unsigned short *st) { rec("read_rx %02X %d", base, tries); *d = 0xABCDEF; *st = 1; return 1; }
int __cdecl ap_flush_rx(int base) { rec("flush_rx %02X", base); return 0; }
int __cdecl ap_read_dsp_addr(int a, int b, int c, int d, int e, int f) { rec("read_dsp_addr %X %X %X %X %X %X", a, b, c, d, e, f); return 1; }
int __cdecl ap_write_to_dsp_addr(int a, int b, int c, int d, int e, int f) { rec("write_to_dsp_addr %X %X %X %X %X %X", a, b, c, d, e, f); return 1; }
int __cdecl ap_write_8bit_array(int a, int b, int c, int d, int e, int f) { rec("write_8bit_array %X %X %X %X %X %X", a, b, c, d, e, f); return 1; }
int __cdecl ap_block_write_tx(int base, int *d, int n) { rec("block_write_tx %02X n=%d first=%X", base, n, n ? d[0] : 0); return 1; }

/* Reports "done" on the block that holds a byte 0xDD. */
int __cdecl ap_xilinx_block_download(int a, const unsigned char *buf, int n, int *done)
{
    int i;
    rec("xilinx %02X n=%d", a & 0xFF, n);
    *done = 0;
    for (i = 0; i < n; i++)
        if (buf[i] == 0xDD)
            *done = 1;
    return 1;
}

int __cdecl ap_sendEEOpcode(int a, int b, int c, int d, int e, int f) { (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; return 0; }
int __cdecl ap_readEEprom16(int a, int b, int c, int d, int e, int f) { (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; return 0; }
int __cdecl ap_GetBatchData(void) { return 0; }
