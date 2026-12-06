/* Stand-in for the test on the PC (32-bit build: long is 32 bits, as on the 68k). */
#ifndef FAKE_EXEC_TYPES_H
#define FAKE_EXEC_TYPES_H
typedef unsigned long ULONG; typedef long LONG; typedef unsigned short UWORD; typedef short WORD;
typedef unsigned char UBYTE; typedef signed char BYTE; typedef void *APTR; typedef long BPTR;
typedef const unsigned char *CONST_STRPTR; typedef unsigned char *STRPTR; typedef short BOOL;
#define TRUE 1
#define FALSE 0
#endif
