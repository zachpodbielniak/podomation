/* POD => Promised Object Dispatch */


#ifndef PODOMATION_POD_H
#define PODOMATION_POD_H


#include "../Prereqs.h"
#include "../TypeDefs.h"
#include "../Defs.h"
#include "../State/State.h"


typedef LPFN_MODULE_DISPATCH_PROC	LPFN_POD_EFFECT_PROC;


typedef struct __PODPARAM
{	
	HANDLE 		hPod;
	HANDLE 		hEvent;
	HSTRING 	hsParam;
	LPVOID 		lpData;
	DLPVOID 	dlpUserData;
	DLPVOID		dlpCalleeData;
} PODPARAM, *LPPODPARAM;




typedef struct __PODREGISTER
{
	HANDLE 		hPod;
	HANDLE 		hEvent;
	HSTRING 	hsEvent;
	LPVOID 		lpParam;
	DLPVOID 	dlpUserData;
	DLPVOID 	dlpCalleeData;
} PODREGISTER, *LPPODREGISTER;




_Success_(return != NULL_OBJECT, _Non_Locking_)
PODOMATION_API
HANDLE
CreatePod(
	_In_ 		LPCSTR 		lpcszModule,
	_In_Opt_ 	LPVOID 		lpData,
	_In_Opt_ 	ULONG 		ulFlags
);




_Success_(return != FALSE, _Interlocked_Operation_)
PODOMATION_API
BOOL
RegisterPodEvent(
	_In_ 		HANDLE 		hPod,
	_In_Z_ 		LPCSTR 		lpcszEvent,
	_In_Z_ 		LPCSTR 		lpcszDispatch,
	_In_Opt_	LPVOID 		lpParam
);




#endif