#include "State.h"


DONT_OPTIMIZE_OUT GLOBAL_VARIABLE STATE stGlobalState = { 0 };




_Success_(return != NULLPTR, _Non_Locking_)
PODOMATION_API
LPSTATE
GetState(
	VOID
){ return &stGlobalState; }