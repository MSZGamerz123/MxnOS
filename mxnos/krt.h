/* krt.h — the freestanding "libc" for the MxnOS kernel.
 *
 * The KIRO compiler makes C that expects a normal computer with an
 * operating system underneath it: printf, malloc, strdup and friends.
 * A kernel has no OS underneath it, so those functions do not exist
 * yet — this file declares them, and krt.c provides them, written
 * from scratch for bare metal. Nothing here calls into any library.
 *
 * The shim headers stdio.h, stdlib.h, string.h and math.h in this
 * directory only include this file, so the generated kernel.c
 * compiles unchanged: it still says #include <stdio.h>, but it gets
 * OUR stdio.h, not the computer's. The generated C itself is never
 * edited by the build.
 */
#ifndef KRT_H
#define KRT_H

#include <stdarg.h>   /* the compiler's own header — works freestanding */

#ifdef KRT_HOST_TEST
#include <stddef.h>  /* host test: use the computer's size_t and NULL */
#else
typedef unsigned int size_t;
#define NULL ((void *)0)
#endif

/* ---- memory: M4 first-fit allocator with free lists ---- */
void *malloc(size_t n);
void *calloc(size_t n, size_t sz);
void *realloc(void *p, size_t n);
void free(void *p);
size_t krt_mem_used(void);   /* payload bytes in blocks that are in use */
size_t krt_mem_free(void);   /* payload bytes in free blocks */
void krt_mem_dump(void);     /* print every heap block (debug/demo) */
int krt_memtest(void);       /* M4 self-test; returns failed checks */

/* ---- low-level memory (M4b): one raw byte at an address ---- */
unsigned char krt_peek(unsigned int addr);
void krt_poke(unsigned int addr, unsigned char v);

/* ---- Multiboot info (M5): what GRUB tells the kernel ---- */
void krt_multiboot_init(unsigned long magic, unsigned long mbi);
void krt_modules_print(void);   /* the `modules` shell command */
void krt_memmap_print(void);    /* the `memmap` shell command */

/* ---- bzImage header (M6): parse + report, in bootload.c ---- */
void krt_bootinfo_print(void);  /* the `bootinfo` shell command */
void bootload_info_print(unsigned int addr, unsigned int size);

/* ---- Linux hand-off (M7): boot the bzImage, in bootload.c ---- */
void krt_bootlinux(void);  /* the `boot linux` shell command */
void bootload_boot(unsigned int addr, unsigned int size);

/* ---- Multiboot helpers shared with bootload.c (M7) ---- */
int krt_find_module(const char *name, unsigned int *addr, unsigned int *size);
int krt_get_mmap(unsigned int *addr, unsigned int *len);
unsigned int krt_mem_upper_kb(void);

/* ---- hex printing (shared with bootload.c; printf has no %x) ---- */
void krt_put_hex32(unsigned int v);   /* one 32-bit value as 0x........ */
void krt_put_hex64(unsigned int hi, unsigned int lo); /* 64-bit as 0x................ */

/* ---- strings ---- */
size_t strlen(const char *s);
char *strcpy(char *d, const char *s);
char *strcat(char *d, const char *s);
int strcmp(const char *a, const char *b);
void *memcpy(void *d, const void *s, size_t n);
void *memset(void *d, int c, size_t n);
char *strdup(const char *s);

/* ---- numbers ---- */
double strtod(const char *s, char **end);
double trunc(double x);
double fabs(double x);

/* ---- output ---- */
int printf(const char *fmt, ...);
int fprintf(void *stream, const char *fmt, ...);
int vfprintf(void *stream, const char *fmt, va_list ap);
int snprintf(char *buf, size_t n, const char *fmt, ...);
int fflush(void *stream);
char *fgets(char *buf, int n, void *stream);
void exit(int code);

extern void *stdin;
extern void *stdout;
extern void *stderr;

/* ---- hardware (implemented in krt.c) ---- */
void vga_putc(char c);     /* one character to the screen (and serial) */
void vga_puts(const char *s);
void serial_putc(char c);  /* one character to serial port COM1 */

#endif
