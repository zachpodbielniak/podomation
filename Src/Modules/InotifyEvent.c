/*


 ____           _                       _   _             
|  _ \ ___   __| | ___  _ __ ___   __ _| |_(_) ___  _ __
| |_) / _ \ / _` |/ _ \| '_ ` _ \ / _` | __| |/ _ \| '_ \
|  __/ (_) | (_| | (_) | | | | | | (_| | |_| | (_) | | | |
|_|   \___/ \__,_|\___/|_| |_| |_|\__,_|\__|_|\___/|_| |_|

Modular Event-Based Handler In C.
Copyright (C) 2019 Zach Podbielniak

This program is free software: you can redistribute it and/or modify
it under the terms of the GNU Affero General Public License as
published by the Free Software Foundation, either version 3 of the
License, or (at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU Affero General Public License for more details.

You should have received a copy of the GNU Affero General Public License
along with this program.  If not, see <https://www.gnu.org/licenses/>.


*/


#include <PodNet/PodNet.h>
#include <sys/inotify.h>
#include <Podomation/Pod/Pod.h>
#include <Podomation/State/State.h>



typedef struct __INOTIFY_EVENT
{
	HANDLE 		hThread;
	HSTRING		hsDir;
	LONG 		lFd;

	HVECTOR 	hvOnModify;
	HVECTOR 	hvOnAttrib;
	HVECTOR 	hvOnCloseWrite;
	HVECTOR 	hvOnCloseNoWrite;
	HVECTOR 	hvOnOpen;
	HVECTOR		hvOnMovedFrom;
	HVECTOR 	hvOnMovedTo;
	HVECTOR 	hvOnCreate;
	HVECTOR 	hvOnDelete;
	HVECTOR 	hvOnDeleteSelf;
	HVECTOR 	hvOnMoveSelf;
	HVECTOR 	hvOnStart;
} INOTIFY_EVENT, *LPINOTIFY_EVENT;




PODOMATION_MODULE
LPVOID
OnCreate(
	_In_ 		HANDLE 			hModule,
	_In_Opt_ 	LPVOID 			lpParam
){
	UNREFERENCED_PARAMETER(hModule);
	UNREFERENCED_PARAMETER(lpParam);

	WriteLog(
		GetState()->hLog,
		"Loaded InotifyEvent Module\n",
		LOG_INFO,
		0
	);

	return NULLPTR;
}




PODOMATION_MODULE
LPVOID
__InotifyProc(
	_In_Opt_	LPVOID 			lpParam
){
	LPPODPARAM lpppInfo;
	LPINOTIFY_EVENT lpieInfo;
	LPPODREGISTER lpprIndex;
	UARCHLONG ualIndex;
	CHAR cBuf[4096] __attribute__ ((aligned(__alignof__(struct inotify_event))));
	struct inotify_event *ieEvt;
	LPSTR lpszData;
	ARCHLONG alLength;

	lpppInfo = (LPPODPARAM)lpParam;
	lpieInfo = *(lpppInfo->dlpUserData);

	for (
		ualIndex = 0;
		ualIndex < VectorSize(lpieInfo->hvOnStart);
		ualIndex++
	){
		lpprIndex = VectorAt(lpieInfo->hvOnStart, ualIndex);

		if (NULLPTR == lpprIndex)
		{ continue; }

		SignalEvent(lpprIndex->hEvent);
		ResetEvent(lpprIndex->hEvent);
	}

	INFINITE_LOOP()
	{
		alLength = read(lpieInfo->lFd, cBuf, sizeof(cBuf));
		if (-1 == alLength)
		{ 
			WriteFile(GetStandardError(), "Read Failure On INOTIFY_EVENT\n", 0);
			PostQuitMessage(3);
		}

		if (0 == alLength)
		{ continue; }

		for (
			lpszData = cBuf;
			lpszData < (cBuf + alLength);
			lpszData += sizeof(struct inotify_event)
		){
			ieEvt = (struct inotify_event *)lpszData;
			lpszData += ieEvt->len;

			ieEvt->
		}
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
	LPHTTP_EVENT lpheInfo;
	DLPSTR dlpszSplit;
	UARCHLONG ualCount;

	lpprInfo = (LPPODREGISTER)lpParam;
	lpheInfo = *(lpprInfo->dlpUserData);

	/* Parse Type */
	if (0 == StringCompare(
		HeapStringValue(lpprInfo->hsEvent),
		"OnCreate"
	)){ VectorPushBack(lpheInfo->hvOnCreate, &lpprInfo, 0); }
	else if (0 == StringCompare(
		HeapStringValue(lpprInfo->hsEvent),
		"OnGet"
	)){ }
	else if (0 == StringCompare(
		HeapStringValue(lpprInfo->hsEvent),
		"OnPut"
	)){ 
		DefineHttpUriProc(
			lpheInfo->hWebServer,
			"/",
			HTTP_METHOD_PUT,
			__HttpRequestHandler,
			lpprInfo
		);
	}
	else if (0 == StringCompare(
		HeapStringValue(lpprInfo->hsEvent),
		"OnPost"
	)){ 
		DefineHttpUriProc(
			lpheInfo->hWebServer,
			"/",
			HTTP_METHOD_POST,
			__HttpRequestHandler,
			lpprInfo
		);
	}
	else if (0 == StringCompare(
		HeapStringValue(lpprInfo->hsEvent),
		"OnDelete"
	)){ 
		DefineHttpUriProc(
			lpheInfo->hWebServer,
			"/",
			HTTP_METHOD_DELETE,
			__HttpRequestHandler,
			lpprInfo
		);
	}
	else
	{
		/* Error */
	}
	return NULLPTR;
}




PODOMATION_MODULE
LPVOID 
New(
	_In_ 		HANDLE 		hModule,
	_In_Opt_ 	LPVOID 		lpParam
){
	UNREFERENCED_PARAMETER(hModule);

	LPPODPARAM lpppPod;
	LPINOTIFY_EVENT lpieInfo;
	DLPSTR dlpszSplit;
	UARCHLONG ualCount;

	lpppPod = (LPPODPARAM)lpParam;
	lpieInfo = GlobalAllocAndZero(sizeof(INOTIFY_EVENT));

	ualCount = StringSplit(
		HeapStringValue(lpppPod->hsParam),
		",",
		&dlpszSplit
	);

	if (1 != ualCount)
	{
		WriteFile(GetStandardOut(), ANSI_RED "Expected two arguments InotifyEvent:New(<DIR/FILE>)\n" ANSI_RESET, 0);
		DestroyObject(GetState()->hLog);
		PostQuitMessage(2);
	}

	lpieInfo->lFd = inotify_init();
	inotify_add_watch(
		lpieInfo->lFd,
		dlpszSplit[0],
		IN_ALL_EVENTS
	);

	*(lpppPod->dlpUserData) = (LPVOID)lpieInfo;

	lpieInfo->hThread = CreateThread(__InotifyProc, lpppPod, NULLPTR);
	return NULLPTR;
}
