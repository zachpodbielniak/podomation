#ifndef PODOMATION_STATE_H
#define PODOMATION_STATE_H


#include "../Prereqs.h"
#include "../TypeDefs.h"
#include "../Defs.h"



typedef struct __STATE
{
	HANDLE 		hGlobalLock;
	HANDLE 		hLog;
	HANDLE 		hConfigFile;

	LONG 		lArgCount;
	DLPSTR 		dlpszArgValues;

	HHASHTABLE	hhtPods;
} STATE, *LPSTATE;




_Success_(return != NULLPTR, _Non_Locking_)
PODOMATION_API
LPSTATE
GetState(
	VOID
);



#endif