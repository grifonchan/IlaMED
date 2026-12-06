/* IlaMED for FamiOS - <string.h> for IlaMED's portable core (see stdlib.h beside it). The toolchain's own string.h
 * declares only memcpy, memmove and memset, with these same types; this one adds the string calls the core makes.
 * License: GPL-2.0-or-later */
#ifndef ILA_FAMIOS_STRING_H
#define ILA_FAMIOS_STRING_H
#define _STRING_H_      /* the toolchain's string.h: the same three declarations are below */

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

void  *memcpy(void *to, const void *from, unsigned long bytes);
void  *memmove(void *to, const void *from, unsigned long bytes);
void  *memset(void *to, int value, unsigned long bytes);
int    memcmp(const void *a, const void *b, size_t bytes);
size_t strlen(const char *s);
char  *strcpy(char *to, const char *from);
char  *strncpy(char *to, const char *from, size_t room);
int    strcmp(const char *a, const char *b);
int    strncmp(const char *a, const char *b, size_t n);
char  *strchr(const char *s, int c);
char  *strrchr(const char *s, int c);
char  *strstr(const char *s, const char *what);

#ifdef __cplusplus
}
#endif

#endif
