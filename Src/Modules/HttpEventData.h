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


#ifndef HTTP_EVENT_DATA_H
#define HTTP_EVENT_DATA_H


#include <PodNet/PodNet.h>
#include <CRock/CRock.h>


typedef struct __HTTP_EVENT
{
	HANDLE 			hThread;
	HANDLE 			hWebServer;
	DLPSTR 			dlpszBindAddresses;
	LPUSHORT 		lpusPorts;
	UARCHLONG		ualNumberOfAddresses;

	HVECTOR 		hvOnCreate;
} HTTP_EVENT, *LPHTTP_EVENT;




typedef struct __HTTP_EVENT_DATA
{
	LPHTTP_EVENT 		lpheInfo;
	LPREQUEST_DATA		lprdData;
	HTTP_STATUS_CODE 	hscResponse;
} HTTP_EVENT_DATA, *LPHTTP_EVENT_DATA;




typedef struct __HTTP_EVENT_VECTORS
{
	HVECTOR 		hvOnGet;
	HVECTOR 		hvOnPut;
	HVECTOR 		hvOnPost;
	HVECTOR 		hvOnDelete;
} HTTP_EVENT_VECTORS, *LPHTTP_EVENT_VECTORS;


#endif