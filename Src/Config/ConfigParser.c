#include "ConfigParser.h"


typedef enum __TOKEN_TYPE
{
	TOKEN_TYPE_UNKNOWN		= 0,
	TOKEN_TYPE_OPEN_PAREN,
	TOKEN_TYPE_CLOSE_PAREN,
	TOKEN_TYPE_EQUALS,
	TOKEN_TYPE_END
} TOKEN_TYPE;


GLOBAL_VARIABLE LPSTR dlpszSplitters[] = {
	" ", "\t", "\n", "(", ")", "=", ";"
};


TOKEN lptknData[] = {
	{"(", TOKEN_TYPE_OPEN_PAREN},
	{")", TOKEN_TYPE_CLOSE_PAREN},
	{"=", TOKEN_TYPE_EQUALS},
	{";", TOKEN_TYPE_END}
};



typedef enum __PARSE_STATE
{
	STATE_LITERAL		= 0,
	STATE_OPEN_PAREN,
	STATE_CLOSE_PAREN,
	STATE_EQUAL,

	/* Assignment */
	STATE_TABLE_SIZE,
	STATE_TABLE_SIZE_EQUAL,

	STATE_ERROR		= MAX_ULONG
} PARSE_STATE;




INTERNAL_OPERATION
VOID
__ReadConfig(
	VOID
){
	UARCHLONG ualFileSize;
	ualFileSize = GetFileSize(GetState()->hConfigFile);
	GetState()->lpszConfig = GlobalAllocAndZero(ualFileSize + 1);
	ReadWholeFile(GetState()->hConfigFile, &(GetState()->lpszConfig), 0);
}




INTERNAL_OPERATION
MACHINESTATE
__ParserEqual(
	_In_		HANDLE 		hParser,
	_In_ 		MACHINESTATE	msCurrent,
	_In_		LEXEME 		lxLeft,
	_In_ 		LEXEME 		lxRight,
	_In_ 		TOKENFLAG 	tfType,
	_In_Opt_ 	LPVOID 		lpData
){
	UNREFERENCED_PARAMETER(hParser);
	UNREFERENCED_PARAMETER(lxLeft);
	UNREFERENCED_PARAMETER(lxRight);
	UNREFERENCED_PARAMETER(tfType);
	UNREFERENCED_PARAMETER(lpData);

	MACHINESTATE msNew;
	msNew = msCurrent;

	switch ((UARCHLONG)msCurrent)
	{
		case STATE_TABLE_SIZE:
		{
			msNew = STATE_TABLE_SIZE_EQUAL;
			break;
		}

		default:
		{ break; }
	}

	return msNew;
}




INTERNAL_OPERATION
MACHINESTATE
__ParserLiteral(
	_In_		HANDLE 		hParser,
	_In_ 		MACHINESTATE	msCurrent,
	_In_		LEXEME 		lxLeft,
	_In_ 		LEXEME 		lxRight,
	_In_ 		TOKENFLAG 	tfType,
	_In_Opt_ 	LPVOID 		lpData
){
	UNREFERENCED_PARAMETER(hParser);
	UNREFERENCED_PARAMETER(lxRight);
	UNREFERENCED_PARAMETER(lpData);

	MACHINESTATE msNew;
	msNew = msCurrent;

	if ('\0' == *lxLeft && '\0' == *lxRight)
	{ return msCurrent; }

	switch((UARCHLONG)msCurrent)
	{
		case STATE_CLOSE_PAREN:
		case STATE_OPEN_PAREN:
		case STATE_LITERAL:
		{ break; }

		case STATE_TABLE_SIZE_EQUAL:
		{
			UARCHLONG ualX;

			StringScanFormat(lxLeft, "%lu", &ualX);
			PrintFormat("Table size is: %lu\n", ualX);
			break;
		}

		/* Define The Size Of The Hash Table */
		case MACHINE_STATE_NULL:
		{	
			if (0 != StringCompare(lxLeft, "TableSize"))
			{
				WriteLog(
					GetState()->hLog, 
					"TableSize must be the first entry in the config file.\n", 
					LOG_ERROR, 
					0
				);

				WriteFile(GetStandardError(), ANSI_RED, 0);
				WriteFile(GetStandardError(), "First entry in config file must be TableSize\n", 0);
				WriteFile(GetStandardError(), ANSI_RESET, 0);

				DestroyObject(GetState()->hLog);
				PostQuitMessage(1);
			}

			msNew = STATE_TABLE_SIZE;
			break;
		}		
	}

	return msNew;
}



_Success_(return != FALSE, _Interlocked_Operation_)
PODOMATION_API
BOOL
ParseConfig(
	VOID
){
	GetState()->hLexer = CreateLexer(
		8192,
		dlpszSplitters,
		sizeof(dlpszSplitters) / sizeof(*dlpszSplitters)
	);

	GetState()->hTokenTable = CreateTokenTable(lptknData, sizeof(lptknData) / sizeof(*lptknData));
	GetState()->hParser = CreateParser(GetState()->hLexer, GetState()->hTokenTable);

	ParserRegisterCallback(
		GetState()->hParser,
		TOKEN_TYPE_UNKNOWN,
		__ParserLiteral,
		NULLPTR
	);

	ParserRegisterCallback(
		GetState()->hParser,
		TOKEN_TYPE_EQUALS,
		__ParserEqual,
		NULLPTR
	);


	__ReadConfig();
	ParserSetText(GetState()->hParser, GetState()->lpszConfig);

	Parse(GetState()->hParser);
	return WaitForSingleObject(GetState()->hParser, INFINITE_WAIT_TIME);
}