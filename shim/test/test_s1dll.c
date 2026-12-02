/*
 * test_s1dll.c: loads APWIN 2.24's real s1dll.dll and s2dll.dll against the
 * shim (with mock_ats.c as apio_usb.dll) and drives a few of s1dll's own
 * entry points. Windows refuses to load s1dll.dll if apio.dll lacks any
 * name it imports, so the load alone checks the export table against the
 * real importer. The calls check that s1dll sees a working interface.
 *
 * Needs the official dlls from your installation. They are never shipped.
 */

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <string.h>

typedef int (__stdcall *sfn_v)(void);
typedef int (__stdcall *sfn_i)(int);
typedef int (__stdcall *sfn_ii)(int, int);
typedef const char *(__stdcall *sfn_s)(void);
typedef const char *(__cdecl *fn_log)(void);
typedef void (__cdecl *fn_void)(void);

static int failures, checks;

static void check(int cond, const char *what)
{
    checks++;
    if (!cond) {
        failures++;
        printf("FAIL: %s\n", what);
    }
}

static void *need(HMODULE m, const char *n)
{
    void *p = (void *)(void (*)(void))GetProcAddress(m, n);
    if (!p) {
        printf("FAIL: s1dll.dll has no %s\n", n);
        failures++;
    }
    return p;
}

int main(void)
{
    HMODULE mock, s1, s2;
    fn_log mock_log;
    fn_void mock_clear;
    const char *log, *name;
    int r;

    mock = LoadLibraryA("apio_usb.dll");
    if (!mock) {
        printf("FAIL: can't load apio_usb.dll (mock)\n");
        return 1;
    }
    mock_log = (fn_log)(void (*)(void))GetProcAddress(mock, "mock_log");
    mock_clear = (fn_void)(void (*)(void))GetProcAddress(mock, "mock_clear");

    s1 = LoadLibraryA("s1dll.dll");
    check(s1 != NULL, "APWIN's s1dll.dll loads against the shim's exports");
    s2 = LoadLibraryA("s2dll.dll");
    check(s2 != NULL, "APWIN's s2dll.dll loads against the shim's exports");
    if (!s1) {
        printf("  (error %lu)\n", GetLastError());
        return 1;
    }
    check(GetModuleHandleA("apio.dll") != NULL, "s1dll.dll pulled in apio.dll (the shim)");
    /* Both DllMains call ap_retrievepcitypeandaddress and
     * ap_setpcitypeandaddress under the loader lock; the shim must not
     * open the backend there. */
    check(((int (__cdecl *)(void))(void (*)(void))GetProcAddress(mock, "mock_setups"))() == 0,
          "loading s1dll/s2dll doesn't open the backend");
    check(mock_log()[0] == 0, "loading s1dll/s2dll makes no backend calls");

    r = ((sfn_v)need(s1, "_apw_exist@0"))();
    check(r == 10, "apw_exist sees interface type 10");
    r = ((sfn_v)need(s1, "_apw_get_pcitype@0"))();
    check(r == 4, "apw_get_pcitype maps 10 to s1dll's type 4");
    name = ((sfn_s)need(s1, "_apw_get_pciname@0"))();
    printf("  apw_get_pciname: \"%s\"\n", name ? name : "(null)");
    check(name && name[0], "apw_get_pciname gives a name");
    mock_clear();

    ((sfn_v)need(s1, "_apw_low_setup@0"))();
    log = mock_log();
    printf("  apw_low_setup -> mock:\n%s", log);
    check(strstr(log, "setup_pci\nreset\n") != NULL, "apw_low_setup opens the interface and resets");
    mock_clear();

    r = ((sfn_i)need(s1, "_apw_read_byte@4"))(0x0D);
    ((sfn_ii)need(s1, "_apw_write_byte@8"))(0x12, 0x2A);
    log = mock_log();
    check(!strcmp(log, "read_byte 0D\nwrite_byte 12 2A\n"), "apw_read_byte/apw_write_byte reach the backend");
    mock_clear();

    check(((sfn_v)need(s1, "_apw_check_pfail@0"))() == 0, "apw_check_pfail: no power fail");
    check(((sfn_v)need(s1, "_apw_any_ready@0"))() == 0, "apw_any_ready forwards");
    check(((sfn_v)need(s1, "_apw_dsp_any_ready@0"))() == 0, "apw_dsp_any_ready forwards");
    mock_clear();

    /* A module restore: s1dll probes the module with ap_check_att and,
     * because the mock answers "present", rewrites its registers. Outside
     * APWIN nobody has set s1dll's module base yet, so it probes 0x00. */
    ((sfn_v)need(s1, "_gen_restore@0"))();
    log = mock_log();
    printf("  gen_restore -> mock (%d bytes of log):\n%.600s%s", (int)strlen(log), log,
           strlen(log) > 600 ? "  ...\n" : "");
    check(!strncmp(log, "check_att ", 10), "gen_restore probes the module first");
    check(strstr(log, "write_byte") != NULL, "gen_restore writes generator registers");

    printf("%s s1dll: %d checks, %d failures\n", failures ? "FAIL" : "ok", checks, failures);
    return failures ? 1 : 0;
}
