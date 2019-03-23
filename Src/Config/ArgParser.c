#include "ArgParser.h"




_Success_(return != FALSE, _Interlocked_Operation_)
PODOMATION_API
BOOL
ParseArgs(
	VOID
){
	UARCHLONG ualIterator;
	LPSTR lpszIterator, lpszParam;
	CSTRING csBuffer[8192];

	lpszIterator = NULLPTR;
	lpszParam = NULLPTR;

	for (
		ualIterator = 0;
		ualIterator < (UARCHLONG)GetState()->lArgCount;
		ualIterator++
	){
		ZeroMemory(csBuffer, sizeof(csBuffer));
		lpszIterator = GetState()->dlpszArgValues[ualIterator];

		if (
			ualIterator < (UARCHLONG)(GetState()->lArgCount -1) &&
			'-' != *(GetState()->dlpszArgValues[ualIterator + 1])
		){ lpszParam = GetState()->dlpszArgValues[ualIterator + 1]; }


		/* Config File */
		if (
			0 == StringCompare("-c", lpszIterator) ||
			0 == StringCompare("--config", lpszIterator)
		){
			
			GetState()->hConfigFile = OpenFile(lpszParam, FILE_PERMISSION_READ, 0);

			if (NULL_OBJECT == GetState()->hConfigFile)
			{
				StringPrintFormatSafe(
					csBuffer,
					sizeof(csBuffer) - 1,
					"Could not open config file %s.\n",
					lpszParam
				);

				WriteLog(
					GetState()->hLog,
					csBuffer,
					LOG_ERROR,
					0
				);
			}
			else
			{
				StringPrintFormatSafe(
					csBuffer,
					sizeof(csBuffer) - 1,
					"Opened config file %s.\n",
					lpszParam
				);

				WriteLog(
					GetState()->hLog,
					csBuffer,
					LOG_INFO,
					0
				);
			}
		}	

		

	}

	return TRUE;
}