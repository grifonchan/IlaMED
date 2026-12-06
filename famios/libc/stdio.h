/* IlaMED for FamiOS - <stdio.h> for IlaMED's portable core (see stdlib.h beside it).
 * The core reads and writes files only in core/ila_buf.c (ila_load_file, ila_save_file). Here a file opened to be
 * read is read through dos.library; one opened to be written is gathered in memory and written whole by
 * FamiOS's save_whole (core_save) at fclose, so that a failed save never loses the file it replaces.
 * Formatting covers what the core writes: %d %i %u %x %X %c %s %p %%, with flags - 0, a width, a precision and
 * the l and h lengths. License: GPL-2.0-or-later */
#ifndef ILA_FAMIOS_STDIO_H
#define ILA_FAMIOS_STDIO_H

#include <stddef.h>
#include <stdarg.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct ila_file FILE;
#define EOF (-1)
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2

FILE  *fopen(const char *path, const char *mode);
int    fclose(FILE *f);
size_t fread(void *to, size_t size, size_t count, FILE *f);
size_t fwrite(const void *from, size_t size, size_t count, FILE *f);
int    fseek(FILE *f, long offset, int whence);
long   ftell(FILE *f);
int    snprintf(char *to, size_t room, const char *format, ...);
int    vsnprintf(char *to, size_t room, const char *format, va_list args);
int    sprintf(char *to, const char *format, ...);

#ifdef __cplusplus
}
#endif

#endif
