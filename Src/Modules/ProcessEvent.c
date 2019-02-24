#include <PodNet/PodNet.h>
#include <Podomation/Pod/Pod.h>
#include <Podomation/State/State.h>


typedef struct __PROCESS_EVENT
{
	HSTRING 		hsProgram;
	HSTRING 		hsArgs;
	HANDLE 			hThread;
	HANDLE 			hProcess;
	LPPODREGISTER 		lpprOnSuccess;
	LPPODREGISTER 		lpprOnError;
} PROCESS_EVENT, *LPPROCESS_EVENT;







PODNET_API
LPVOID
OnCreate(
	_In_ 		HANDLE 		hModule,
	_In_Opt_ 	LPVOID 		lpParam
){
	UNREFERENCED_PARAMETER(hModule);
	UNREFERENCED_PARAMETER(lpParam);

	WriteLog(
		GetState()->hLog,
		"Loaded TimerEvent Module\n",
		LOG_INFO,
		0
	);

	return NULLPTR;
}



PODNET_API
LPVOID
__Proc(
	_In_Opt_ 	LPVOID 		lpParam
){
	LPPODPARAM lpppInfo;
	LPPROCESS_EVENT lppeInfo;
	LONG lStatus;

	lpppInfo = (LPPODPARAM)lpParam;
	lppeInfo = *(lpppInfo->dlpUserData);

	INFINITE_LOOP()
	{
		lppeInfo->hProcess = NULL_OBJECT;
		lppeInfo->hProcess = CreateProcess(
			HeapStringValue(lppeInfo->hsProgram),
			HeapStringValue(lppeInfo->hsArgs),
			FALSE
		);

		if (NULL_OBJECT == lppeInfo->hProcess)
		{
			PostQuitMessage(2);
		}

		WaitForSingleObject(lppeInfo->hProcess, INFINITE_WAIT_TIME);
		lStatus = GetProcessReturnStatus(lppeInfo->hProcess);

		*(lpppInfo->dlpCalleeData) = GetProcessOutput(lppeInfo->hProcess);

		if (0 == lStatus)
		{
			if (NULLPTR != lppeInfo->lpprOnSuccess)
			{
				SignalEvent(lppeInfo->lpprOnSuccess->hEvent);
				ResetEvent(lppeInfo->lpprOnSuccess->hEvent);
			}
		}
		else 
		{
			if (NULLPTR != lppeInfo->lpprOnError)
			{
				SignalEvent(lppeInfo->lpprOnError->hEvent);
				ResetEvent(lppeInfo->lpprOnError->hEvent);
			}
		}

		DestroyObject(lppeInfo->hProcess);
	}
}





PODNET_API
LPVOID
RegisterEvent(
	_In_ 		HANDLE 		hModule,
	_In_Opt_ 	LPVOID 		lpParam
){
	UNREFERENCED_PARAMETER(hModule);

	LPPODREGISTER lpprInfo;
	LPPROCESS_EVENT lppeInfo;

	lpprInfo = (LPPODREGISTER)lpParam;
	lppeInfo = *(lpprInfo->dlpUserData);

	/* Parse Type */
	if (0 == StringCompare(
		HeapStringValue(lpprInfo->hsEvent),
		"OnSuccess"
	)){ lppeInfo->lpprOnSuccess = lpprInfo; }
	else if (0 == StringCompare(
		HeapStringValue(lpprInfo->hsEvent),
		"OnError"
	)){ lppeInfo->lpprOnError = lpprInfo; }
	else
	{
		CSTRING csBuffer[8192];
		ZeroMemory(csBuffer, sizeof(csBuffer));

		StringPrintFormatSafe(
			csBuffer,
			sizeof(csBuffer) - 1,
			"%s is not a valid ProcessEvent!\n",
			HeapStringValue(lpprInfo->hsEvent)
		);

		WriteFile(GetStandardError(), ANSI_RED, 0);
		WriteFile(GetStandardError(), csBuffer, 0);
		WriteFile(GetStandardError(), ANSI_RESET, 0);

		WriteLog(
			GetState()->hLog,
			csBuffer,
			LOG_FATAL,
			0
		);

		PostQuitMessage(1);
	}
	return NULLPTR;
}




PODNET_API
LPVOID 
New(
	_In_ 		HANDLE 		hModule,
	_In_Opt_ 	LPVOID 		lpParam
){
	UNREFERENCED_PARAMETER(hModule);

	LPPODPARAM lpppPod;
	LPPROCESS_EVENT lppeInfo;
	DLPSTR dlpszSplit;
	UARCHLONG ualSize, ualIndex;

	lpppPod = (LPPODPARAM)lpParam;
	lppeInfo = GlobalAllocAndZero(sizeof(PROCESS_EVENT));

	ualSize = StringSplit(
		HeapStringValue(lpppPod->hsParam),
		",",
		&dlpszSplit
	);

	lppeInfo->hsProgram = CreateHeapString(dlpszSplit[0]);
	
	if (1 < ualSize)
	{ lppeInfo->hsArgs = CreateHeapString(dlpszSplit[1]); }

	if (2 < ualSize)
	{
		for (
			ualIndex = 2;
			ualIndex < ualSize;
			ualIndex++
		){ HeapStringAppend(
			lppeInfo->hsArgs,
			dlpszSplit[ualIndex]
		);}
	}

	*(lpppPod->dlpUserData) = (LPVOID)lppeInfo;

	lppeInfo->hThread = CreateThread(__Proc, lpppPod, NULLPTR);
	return NULLPTR;
}