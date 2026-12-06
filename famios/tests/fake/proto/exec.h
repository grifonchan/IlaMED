#include <exec/types.h>
struct SignalSemaphore;
APTR CreatePool(ULONG, ULONG, ULONG); void DeletePool(APTR); APTR AllocPooled(APTR, ULONG); void FreePooled(APTR, APTR, ULONG);
void InitSemaphore(struct SignalSemaphore *); void ObtainSemaphore(struct SignalSemaphore *); void ReleaseSemaphore(struct SignalSemaphore *);
