/* IlaMED for FamiOS - <stdlib.h> for IlaMED's portable core (core/), which is written against the C library.
 * FamiOS programs have no C library: these few calls are implemented in ../ila_libc.c over exec and the FamiOS core.
 * Only the core's own files are compiled with this folder on the include path; the FamiOS front end never is.
 * License: GPL-2.0-or-later */
#ifndef ILA_FAMIOS_STDLIB_H
#define ILA_FAMIOS_STDLIB_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

void *malloc(size_t bytes);
void *calloc(size_t count, size_t size);
void *realloc(void *block, size_t bytes);
void  free(void *block);
int   abs(int v);
long  labs(long v);
void  qsort(void *items, size_t count, size_t size, int (*compare)(const void *, const void *));

#ifdef __cplusplus
}
#endif

#endif
