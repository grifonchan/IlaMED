/* IlaMED - ILST reader's back end on AmigaOS (ils_dos.c). License: GPL-2.0-or-later */
#ifndef ILS_DOS_H
#define ILS_DOS_H
typedef struct IlsDos IlsDos;
IlsDos *ils_dos_open(const char *name);   /* 0 = cannot open the file, or no memory */
void    ils_dos_close(IlsDos *d);         /* waits for the packet under way */
#endif
