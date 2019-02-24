#include <PodNet/PodNet.h>
#include "../Src/Pod/Pod.h"
#include "../Src/State/State.h"


typedef struct __TIMER_EVENT
{
	ULONGLONG 		ullTickTime;
} TIMER_EVENT, *LPTIMER_EVENT;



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
__OnTick(
	_In_Opt_ 	LPVOID 		lpParam
){
	LPPODREGISTER lpprInfo;
	LPTIMER_EVENT lpteInfo;
	ULONGLONG ullTick;

	lpprInfo = (LPPODREGISTER)lpParam;
	lpteInfo = *(lpprInfo->dlpUserData);
	ullTick = lpteInfo->ullTickTime;

	Sleep(ullTick);
	INFINITE_LOOP()
	{
		SignalEvent(lpprInfo->hEvent);
		ResetEvent(lpprInfo->hEvent);
		Sleep(ullTick);
	}

	return NULLPTR;
}




PODNET_API
LPVOID
RegisterEvent(
	_In_ 		HANDLE 		hModule,
	_In_Opt_ 	LPVOID 		lpParam
){
	UNREFERENCED_PARAMETER(hModule);

	LPPODREGISTER lpprInfo;
	lpprInfo = (LPPODREGISTER)lpParam;

	PrintFormat("RegisterEvent(): %s\n", HeapStringValue(lpprInfo->hsEvent));

	/* Parse Type */
	if (0 == StringCompare(
		HeapStringValue(lpprInfo->hsEvent),
		"OnTick"
	)){ CreateThread(__OnTick, lpprInfo, 0); }
	else
	{
		CSTRING csBuffer[8192];
		ZeroMemory(csBuffer, sizeof(csBuffer));

		StringPrintFormatSafe(
			csBuffer,
			sizeof(csBuffer) - 1,
			"%s is not a valid TimerEvent!\n",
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
	LPTIMER_EVENT lpteInfo;

	lpppPod = (LPPODPARAM)lpParam;
	lpteInfo = GlobalAllocAndZero(sizeof(TIMER_EVENT));

	StringScanFormat(
		HeapStringValue(lpppPod->hsParam),
		"%lu",
		&(lpteInfo->ullTickTime)
	);

	*(lpppPod->dlpUserData) = (LPVOID)lpteInfo;

	PrintFormat("Creating New Timer With Tick Of %lu\n", lpteInfo->ullTickTime);

	return NULLPTR;
}