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

	WriteLog(
		GetState()->hLog,
		"Loaded Print Module\n",
		LOG_INFO,
		0
	);

	return NULLPTR;
}




PODOMATION_MODULE
LPVOID
String(
	_In_Opt_ 	LPVOID 		lpParam
){
	LPPODPARAM lpppInfo;
	lpppInfo = (LPPODPARAM)lpParam;
	PrintFormat("%s", HeapStringValue(lpppInfo->hsParam));
	return NULLPTR;
}




PODOMATION_MODULE
LPVOID
StringLine(
	_In_Opt_ 	LPVOID 		lpParam
){
	LPPODPARAM lpppInfo;
	lpppInfo = (LPPODPARAM)lpParam;
	PrintFormat("%s\n", HeapStringValue(lpppInfo->hsParam));
	return NULLPTR;
}



PODOMATION_MODULE
LPVOID
StringRed(
	_In_Opt_ 	LPVOID 		lpParam
){
	LPPODPARAM lpppInfo;
	lpppInfo = (LPPODPARAM)lpParam;
	PrintFormat(ANSI_RED "%s" ANSI_RESET, HeapStringValue(lpppInfo->hsParam));
	return NULLPTR;
}




PODOMATION_MODULE
LPVOID
StringRedLine(
	_In_Opt_ 	LPVOID 		lpParam
){
	LPPODPARAM lpppInfo;
	lpppInfo = (LPPODPARAM)lpParam;
	PrintFormat(ANSI_RED "%s\n" ANSI_RESET, HeapStringValue(lpppInfo->hsParam));
	return NULLPTR;
}




PODOMATION_MODULE
LPVOID
StringBlue(
	_In_Opt_ 	LPVOID 		lpParam
){
	LPPODPARAM lpppInfo;
	lpppInfo = (LPPODPARAM)lpParam;
	PrintFormat(ANSI_BLUE "%s" ANSI_RESET, HeapStringValue(lpppInfo->hsParam));
	return NULLPTR;
}




PODOMATION_MODULE
LPVOID
StringBlueLine(
	_In_Opt_ 	LPVOID 		lpParam
){
	LPPODPARAM lpppInfo;
	lpppInfo = (LPPODPARAM)lpParam;
	PrintFormat(ANSI_BLUE "%s\n" ANSI_RESET, HeapStringValue(lpppInfo->hsParam));
	return NULLPTR;
}




PODOMATION_MODULE
LPVOID
StringGreen(
	_In_Opt_ 	LPVOID 		lpParam
){
	LPPODPARAM lpppInfo;
	lpppInfo = (LPPODPARAM)lpParam;
	PrintFormat(ANSI_GREEN "%s" ANSI_RESET, HeapStringValue(lpppInfo->hsParam));
	return NULLPTR;
}




PODOMATION_MODULE
LPVOID
StringGreenLine(
	_In_Opt_ 	LPVOID 		lpParam
){
	LPPODPARAM lpppInfo;
	lpppInfo = (LPPODPARAM)lpParam;
	PrintFormat(ANSI_GREEN "%s\n" ANSI_RESET, HeapStringValue(lpppInfo->hsParam));
	return NULLPTR;
}