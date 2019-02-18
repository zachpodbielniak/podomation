#include "Pod.h"


typedef struct __POD
{
	INHERITS_FROM_HANDLE();
	HANDLE 			hLock;
	
	HANDLE 			hConstructorModule;
	LPFN_POD_EFFECT_PROC	lpfnConstructorModule;
	LPPODPARAM		lpppConstructor;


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

	DestroyObject(lpPod->hConstructorModule);
	DestroyObject(lpPod->hLock);

	FreeMemory(lpPod);
	return TRUE;
}




_Success_(return != NULL_OBJECT, _Non_Locking_)
PODOMATION_API
HANDLE
CreatePod(
	_In_ 		LPCSTR 		lpcszModule,
	_In_Opt_ 	LPVOID 		lpData,
	_In_Opt_ 	ULONG 		ulFlags
){
	UNREFERENCED_PARAMETER(ulFlags);
	EXIT_IF_UNLIKELY_NULL(lpcszModule, NULL_OBJECT);

	CSTRING csModule[8192];
	CSTRING csProc[8192];
	CSTRING csParam[8192];

	DLPSTR dlpszSplit;
	UARCHLONG ualSize, ualCount;

	ZeroMemory(csModule, sizeof(csModule));
	ZeroMemory(csProc, sizeof(csProc));
	ZeroMemory(csParam, sizeof(csParam));

	ualCount = StringSplit(lpcszModule, ":(", &dlpszSplit);

	if (3 > ualCount)
	{ 
		DestroySplitString(dlpszSplit);
		return NULL_OBJECT;
	}

	StringPrintFormatSafe(
		csModule,
		sizeof(csModule) - 1,
		"%s%s",
		POD_MODULE_DIR,
		dlpszSplit[0]
	);

	StringCopySafe(csProc, dlpszSplit[1], sizeof(csProc) - 1);
	StringCopySafe(csParam, dlpszSplit[2], sizeof(csParam) - 1);

	DestroySplitString(dlpszSplit);

	ualSize = StringLength(csParam);
	if (')' == csParam[ualSize - 1])
	{ csParam[ualSize - 1] = '\0'; }


	/* Begin Allocation Of OBJECT */

	HANDLE hPod;
	LPPOD lpPod;
	lpPod = GlobalAllocAndZero(sizeof(POD));

	hPod = CreateHandleWithSingleInheritor(
		lpPod,
		&(lpPod->hThis),
		HANDLE_TYPE_POD,
		__DestroyPod,
		0,
		NULLPTR,
		0,
		NULLPTR,
		0,
		&(lpPod->ullId),
		0
	);
	
	lpPod->lpppConstructor = GlobalAllocAndZero(sizeof(PODPARAM));
	lpPod->lpppConstructor->hsParam = CreateHeapString(csParam);
	lpPod->lpppConstructor->lpData = lpData;
	lpPod->lpppConstructor->hPod = hPod;


	lpPod->hConstructorModule = LoadModule(
		csModule,
		NULLPTR,
		NULLPTR,
		LOCK_TYPE_CRITICAL_SECTION,
		0xC00,
		lpPod->lpppConstructor
	);

	if (NULL_OBJECT == lpPod->hConstructorModule)
	{
		CSTRING csTemp[8192];
		ZeroMemory(csTemp, sizeof(csTemp));

		StringPrintFormatSafe(
			csTemp,
			sizeof(csTemp) - 1,
			"Module %s does not exist!\n",
			csModule
		);

		WriteLog(
			GetState()->hLog,
			csTemp,
			LOG_ERROR,
			0
		);

		FreeMemory(lpPod);
		return NULL_OBJECT;
	}

	lpPod->lpfnConstructorModule = GetModuleProcByName(
		lpPod->hConstructorModule,
		csProc
	);

	if (NULLPTR == lpPod->lpfnConstructorModule)
	{
		DestroyHeapString(lpPod->lpppConstructor->hsParam);
		FreeMemory(lpPod->lpppConstructor);
		DestroyObject(hPod);
		return NULL_OBJECT;
	}

	/* Init The POD */
	lpPod->lpfnConstructorModule(
		lpPod->hConstructorModule,
		lpPod->lpppConstructor
	);

	return hPod;
}




_Success_(return != FALSE, _Interlocked_Operation_)
PODOMATION_API
BOOL
RegisterPodEvent(
	_In_ 		HANDLE 		hPod,
	_In_Z_ 		LPCSTR 		lpcszEvent,
	_In_Z_ 		LPCSTR 		lpcszDispatch,
	_In_Opt_	LPVOID 		lpParam
){
	EXIT_IF_UNLIKELY_NULL(hPod, FALSE);
	EXIT_IF_UNLIKELY_NULL(lpcszEvent, FALSE);
	EXIT_IF_UNLIKELY_NULL(lpcszDispatch, FALSE);

	LPPOD lpPod;
	lpPod = OBJECT_CAST(hPod, LPPOD);

	return TRUE;
}