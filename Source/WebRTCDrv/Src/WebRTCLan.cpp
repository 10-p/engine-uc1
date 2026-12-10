/*=============================================================================
	WebRTCLan.cpp: UC1's System Link on the web (web build only).

	UC1's System Link page (XInterfaceMP.MenuLanGames) lists what IpDrv.ClientBeaconReceiver hears: the receiver
	binds BeaconPort (9777), broadcasts "REPORT" to ServerBeaconPort (8777) once a second, and keeps every answer
	of the form
	    <BeaconProduct> <game port>?XSessionID=<S>?XExchangeKey=<K>?XHostAddr=<A>?BeaconText=<GameInfo.GetBeaconText()>
	for BeaconTimeout (5 s); the answer's source address, with the port from the text, is the row's join address.
	The answer comes from IpDrv.UdpBeacon on a listen server. A browser has no UDP, so neither half could run.

	This file is a System Link at the AUdpLink level, so UC1's script runs unmodified. The frontend's broker
	already knows the servers: the glue's discovery lists the broker's peers (the page's own room) and
	status-pings each for what its host pushed (ue_net_set_listen_status, which UWebRTCNetDriver fills with the
	host's beacon text). A receiver's REPORT is answered once per discovered server, from an address 10.199.0.N
	whose N indexes (from 1) an append-only room table, so that the page's join (a travel to
	"10.199.0.N:7777/<Map>?XSessionID=...?Game=...?LAN") is turned back into the room key by
	UWebRTCNetDriver::InitConnect. The XNet key strings stay empty, as every host's beacon has them off the Xbox.

	Two rules:
	- every ue_net_* call is a synchronous proxy to the browser's main thread: make them only from a link's
	  tick (NextReply), never from inside script (Send is reached from the receiver's script Timer);
	- never ask the glue every frame: discovery is started at most every LAN_DISCOVERY_MIN_INTERVAL and polled
	  at most four times a second.
	An element that owns FStrings is appended with placement new (`new(Array)T(Item)`), never AddItem.
=============================================================================*/

#include "Engine.h"
#include "WebRTCDrv.h"
#include "UdpLinkWeb.h"

// 10.199.0.0/16: private, far from anything a real LAN hands out.
#define LAN_ADDR_BASE				0x0AC70000u
#define LAN_ADDR_MASK				0xFFFF0000u
// The game port in the answer (UdpBeacon sends the port of Level.GetAddressURL()); the room routes the join.
#define LAN_GAME_PORT				7777
// A discovery is a broker request plus a WebRTC status ping per server: not more often than this. The page
// asks every second and gets the cached list; its rows live BeaconTimeout (5 s) after the last answer.
#define LAN_DISCOVERY_MIN_INTERVAL	4.0
// How often a pending discovery is polled (a proxied call).
#define LAN_PUMP_INTERVAL			0.25

struct FLanServer
{
	FString Room, Name, Map, Beacon;
	INT		Players, MaxPlayers, Ping;
	FLanServer() : Players(0), MaxPlayers(0), Ping(0) {}
};

struct FLanLink
{
	const void*	Id;
	INT			BoundPort;
	UBOOL		bReportPending;		// a REPORT to answer at the link's next tick
	INT			LastAnswered;		// how many servers the last answer carried (-1: none yet), for the log
	FLanLink() : Id(NULL), BoundPort(0), bReportPending(0), LastAnswered(-1) {}
};

struct FLanReply
{
	const void*	LinkId;
	DWORD		Addr;
	INT			Port;
	FString		Text;
	FLanReply() : LinkId(NULL), Addr(0), Port(0) {}
	FLanReply( const void* InLinkId, DWORD InAddr, INT InPort, const FString& InText )
	: LinkId(InLinkId), Addr(InAddr), Port(InPort), Text(InText) {}
};

static TArray<FString>		GRooms;			// append-only: an address handed out must keep meaning its room
static TArray<FLanServer>	GServers;		// the last finished discovery
static TArray<FLanLink>		GLinks;
static TArray<FLanReply>	GReplies;
static UBOOL				GWantDiscovery = 0;	// asked for from script (Send); started from a tick
static UBOOL				GDiscoveryPending = 0;
static DOUBLE				GLastDiscoveryAt = -1000.0;
static DOUBLE				GLastPumpAt = 0.0;

/*-----------------------------------------------------------------------------
	Helpers.
-----------------------------------------------------------------------------*/

static FLanLink* FindLink( const void* Id )
{
	for( INT i=0; i<GLinks.Num(); i++ )
		if( GLinks(i).Id == Id )
			return &GLinks(i);
	return NULL;
}

static FLanLink& TouchLink( const void* Id )
{
	FLanLink* L = FindLink( Id );
	if( L )
		return *L;
	FLanLink N;
	N.Id = Id;
	new( GLinks )FLanLink( N );
	return GLinks( GLinks.Num()-1 );
}

static INT RoomIndex( const FString& Room )
{
	for( INT i=0; i<GRooms.Num(); i++ )
		if( appStricmp( *GRooms(i), *Room )==0 )
			return i;
	new( GRooms )FString( Room );
	return GRooms.Num() - 1;
}

// 10.199.0.0 itself is never handed out: the first room is 10.199.0.1.
static DWORD AddrForRoom( const FString& Room )
{
	return LAN_ADDR_BASE | (DWORD)((RoomIndex( Room ) + 1) & 0xFFFF);
}

static FString AddrString( DWORD A )
{
	return FString::Printf( TEXT("%i.%i.%i.%i"), (A>>24)&0xFF, (A>>16)&0xFF, (A>>8)&0xFF, A&0xFF );
}

// The product the receiver compares the answer's first word with (case-insensitively): the ini's, else
// UdpBeacon's default.
static FString BeaconProduct()
{
	FString P;
	if( GConfig->GetString( TEXT("IpDrv.UdpBeacon"), TEXT("BeaconProduct"), P ) && P.Len() )
		return P;
	return FString(TEXT("unreal"));
}

// A quoted beacon field: ParseToken reads a quoted string up to the next quote, so a quote inside is dropped.
static FString QuotedField( const FString& S )
{
	FString Out;
	for( INT i=0; i<S.Len(); i++ )
		if( (*S)[i] != '"' && (*S)[i] != '?' )
			Out += FString::Printf( TEXT("%c"), (*S)[i] );
	return FString(TEXT("\"")) + Out + TEXT("\"");
}

/*-----------------------------------------------------------------------------
	Discovery (proxied calls: tick context only).
-----------------------------------------------------------------------------*/

static void KickDiscovery()
{
	DOUBLE Now = appSeconds();
	if( GDiscoveryPending || Now - GLastDiscoveryAt < LAN_DISCOVERY_MIN_INTERVAL )
		return;
	GLastDiscoveryAt = Now;
	GDiscoveryPending = 1;
	ue_net_discover_servers( "" );	// "" = the room this page is on (the glue resolves it)
	static UBOOL GSaidStarted = 0;
	if( !GSaidStarted )
	{
		GSaidStarted = 1;
		debugf( NAME_DevNet, TEXT("[WebRTC-LAN] discovery started (repeated every %.0f s while the System Link page asks; changes are logged)"), LAN_DISCOVERY_MIN_INTERVAL );
	}
}

static void PumpDiscovery()
{
	if( !GDiscoveryPending )
		return;
	DOUBLE Now = appSeconds();
	if( Now - GLastPumpAt < LAN_PUMP_INTERVAL )
		return;
	GLastPumpAt = Now;
	if( !ue_net_is_discovery_done() )
		return;
	GDiscoveryPending = 0;

	FString Before;
	for( INT i=0; i<GServers.Num(); i++ )
		Before += GServers(i).Room + TEXT("|") + GServers(i).Beacon + TEXT("\n");

	GServers.Empty();
	INT Count = ue_net_get_server_count();
	char NameBuf[256], RoomBuf[256], MapBuf[128], BeaconBuf[1024];
	for( INT i=0; i<Count; i++ )
	{
		appMemzero( NameBuf, sizeof(NameBuf) );
		appMemzero( RoomBuf, sizeof(RoomBuf) );
		appMemzero( MapBuf, sizeof(MapBuf) );
		appMemzero( BeaconBuf, sizeof(BeaconBuf) );
		if( !ue_net_get_server_info( i, NameBuf, sizeof(NameBuf), RoomBuf, sizeof(RoomBuf) ) || !RoomBuf[0] )
			continue;
		ue_net_get_server_map( i, MapBuf, sizeof(MapBuf) );
		ue_net_get_server_gametype( i, BeaconBuf, sizeof(BeaconBuf) );
		FLanServer S;
		S.Room			= ANSI_TO_TCHAR(RoomBuf);
		S.Name			= ANSI_TO_TCHAR(NameBuf);
		S.Map			= MapBuf[0] ? FString(ANSI_TO_TCHAR(MapBuf)) : FString(TEXT("?"));
		S.Players		= ue_net_get_server_players( i );
		S.MaxPlayers	= ue_net_get_server_maxplayers( i );
		S.Ping			= ue_net_get_server_ping( i );
		// A UC1 host's driver sends its beacon text (GameInfo.GetBeaconText(): ### "<host>" <game class>
		// <acronym> "<map>" <players> <max players> ###) in the row's game-type field. A host whose status ping
		// did not answer has only the plain fields: its row is built from them, as a deathmatch.
		FString Beacon = ANSI_TO_TCHAR(BeaconBuf);
		if( appStrncmp( *Beacon, TEXT("###"), 3 )!=0 )
		{
			FString GameClass = Beacon.InStr( TEXT(".") ) > 0 && Beacon.InStr( TEXT(" ") ) < 0 ? Beacon : FString(TEXT("XGame.xDeathMatch"));
			Beacon = FString::Printf( TEXT("### %s %s DM %s %i %i ###"), *QuotedField( S.Name ), *GameClass,
				*QuotedField( S.Map ), S.Players, S.MaxPlayers > 0 ? S.MaxPlayers : 8 );
		}
		S.Beacon = Beacon;
		new( GServers )FLanServer( S );
	}

	FString After;
	for( INT i=0; i<GServers.Num(); i++ )
		After += GServers(i).Room + TEXT("|") + GServers(i).Beacon + TEXT("\n");
	if( After != Before )
	{
		for( INT i=0; i<GServers.Num(); i++ )
		{
			const FLanServer& S = GServers(i);
			debugf( NAME_DevNet, TEXT("[WebRTC-LAN] server '%s' room=%s map=%s %i/%i %ims -> %s beacon '%s'"),
				*S.Name, *S.Room, *S.Map, S.Players, S.MaxPlayers, S.Ping, *AddrString( AddrForRoom( S.Room ) ), *S.Beacon );
		}
		debugf( NAME_DevNet, TEXT("[WebRTC-LAN] discovery done: %i server(s)"), GServers.Num() );
	}
}

/*-----------------------------------------------------------------------------
	The hooks (UdpLinkWeb.h).
-----------------------------------------------------------------------------*/

static void LanBind( const void* LinkId, INT Port )
{
	FLanLink& L = TouchLink( LinkId );
	L.BoundPort = Port;
	debugf( NAME_DevNet, TEXT("[WebRTC-LAN] link bound on port %i (no UDP in a browser: the web System Link answers it)"), Port );
}

static void LanUnbind( const void* LinkId )
{
	for( INT i=GLinks.Num()-1; i>=0; i-- )
		if( GLinks(i).Id == LinkId )
			GLinks.Remove( i );
	for( INT i=GReplies.Num()-1; i>=0; i-- )
		if( GReplies(i).LinkId == LinkId )
			GReplies.Remove( i );
}

// Reached from script (ClientBeaconReceiver.BroadcastQuery, from its Timer): record only, no proxied call.
static void LanSend( const void* LinkId, DWORD DestAddr, INT DestPort, const TCHAR* Text )
{
	// "REPORT" is the System Link sweep (UdpBeacon.ReceivedText compares the whole text). Anything else, such as
	// "REPORTQUERY" (the query-port question no UC1 menu asks), is swallowed: there is no socket to carry it.
	if( Text && appStrcmp( Text, TEXT("REPORT") )==0 )
	{
		TouchLink( LinkId ).bReportPending = 1;
		GWantDiscovery = 1;
	}
}

// Tick context: start or poll discovery, answer a pending REPORT, hand out one queued datagram.
static UBOOL LanNextReply( const void* LinkId, DWORD* OutAddr, INT* OutPort, FString& OutText )
{
	FLanLink* L = FindLink( LinkId );
	if( L && L->bReportPending )
	{
		if( GWantDiscovery )
		{
			GWantDiscovery = 0;
			KickDiscovery();
		}
		PumpDiscovery();
		L->bReportPending = 0;
		// UdpBeacon.BroadcastBeacon's answer, with the XNet key strings a host off the Xbox leaves empty.
		const FString Product = BeaconProduct();
		for( INT i=0; i<GServers.Num(); i++ )
		{
			const FLanServer& S = GServers(i);
			FString Answer = FString::Printf( TEXT("%s %i?XSessionID=?XExchangeKey=?XHostAddr=?BeaconText=%s"), *Product, LAN_GAME_PORT, *S.Beacon );
			new( GReplies )FLanReply( LinkId, AddrForRoom( S.Room ), LAN_GAME_PORT, Answer );
		}
		if( L->LastAnswered != GServers.Num() )
		{
			L->LastAnswered = GServers.Num();
			debugf( NAME_DevNet, TEXT("[WebRTC-LAN] REPORT from the System Link page answered with %i beacon(s)%s%s"),
				GServers.Num(), GServers.Num() ? TEXT(": ") : TEXT(""),
				GServers.Num() ? *FString::Printf( TEXT("'%s' from %s:%i"), *GServers(0).Beacon, *AddrString( AddrForRoom( GServers(0).Room ) ), LAN_GAME_PORT ) : TEXT("") );
		}
	}
	else if( GDiscoveryPending )
		PumpDiscovery();

	for( INT i=0; i<GReplies.Num(); i++ )
	{
		if( GReplies(i).LinkId != LinkId )
			continue;
		*OutAddr = GReplies(i).Addr;
		*OutPort = GReplies(i).Port;
		OutText = GReplies(i).Text;
		GReplies.Remove( i );
		return 1;
	}
	return 0;
}

static FUdpLinkWebHooks GLanHooks = { LanBind, LanUnbind, LanSend, LanNextReply };

void WebRTCLan_Install()
{
	GUdpLinkWebHooks = &GLanHooks;
}

//
// The room key a System Link address stands for, or "" when the host is not one of ours (a real address, or
// the frontend's "<key>?connect" join, whose host is the key itself).
//
FString WebRTCLan_RoomForHost( const TCHAR* Host )
{
	if( !Host )
		return FString();
	INT Oct[4] = {0,0,0,0}, N = 0;
	const TCHAR* P = Host;
	while( N < 4 )
	{
		if( *P < '0' || *P > '9' )
			return FString();
		INT V = 0;
		while( *P >= '0' && *P <= '9' )
			V = V*10 + (*P++ - '0');
		if( V > 255 )
			return FString();
		Oct[N++] = V;
		if( N < 4 )
		{
			if( *P != '.' )
				return FString();
			P++;
		}
	}
	if( *P != 0 )
		return FString();
	DWORD Addr = ((DWORD)Oct[0]<<24) | ((DWORD)Oct[1]<<16) | ((DWORD)Oct[2]<<8) | (DWORD)Oct[3];
	if( (Addr & LAN_ADDR_MASK) != LAN_ADDR_BASE )
		return FString();
	INT Index = (INT)(Addr & 0xFFFF) - 1;
	if( Index < 0 || Index >= GRooms.Num() )
		return FString();
	return GRooms( Index );
}

/*-----------------------------------------------------------------------------
	The End.
-----------------------------------------------------------------------------*/
