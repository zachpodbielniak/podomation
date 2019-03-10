#include <PodNet/PodNet.h>
#include <Podomation/Pod/Pod.h>
#include <Podomation/State/State.h>


#define POWER_STATUS_HOST		"iot.podbielniak.com"
#define POWER_STATUS_URL		"/_/PowerStatus/"


typedef struct __POWER_STATUS_EVENT
{
	HANDLE 			hThread;
	HANDLE 			hProcess;
	LPPODREGISTER		lpprOnSuccess;
	LPPODREGISTER 		lpprOnOutage;
	HVECTOR 		hvOnSuccess;
	HVECTOR 		hvOnOutage;
	UARCHLONG		ualWaitTime;
	BOOL 			bOutage;
} POWER_STATUS_EVENT, *LPPOWER_STATUS_EVENT;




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
		"Loaded PowerStatusEvent Module\n",
		LOG_INFO,
		0
	);

	return NULLPTR;
}




PODNET_API
LPVOID
__Proc(
	_In_Opt_	LPVOID 		lpParam
){
	LPPODPARAM lpppInfo;
	LPPOWER_STATUS_EVENT lppseInfo;
	HANDLE hRequest;
	UARCHLONG ualIndex;

	lpppInfo = (LPPODPARAM)lpParam;
	lppseInfo = *(lpppInfo->dlpUserData);

	hRequest = CreateHttpsRequest(
		HTTP_REQUEST_GET,
		HTTP_VERSION_1_1,
		POWER_STATUS_HOST,
		443,
		POWER_STATUS_URL,
		HTTP_CONNECTION_KEEP_ALIVE,
		NULLPTR,
		HTTP_ACCEPT_PLAIN_TEXT,
		FALSE,
		TRUE
	);

	INFINITE_LOOP()
	{
		CSTRING csRequest[8192];

		ZeroMemory(csRequest, sizeof(csRequest));
		ExecuteHttpsRequest(
			hRequest,
			csRequest,
			sizeof(csRequest) - 1,
			NULLPTR
		);

		if (0 == StringCompare(csRequest, "ONLINE\n"))
		{
			for (
				ualIndex = 0;
				ualIndex < VectorSize(lppseInfo->hvOnSuccess);
				ualIndex++
			){
				LPPODREGISTER lpX;
				lpX = *(LPPODREGISTER*)VectorAt(lppseInfo->hvOnSuccess, ualIndex);

				if (NULLPTR != lpX)
				{
					SignalEvent(lpX->hEvent);
					ResetEvent(lpX->hEvent);
				}
			}
		}
		else
		{
			for (
				ualIndex = 0;
				ualIndex < VectorSize(lppseInfo->hvOnOutage);
				ualIndex++
			){
				LPPODREGISTER lpX;
				lpX = *(LPPODREGISTER*)VectorAt(lppseInfo->hvOnOutage, ualIndex);

				if (NULLPTR != lpX)
				{
					SignalEvent(lpX->hEvent);
					ResetEvent(lpX->hEvent);
				}
			}
		}
		

		Sleep(lppseInfo->ualWaitTime);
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
	LPPOWER_STATUS_EVENT lppseInfo;

	lpprInfo = (LPPODREGISTER)lpParam;
	lppseInfo = *(lpprInfo->dlpUserData);

	/* Parse Type */
	if (0 == StringCompare(
		HeapStringValue(lpprInfo->hsEvent),
		"OnSuccess"
	)){ VectorPushBack(lppseInfo->hvOnSuccess, &lpprInfo, 0); }
	else if (0 == StringCompare(
		HeapStringValue(lpprInfo->hsEvent),
		"OnOutage"
	)){ VectorPushBack(lppseInfo->hvOnOutage, &lpprInfo, 0); }
	else
	{
		CSTRING csBuffer[8192];
		ZeroMemory(csBuffer, sizeof(csBuffer));

		StringPrintFormatSafe(
			csBuffer,
			sizeof(csBuffer) - 1,
			"%s is not a valid PowerStatus Event!\n",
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
	LPPOWER_STATUS_EVENT lppseInfo;

	lpppPod = (LPPODPARAM)lpParam;
	lppseInfo = GlobalAllocAndZero(sizeof(POWER_STATUS_EVENT));

	StringScanFormat(
		HeapStringValue(lpppPod->hsParam),
		"%lu",
		&(lppseInfo->ualWaitTime)
	);

	lppseInfo->hvOnSuccess = CreateVector(16, sizeof(LPPOWER_STATUS_EVENT), 0);
	lppseInfo->hvOnOutage = CreateVector(16, sizeof(LPPOWER_STATUS_EVENT), 0);

	*(lpppPod->dlpUserData) = (LPVOID)lppseInfo;

	lppseInfo->hThread = CreateThread(__Proc, lpppPod, NULLPTR);
	return NULLPTR;
}
