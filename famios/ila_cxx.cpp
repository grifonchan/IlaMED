/* IlaMED for FamiOS: what the chip emulators' C++ needs at run time: new and delete over the core's memory
 * (ila_libc.c). No global objects need constructing. License: GPL-2.0-or-later */
#include <stddef.h>
#include <stdlib.h>
#include <new>

void *operator new(size_t bytes) { return malloc(bytes ? bytes : 1); }
void *operator new[](size_t bytes) { return malloc(bytes ? bytes : 1); }
void *operator new(size_t bytes, const std::nothrow_t &) noexcept { return malloc(bytes ? bytes : 1); }
void *operator new[](size_t bytes, const std::nothrow_t &) noexcept { return malloc(bytes ? bytes : 1); }
void operator delete(void *p) noexcept { free(p); }
void operator delete[](void *p) noexcept { free(p); }
void operator delete(void *p, size_t) noexcept { free(p); }
void operator delete[](void *p, size_t) noexcept { free(p); }
extern "C" void __cxa_pure_virtual() { for (;;) {} }

// ---- The FPU's float-to-whole-number conversions for -m68020-60 (from the SDK's include/cxx/famios_cxx.cpp,
// Apache-2.0): GCC leaves out FINTRZ (not in the 68040 and 68060 hardware) and calls these.
extern "C" long __fixxfsi(long double value)
{
    unsigned long control, result;
    __asm__ volatile("fmove.l %%fpcr,%0" : "=d"(control));
    __asm__ volatile("fmove.l %0,%%fpcr" : : "d"((control & ~0x30UL) | 0x10UL));
    __asm__ volatile("fmove.l %1,%0" : "=d"(result) : "f"(value));
    __asm__ volatile("fmove.l %0,%%fpcr" : : "d"(control));
    return static_cast<long>(result);
}
extern "C" unsigned long __fixunsxfsi(long double value)
{
    if (value <= 0) return 0;
    if (value >= 2147483648.0L) return static_cast<unsigned long>(__fixxfsi(value - 2147483648.0L)) + 0x80000000UL;
    return static_cast<unsigned long>(__fixxfsi(value));
}
