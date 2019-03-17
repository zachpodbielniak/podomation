#include <PodNet/PodNet.h>
#include <Podomation/Pod/Pod.h>
#include <Podomation/State/State.h>
#include <mpd/client.h>




#define MPC_BASIC_COMMAND_BODY(CMD)							\
	LPPODPARAM lpppInfo;								\
	USHORT usPort;									\
	DLPSTR dlpszSplit;								\
	UARCHLONG ualCount;								\
	struct mpd_connection *mcConn;							\
											\
											\
	lpppInfo = (LPPODPARAM)lpParam;							\
	usPort = 0;									\
											\
	ualCount = StringSplit(								\
		HeapStringValue(lpppInfo->hsParam),					\
		",",									\
		&dlpszSplit								\
	);										\
											\
	if (2 != ualCount)								\
	{										\
		WriteFile(GetStandardOut(), "Expecting two parameters.\n", 0);		\
		PostQuitMessage(2);							\
	}										\
											\
	StringScanFormat(								\
		dlpszSplit[1],								\
		"%hu",									\
		&usPort									\
	);										\
											\
	mcConn = mpd_connection_new(							\
		dlpszSplit[0],								\
		usPort,									\
		1000									\
	);										\
											\
	mpd_send_command(mcConn, (CMD), NULL);						\
	mpd_connection_free(mcConn);							\
	DestroySplitString(dlpszSplit);							\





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
		"Loaded Mpd Module\n",
		LOG_INFO,
		0
	);

	return NULLPTR;
}






PODOMATION_MODULE
LPVOID
Pause(
	_In_Opt_ 	LPVOID 		lpParam
){
	MPC_BASIC_COMMAND_BODY("pause");
	return NULLPTR;
}




PODOMATION_MODULE
LPVOID
Play(
	_In_Opt_ 	LPVOID 		lpParam
){
	MPC_BASIC_COMMAND_BODY("play");
	return NULLPTR;
}




PODOMATION_MODULE
LPVOID
Stop(
	_In_Opt_ 	LPVOID 		lpParam
){
	MPC_BASIC_COMMAND_BODY("stop");
	return NULLPTR;
}




PODOMATION_MODULE
LPVOID
SetVolume(
	_In_Opt_ 	LPVOID 		lpParam
){
	LPPODPARAM lpppInfo;								
	USHORT usPort;									
	ULONG ulVolume;
	DLPSTR dlpszSplit;								
	UARCHLONG ualCount;
	struct mpd_connection *mcConn;							
											
											
	lpppInfo = (LPPODPARAM)lpParam;							
	usPort = 0;									
											
	ualCount = StringSplit(								
		HeapStringValue(lpppInfo->hsParam),					
		",",									
		&dlpszSplit								
	);										
											
	if (3 != ualCount)								
	{										
		WriteFile(GetStandardOut(), "Expecting two parameters.\n", 0);		
		PostQuitMessage(2);							
	}										
											
	StringScanFormat(								
		dlpszSplit[1],								
		"%hu",									
		&usPort									
	);

	StringScanFormat(
		dlpszSplit[2],
		"%u",
		&ulVolume
	);
											
	mcConn = mpd_connection_new(							
		dlpszSplit[0],								
		usPort,									
		1000									
	);										
											
	mpd_send_set_volume(mcConn, ulVolume);
	mpd_connection_free(mcConn);							
	DestroySplitString(dlpszSplit);							

	return NULLPTR;
}



