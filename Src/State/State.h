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
	HANDLE 		hReady;

	HANDLE 		hParser;
	HANDLE 		hTokenTable;
	HANDLE 		hLexer;

	LONG 		lArgCount;
	DLPSTR 		dlpszArgValues;

	LPSTR 		lpszConfig;
	HHASHTABLE	hhtPods;

	CSTRING 	csPod[8192];
	CSTRING 	csCarryOver[8192];
} STATE, *LPSTATE;




_Success_(return != NULLPTR, _Non_Locking_)
PODOMATION_API
LPSTATE
GetState(
	VOID
);



#endif