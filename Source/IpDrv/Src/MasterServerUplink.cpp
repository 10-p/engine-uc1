/*============================================================================
	MasterServerUplink.cpp: UC1's master-server uplink natives. Not ported: each logs UC1_NOT_PORTED with
	its Title Update address.
============================================================================*/

#include "UnIpDrv.h"

UBOOL AMasterServerUplink::Poll( INT WaitTime )
{
	return 0;
}

// native function Reconnect()
void AMasterServerUplink::execReconnect( FFrame& Stack, RESULT_DECL )
{
	guard(AMasterServerUplink::execReconnect);
	P_FINISH;
	UC1_NOT_PORTED( 0x001f0ae0, TEXT("AMasterServerUplink::execReconnect") );
	unguard;
}

// native event LogStatLine( string StatLine )
void AMasterServerUplink::execLogStatLine( FFrame& Stack, RESULT_DECL )
{
	guard(AMasterServerUplink::execLogStatLine);
	P_GET_STR(StatLine);
	P_FINISH;
	UC1_NOT_PORTED( 0x001f0650, TEXT("AMasterServerUplink::execLogStatLine") );
	unguard;
}

IMPLEMENT_CLASS(AMasterServerUplink);
