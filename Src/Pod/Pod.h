/* POD => Promised Object Dispatch */


#ifndef PODOMATION_POD_H
#define PODOMATION_POD_H


#include "../Prereqs.h"
#include "../TypeDefs.h"
#include "../Defs.h"




_Success_(return != NULL_OBJECT, _Non_Locking_)
PODOMATION_API
HANDLE
CreatePod(
	_In_Z_ 		LPCSTR 		lpcszCauseModule,
	_In_Z_ 		LPCSTR 		lpcszCauseFunction,
	_In_Opt_ 	LPVOID 		lpCauseData,
	_In_Z_		LPCSTR 		lpcszEffectModule,
	_In_Z_ 		LPCSTR 		lpcszEffectFunction,
	_In_Opt_ 	LPVOID 		lpEffectData,
	_In_Opt_ 	ULONG 		ulFlags
);




#endif