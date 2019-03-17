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



PODOMATION_MODULE
LPVOID
Send4(
	_In_Opt_ 	LPVOID 		lpParam
){
	LPPODPARAM lpppInfo;
	lpppInfo = (LPPODPARAM)lpParam;

	IPV4_ADDRESS ip4;
	ip4 = CreateIpv4AddressFromString(HeapStringValue(lpppInfo->hsParam));

	PrintFormat("%s has value of %x\n", HeapStringValue(lpppInfo->hsParam), ip4.ulData);
	return NULLPTR;
}