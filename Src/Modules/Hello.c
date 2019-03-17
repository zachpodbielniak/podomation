#include <PodNet/PodNet.h>
#include <Podomation/Pod/Pod.h>
#include <Podomation/State/State.h>



PODOMATION_MODULE
LPVOID
OnCreate(
	_In_ 		HANDLE 		hModule,
	_In_Opt_ 	LPVOID 		lpParam
){
	UNREFERENCED_PARAMETER(hModule);
	UNREFERENCED_PARAMETER(lpParam);

	PrintFormat("Loaded HelloModule\n");
	return NULLPTR;
}




INTERNAL_OPERATION
LPVOID
__OnReceive(
	_In_Opt_ 	LPVOID 		lpParam
){
	LPPODREGISTER lpprInfo;
	lpprInfo = (LPPODREGISTER)lpParam;

	INFINITE_LOOP()
	{
		Sleep(5000);
		SignalEvent(lpprInfo->hEvent);
		ResetEvent(lpprInfo->hEvent);
	}
	
}




PODOMATION_MODULE
LPVOID
RegisterEvent(
	_In_ 		HANDLE 		hModule,
	_In_Opt_ 	LPVOID 		lpParam
){
	UNREFERENCED_PARAMETER(hModule);
	LPPODREGISTER lpprInfo;
	lpprInfo = (LPPODREGISTER)lpParam;
	
	PrintFormat(
		"POD: %p\nEvent: %p\nEventName: %s\n",
		lpprInfo->hPod,
		lpprInfo->hEvent,
		HeapStringValue(lpprInfo->hsEvent)
	);

	if (0 == StringCompare(HeapStringValue(lpprInfo->hsEvent), "OnReceive"))
	{ CreateThread(__OnReceive, lpprInfo, NULLPTR); }


	return NULLPTR;
}




PODOMATION_MODULE
LPVOID
World(
	_In_ 		HANDLE 		hModule,
	_In_Opt_ 	LPVOID 		lpParam
){
	UNREFERENCED_PARAMETER(hModule);

	LPPODPARAM lpppPod;
	lpppPod = (LPPODPARAM)lpParam;

	PrintFormat(
		"From World(), called with params: %s\n",
		HeapStringValue(lpppPod->hsParam)
	);

	return NULLPTR;
}


PODOMATION_MODULE
LPVOID
Call(
	_In_ 		HANDLE 		hModule,
	_In_Opt_ 	LPVOID 		lpParam
){
	UNREFERENCED_PARAMETER(hModule);
	UNREFERENCED_PARAMETER(lpParam);

	PrintFormat("Called function 'Call()'\n");
	return NULLPTR;
}