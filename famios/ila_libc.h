/* IlaMED for FamiOS - the C library layer of the portable core (ila_libc.c): its memory pool, made at the start
 * and deleted at the very end, after the sound has stopped. License: GPL-2.0-or-later */
#ifndef ILA_FAMIOS_LIBC_H
#define ILA_FAMIOS_LIBC_H

/* False when the pool could not be made (no memory). */
int  ila_libc_begin(void);
void ila_libc_end(void);

/* Memory the IlaMED core owns (a sample's frames, which the core frees with free()), for the front end, which has no
 * C library of its own: the same allocator as the core's malloc and free. */
void *ila_alloc(unsigned long bytes);
void  ila_free(void *block);

#endif
