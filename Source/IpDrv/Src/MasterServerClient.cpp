/*============================================================================
	MasterServerClient.cpp: UC1's master-server link and client natives. UC1 finds servers through
	System Link; these classes are not ported and log UC1_NOT_PORTED with their Title Update addresses.
============================================================================*/

#include "UnIpDrv.h"

/*-----------------------------------------------------------------------------
	AMasterServerLink
-----------------------------------------------------------------------------*/

// native function bool Poll( int WaitTime )
void AMasterServerLink::execPoll( FFrame& Stack, RESULT_DECL )
{
	guard(AMasterServerLink::execPoll);
	P_GET_INT(WaitTime);
	P_FINISH;
	*(DWORD*)Result = Poll(WaitTime);
	unguard;
}

IMPLEMENT_CLASS(AMasterServerLink);

/*-----------------------------------------------------------------------------
	AMasterServerClient
-----------------------------------------------------------------------------*/

UBOOL AMasterServerClient::Poll( INT WaitTime )
{
	UC1_NOT_PORTED( 0x001eea00, TEXT("AMasterServerClient::Poll") );
	return 0;
}

// native function StartQuery()
void AMasterServerClient::execStartQuery( FFrame& Stack, RESULT_DECL )
{
	guard(AMasterServerClient::execStartQuery);
	P_FINISH;
	UC1_NOT_PORTED( 0x001eeb80, TEXT("AMasterServerClient::execStartQuery") );
	unguard;
}

// native function Stop()
void AMasterServerClient::execStop( FFrame& Stack, RESULT_DECL )
{
	guard(AMasterServerClient::execStop);
	P_FINISH;
	UC1_NOT_PORTED( 0x001eec50, TEXT("AMasterServerClient::execStop") );
	unguard;
}

// native event PingServer( int ServerID, string IP, int Port )
void AMasterServerClient::execPingServer( FFrame& Stack, RESULT_DECL )
{
	guard(AMasterServerClient::execPingServer);
	P_GET_INT(ServerID);
	P_GET_STR(IP);
	P_GET_INT(Port);
	P_FINISH;
	// TU 0x001eecf0: empty on the Xbox.
	unguard;
}

IMPLEMENT_CLASS(AMasterServerClient);
