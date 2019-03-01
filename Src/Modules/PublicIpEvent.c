#include <PodNet/PodNet.h>
#include <Podomation/Pod/Pod.h>
#include <Podomation/State/State.h>



typedef struct __PUBLIC_IP_EVENT
{
	IPV4_ADDRESS		ip4Address;
	IPV6_ADDRESS		ip6Address;
	HANDLE 			hThread;
	HANDLE 			hProcess;
	LPPODREGISTER		lpprOnSame;
	LPPODREGISTER 		lpprOnDifferent;
	BOOL 			bV4;
} PUBLIC_IP_EVENT, *LPPUBLIC_IP_EVENT;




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
		"Loaded PublicIpEvent Module\n",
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
	LPPUBLIC_IP_EVENT lppipeInfo;

	lpppInfo = (LPPODPARAM)lpParam;
	lppipeInfo = *(lpppInfo->dlpUserData);

	INFINITE_LOOP()
	{
		/* IPv6 */
		if (FALSE == lppipeInfo->bV4)
		{
			LPIPV6_ADDRESS lpip6Address;
			lpip6Address = GetCurrentPublicIpv6Address();

			if (NULLPTR == lpip6Address)
			{ PostQuitMessage(10); }

			/* Equal */
			if (0 == CompareMemory(
				lpip6Address,
				&(lppipeInfo->ip6Address),
				sizeof(IPV6_ADDRESS)
			)){
				if (NULLPTR != lppipeInfo->lpprOnSame)
				{
					SignalEvent(lppipeInfo->lpprOnSame->hEvent);
					ResetEvent(lppipeInfo->lpprOnSame->hEvent);
				}
			}
			else
			{
				if (NULLPTR != lppipeInfo->lpprOnDifferent);
				{
					SignalEvent(lppipeInfo->lpprOnDifferent->hEvent);
					ResetEvent(lppipeInfo->lpprOnDifferent->hEvent);
				}
			}

			DestroyIpv6Address(lpip6Address);
		}
		/* IPv4 */
		else
		{
			IPV4_ADDRESS ip4Address;
			ip4Address = GetCurrentPublicIpv4Address();

			if (lppipeInfo->ip4Address.ulData == ip4Address.ulData)
			{
				if (NULLPTR != lppipeInfo->lpprOnSame)
				{
					SignalEvent(lppipeInfo->lpprOnSame->hEvent);
					ResetEvent(lppipeInfo->lpprOnSame->hEvent);
				}
			}
			else
			{
				if (NULLPTR != lppipeInfo->lpprOnDifferent);
				{
					SignalEvent(lppipeInfo->lpprOnDifferent->hEvent);
					ResetEvent(lppipeInfo->lpprOnDifferent->hEvent);
				}
			}
		}

		Sleep(1000);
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
	LPPUBLIC_IP_EVENT lppipeInfo;

	lpprInfo = (LPPODREGISTER)lpParam;
	lppipeInfo = *(lpprInfo->dlpUserData);

	/* Parse Type */
	if (0 == StringCompare(
		HeapStringValue(lpprInfo->hsEvent),
		"OnSame"
	)){ lppipeInfo->lpprOnSame = lpprInfo; }
	else if (0 == StringCompare(
		HeapStringValue(lpprInfo->hsEvent),
		"OnDifferent"
	)){ lppipeInfo->lpprOnDifferent = lpprInfo; }
	else
	{
		CSTRING csBuffer[8192];
		ZeroMemory(csBuffer, sizeof(csBuffer));

		StringPrintFormatSafe(
			csBuffer,
			sizeof(csBuffer) - 1,
			"%s is not a valid PublicEvent!\n",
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
	LPPUBLIC_IP_EVENT lppipeInfo;

	lpppPod = (LPPODPARAM)lpParam;
	lppipeInfo = GlobalAllocAndZero(sizeof(PUBLIC_IP_EVENT));

	if ('\0' != HeapStringValue(lpppPod->hsParam)[0])
	{
		/* IPV4 */
		if (StringInString(HeapStringValue(lpppPod->hsParam), "."))
		{ 
			lppipeInfo->bV4 = TRUE;
			lppipeInfo->ip4Address = CreateIpv4AddressFromString(HeapStringValue(lpppPod->hsParam));
		}
		else
		{ 
			lppipeInfo->bV4 = FALSE;
			InitializeIpv6Address(&(lppipeInfo->ip6Address), HeapStringValue(lpppPod->hsParam)); 
		}
	}
	

	*(lpppPod->dlpUserData) = (LPVOID)lppipeInfo;

	lppipeInfo->hThread = CreateThread(__Proc, lpppPod, NULLPTR);
	return NULLPTR;
}