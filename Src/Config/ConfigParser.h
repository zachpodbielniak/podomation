#ifndef PODOMATION_CONFIGPARSER_H
#define PODOMATION_CONFIGPARSER_H


#include "../Prereqs.h"
#include "../TypeDefs.h"
#include "../Defs.h"
#include "../State/State.h"
#include "../Pod/Pod.h"



_Success_(return != FALSE, _Interlocked_Operation_)
PODOMATION_API
BOOL
ParseConfig(
	VOID
);



#endif