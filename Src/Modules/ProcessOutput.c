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
		"Loaded ProcessOutput Module\n",
		LOG_INFO,
		0
	);

	return NULLPTR;
}




PODOMATION_MODULE
LPVOID
Print(
	_In_Opt_ 	LPVOID 		lpParam
){
	LPPODPARAM lpppInfo;
	CSTRING csBuffer[8192];
	LPSTR lpszBuffer;

	lpppInfo = (LPPODPARAM)lpParam;
	ZeroMemory(csBuffer, sizeof(csBuffer));
	lpszBuffer = (LPSTR)csBuffer;

	if (NULLPTR != lpppInfo->dlpCalleeData)
	{
		while (-1 != ReadLineFromFile(
			*(lpppInfo->dlpCalleeData), 
			&lpszBuffer, 
			sizeof(csBuffer) - 1, 
			0
		)){
			PrintFormat("%s", lpszBuffer);
			ZeroMemory(csBuffer, sizeof(csBuffer));
		}
	}

	return NULLPTR;
}