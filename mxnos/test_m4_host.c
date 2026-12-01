/* test_m4_host.c — host harness for the M4 allocator.
 *
 * Compiles the REAL krt.c (with -DKRT_HOST_TEST, which stubs out
 * the hardware: port I/O, VGA memory, serial port, halting) and
 * runs the same krt_memtest() the kernel runs at boot, plus a
 * stress loop: hundreds of random-size allocations and frees with
 * a pattern written into every block, checked before each free —
 * so a heap corruption shows up as a wrong byte, not a crash.
 *
 * Built by test_m4.py; not part of the kernel. Only krt printf
 * formats are used here (%s %d %lld %c %% %g), because the linked
 * printf is krt's, not the computer's.
 */
#include <stdio.h>
#include "krt.h"

/* Deterministic pseudo-random numbers (no libc rand needed). */
static unsigned int rng_seed = 12345;
static int rnd(int n) {
    rng_seed = rng_seed * 1103515245u + 12345u;
    return (int)((rng_seed >> 16) & 0x7FFF) % n;
}

int main(void) {
    int fails = 0;
    int i, j;
    char *live[64];
    int live_sz[64];   /* size of each live block */
    int live_pat[64];  /* pattern byte written into each live block */
    int nlive = 0;
    size_t base_used;

    printf("HOST M4 TEST — same krt.c as the kernel\n");
    /* Baseline (see krt_memtest): the C library may already hold
       a block from startup; the stress loop must return to this. */
    base_used = krt_mem_used();
    fails += krt_memtest();

    /* Stress: 600 random alloc/free cycles, sizes 1..512.
       Every block is filled with one pattern byte; before a block
       is freed, every byte is checked — a heap corruption shows
       up as a wrong byte, not a silent crash. */
    printf("stress: 600 random alloc/free cycles\n");
    for (i = 0; i < 600; i++) {
        int act = rnd(100);
        if (act < 60 || nlive == 0) {
            /* allocate */
            int sz = 1 + rnd(512);
            char *p = malloc((size_t)sz);
            if (!p) {
                printf("FAIL stress: malloc(%d) returned NULL\n", sz);
                fails++;
                break;
            }
            for (j = 0; j < sz; j++) p[j] = (char)(i & 0xFF);
            if (nlive < 64) {
                live[nlive] = p;
                live_sz[nlive] = sz;
                live_pat[nlive] = i & 0xFF;
                nlive++;
            } else {
                /* live list full: free it straight away */
                free(p);
            }
        } else {
            /* free a random live block, checking its pattern first */
            int k = rnd(nlive);
            char *p = live[k];
            int ok = 1;
            for (j = 0; j < live_sz[k]; j++) {
                if (p[j] != (char)live_pat[k]) {
                    ok = 0;
                    break;
                }
            }
            if (!ok) {
                printf("FAIL stress: block %d corrupted before free\n", k);
                fails++;
            }
            free(p);
            nlive--;
            live[k] = live[nlive];
            live_sz[k] = live_sz[nlive];
            live_pat[k] = live_pat[nlive];
        }
    }
    /* Free everything that is still live, then check the heap is
       back to the baseline it had before the stress loop. */
    for (i = 0; i < nlive; i++) free(live[i]);
    if (krt_mem_used() != base_used) {
        printf("FAIL stress: heap not back to baseline after frees "
               "(%d used, baseline %d)\n",
               (int)krt_mem_used(), (int)base_used);
        fails++;
    } else {
        printf("PASS stress: heap back to baseline after 600 cycles\n");
    }
    /* A big block must still fit after all that churn. */
    {
        char *big = malloc(200 * 1024);
        if (big) {
            printf("PASS stress: 200 KB still fits after churn\n");
            free(big);
        } else {
            printf("FAIL stress: 200 KB did not fit after churn\n");
            fails++;
        }
    }

    if (fails == 0) {
        printf("HOST M4 TEST PASS\n");
        return 0;
    }
    printf("HOST M4 TEST FAIL: %d failures\n", fails);
    return 1;
}
