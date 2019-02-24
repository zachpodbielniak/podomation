#include <PodNet/PodNet.h>
#include <Podomation/Pod/Pod.h>
#include <Podomation/State/State.h>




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
		"Loaded Print Module\n",
		LOG_INFO,
		0
	);

	return NULLPTR;
}




PODNET_API
LPVOID
String(
	_In_Opt_ 	LPVOID 		lpParam
){
	LPPODPARAM lpppInfo;
	lpppInfo = (LPPODPARAM)lpParam;
	PrintFormat("%s", HeapStringValue(lpppInfo->hsParam));
	return NULLPTR;
}




PODNET_API
LPVOID
StringLine(
	_In_Opt_ 	LPVOID 		lpParam
){
	LPPODPARAM lpppInfo;
	lpppInfo = (LPPODPARAM)lpParam;
	PrintFormat("%s\n", HeapStringValue(lpppInfo->hsParam));
	return NULLPTR;
}