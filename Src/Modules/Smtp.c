#include <PodNet/PodNet.h>
#include <PodNet/CNetworking/CSmtp.h>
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
Send(
	_In_Opt_ 	LPVOID 		lpParam
){
	LPPODPARAM lpppInfo;
	lpppInfo = (LPPODPARAM)lpParam;

	HANDLE hSmtp;
	CSTRING csFrom[512];
	CSTRING csTo[512];
	CSTRING csSubject[512];
	CSTRING csBody[512];
	DLPSTR dlpszSplit;
	UARCHLONG ualCount;

	ZeroMemory(csFrom, sizeof(csFrom));
	ZeroMemory(csTo, sizeof(csTo));
	ZeroMemory(csSubject, sizeof(csSubject));
	ZeroMemory(csBody, sizeof(csBody));

	ualCount = StringSplit(
		HeapStringValue(lpppInfo->hsParam),
		",",
		&dlpszSplit
	);

	if (4 != ualCount)
	{ 
		DestroySplitString(dlpszSplit);
		WriteFile(GetStandardOut(), ANSI_RED "Send() was not called with 4 parameters!\n" ANSI_RESET, 0);

		DestroyObject(GetState()->hLog);
		PostQuitMessage(2);
	}

	StringCopySafe(csFrom, dlpszSplit[0], sizeof(csFrom) - 1);
	StringCopySafe(csTo, dlpszSplit[1], sizeof(csTo) - 1);
	StringCopySafe(csSubject, dlpszSplit[2], sizeof(csSubject) - 1);
	StringCopySafe(csBody, dlpszSplit[3], sizeof(csBody) - 1);

	hSmtp = CreateSmtpConnection(
		SMTP_PROTOCOL_SSL,
		"disroot.org",
		NULLPTR,
		NULLPTR,
		TRUE,
		FALSE
	);

	SendEmail(
		hSmtp,
		csFrom,
		csTo,
		NULLPTR,
		csSubject,
		csBody
	);

	DestroyObject(hSmtp);
	return NULLPTR;
}