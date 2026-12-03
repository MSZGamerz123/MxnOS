/* init.c — M7b: the first program Linux runs under MxnOS.
 *
 * A tiny init for the initramfs: it prints a banner on the
 * console, then runs a minimal command loop. It never exits —
 * PID 1 exiting makes the kernel panic ("Attempted to kill
 * init!"), so the loop is forever by design, and a closed
 * stdin falls through to an idle pause loop instead of a
 * return from main.
 *
 * What it is NOT: no shell, no /proc or /sys mounts, no
 * login, no services. It proves one thing — Linux has a
 * userspace program to run, so the M7 panic ("No working
 * init found") is gone. A real userspace (busybox, a shell,
 * a root filesystem) is later work, not hidden here.
 *
 * Commands (typed on the console, which is the serial port):
 *   hello     — the init answers back
 *   poweroff  — asks the kernel to power off (on this QEMU
 *               setup there is no ACPI poweroff driver, so
 *               the kernel prints "System halted" and stops)
 *   anything else — "unknown command"
 *
 * Build: gcc -m32 -static -O2 -Wall -o init init.c
 * (32-bit, because the kernel is 32-bit; static, because
 * there is no dynamic loader in the initramfs.)
 */
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sys/reboot.h>

int main(void) {
    char line[128];
    size_t n;

    printf("Hello from MxnOS init\n");
    printf("MxnOS init: Linux 7.3.7-mxnos-tiny is up — the first program is running\n");
    printf("MxnOS init: type 'hello' or 'poweroff'\n");
    fflush(stdout);

    for (;;) {
        printf("init> ");
        fflush(stdout);
        if (fgets(line, sizeof(line), stdin) == NULL)
            break;  /* stdin closed — idle forever, never exit */
        n = strlen(line);
        while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r'))
            line[--n] = '\0';
        if (strcmp(line, "hello") == 0) {
            printf("init: hello back — Linux is alive under MxnOS init\n");
        } else if (strcmp(line, "poweroff") == 0) {
            printf("init: powering off...\n");
            fflush(stdout);
            reboot(RB_POWER_OFF);
            printf("init: poweroff not supported here — still running\n");
        } else if (line[0] == '\0') {
            /* empty line: just ask again */
        } else {
            printf("init: unknown command: %s\n", line);
        }
        fflush(stdout);
    }

    /* Never return from main: PID 1 exiting panics the kernel.
       Idle here forever. */
    for (;;)
        pause();
    return 0;
}
