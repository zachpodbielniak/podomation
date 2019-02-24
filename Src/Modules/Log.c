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
		"Loaded Log Module\n",
		LOG_INFO,
		0
	);

	return NULLPTR;
}




PODNET_API
LPVOID
WriteInfo(
	_In_Opt_ 	LPVOID 		lpParam
){
	LPPODPARAM lpppInfo;
	CSTRING csBuffer[8192];
	
	lpppInfo = (LPPODPARAM)lpParam;
	ZeroMemory(csBuffer, sizeof(csBuffer));

	StringPrintFormatSafe(
		csBuffer,
		sizeof(csBuffer) - 1,
		"%s\n",
		HeapStringValue(lpppInfo->hsParam)
	);

	WriteLog(
		GetState()->hLog,
		csBuffer,
		LOG_INFO,
		0
	);
	return NULLPTR;
}




PODNET_API
LPVOID
WriteError(
	_In_Opt_ 	LPVOID 		lpParam
){
	LPPODPARAM lpppInfo;
	CSTRING csBuffer[8192];
	
	lpppInfo = (LPPODPARAM)lpParam;
	ZeroMemory(csBuffer, sizeof(csBuffer));

	StringPrintFormatSafe(
		csBuffer,
		sizeof(csBuffer) - 1,
		"%s\n",
		HeapStringValue(lpppInfo->hsParam)
	);

	WriteLog(
		GetState()->hLog,
		csBuffer,
		LOG_ERROR,
		0
	);
	return NULLPTR;
}




PODNET_API
LPVOID
WriteDebug(
	_In_Opt_ 	LPVOID 		lpParam
){
	LPPODPARAM lpppInfo;
	CSTRING csBuffer[8192];
	
	lpppInfo = (LPPODPARAM)lpParam;
	ZeroMemory(csBuffer, sizeof(csBuffer));

	StringPrintFormatSafe(
		csBuffer,
		sizeof(csBuffer) - 1,
		"%s\n",
		HeapStringValue(lpppInfo->hsParam)
	);

	WriteLog(
		GetState()->hLog,
		csBuffer,
		LOG_DEBUG,
		0
	);
	return NULLPTR;
}




PODNET_API
LPVOID
WriteWarning(
	_In_Opt_ 	LPVOID 		lpParam
){
	LPPODPARAM lpppInfo;
	CSTRING csBuffer[8192];
	
	lpppInfo = (LPPODPARAM)lpParam;
	ZeroMemory(csBuffer, sizeof(csBuffer));

	StringPrintFormatSafe(
		csBuffer,
		sizeof(csBuffer) - 1,
		"%s\n",
		HeapStringValue(lpppInfo->hsParam)
	);

	WriteLog(
		GetState()->hLog,
		csBuffer,
		LOG_WARNING,
		0
	);
	return NULLPTR;
}