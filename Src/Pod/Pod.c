#include "Pod.h"


typedef struct __POD
{
	INHERITS_FROM_HANDLE();
	HANDLE 			hLock;
	
	HANDLE 			hCauseModule;
	HANDLE 			hEffectModule;

	LPFN_POD_EFFECT_PROC	lpfnCauseProc;
	LPFN_POD_EFFECT_PROC	lpfnEffectProc;

	HSTRING 		hsCauseModule;
	HSTRING 		hsCauseProc;
	
	HSTRING 		hsEffectModule;
	HSTRING 		hsEffectProc;
} POD, *LPPOD;




_Success_(return != FALSE, _Interlocked_Operation_)
INTERNAL_OPERATION
BOOL
__DestroyPod(
	_In_ 		HDERIVATIVE		hDerivative,
	_In_Opt_ 	ULONG 			ulFlags
){
	UNREFERENCED_PARAMETER(ulFlags);
	EXIT_IF_UNLIKELY_NULL(hDerivative, FALSE);

	LPPOD lpPod;
	lpPod = (LPPOD)hDerivative;

	WaitForSingleObject(lpPod->hLock, INFINITE_WAIT_TIME);

	DestroyHeapString(lpPod->hsCauseModule);
	DestroyHeapString(lpPod->hsCauseProc);
	DestroyHeapString(lpPod->hsEffectModule);
	DestroyHeapString(lpPod->hsEffectProc);

	DestroyObject(lpPod->hCauseModule);
	DestroyObject(lpPod->hEffectModule);
	DestroyObject(lpPod->hLock);

	FreeMemory(lpPod);
	return TRUE;
}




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
){
	UNREFERENCED_PARAMETER(ulFlags);
	EXIT_IF_UNLIKELY_NULL(lpcszCauseModule, NULL_OBJECT);
	EXIT_IF_UNLIKELY_NULL(lpcszCauseFunction, NULL_OBJECT);
	EXIT_IF_UNLIKELY_NULL(lpcszEffectModule, NULL_OBJECT);
	EXIT_IF_UNLIKELY_NULL(lpcszEffectFunction, NULL_OBJECT);


	return NULL_OBJECT;
}