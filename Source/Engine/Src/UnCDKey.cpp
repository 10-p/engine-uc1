/*=============================================================================
	UnCDKey.cpp: CD Key validation

	The Win32 branches key on `_WIN32` rather than `_MSC_VER`: the CD key lives in the Windows registry
	whichever compiler built the binary (TCHAR_CALL_OS and appAlloca are defined for GCC in UnGnuG.h).
	Copyright 1997-2002 Epic Games, Inc. All Rights Reserved.

	Revision history:
		* Created by Jack Porter
=============================================================================*/

/*-----------------------------------------------------------------------------
	Includes
-----------------------------------------------------------------------------*/

// This sucks, but I really don't want the code to read the CD key to be
// in a DLL export.  So we have to declare the registry stuff we need here.

#if defined(_WIN32) && !_XBOX
#define _CRT_RAND_S		// rand_s() for the key generator below
#pragma pack(push, 8)
#include <windows.h>
#pragma pack(pop)
#endif
#include "EnginePrivate.h"

/*-----------------------------------------------------------------------------
	Win32 Registry access
-----------------------------------------------------------------------------*/

#if defined(_WIN32) && !_XBOX
#define RegOpenKeyX(a,b,c)				TCHAR_CALL_OS(RegOpenKeyW(a,b,c),RegOpenKeyA(a,TCHAR_TO_ANSI(b),c))
static inline LONG RegQueryValueExX( HKEY hKey, LPCTSTR lpValueName, LPDWORD lpReserved, LPDWORD lpType, LPBYTE lpData, LPDWORD lpcbData )
{
#if UNICODE
	if( !GUnicodeOS )
	{
		ANSICHAR* ACh = (ANSICHAR*)appAlloca(*lpcbData);
		LONG Result = RegQueryValueExA( hKey, TCHAR_TO_ANSI(lpValueName), lpReserved, lpType, (BYTE*)ACh, lpcbData );
		if( Result==ERROR_SUCCESS )
			MultiByteToWideChar( CP_ACP, 0, ACh, -1, (TCHAR*)lpData, *lpcbData );
		return Result;
	}
	else
#endif
	{
		return RegQueryValueEx( hKey, lpValueName, lpReserved, lpType, lpData, lpcbData );
	}
}
#endif

/*-----------------------------------------------------------------------------
	A key for an install that has none.

	A server identifies a player by a hash of the CD key: it is the identity a ban lands on. An
	install with no `cdkey` file would hash the same empty placeholder as every other such install
	(one identity for all of them, and every web install starts without a key file).

	The key is 14 random symbols plus the 6-symbol check the validator in UnCDKey.h computes, with
	the validator's own code (CDKeyCheckFor), written to `cdkey` so the install keeps its identity.
	A server only ever sees a hash, so nothing about how the key was made is observable on the wire,
	and a ban can only spill onto an install whose key is equal: 63 random bits.

	Engine-side on purpose: the alphabet and the append string are proprietary. They stay in this
	private repo and must never be reimplemented in the public host page.
-----------------------------------------------------------------------------*/

#if __UNIX__ || (defined(_WIN32) && !_XBOX)
#ifdef __EMSCRIPTEN__
#include <unistd.h>		// getentropy(): crypto.getRandomValues in a browser
#endif

static UBOOL CDKeyEntropy( QWORD& Out )
{
#ifdef __EMSCRIPTEN__
	return getentropy( &Out, sizeof(Out) )==0;
#elif defined(_WIN32)
	// rand_s: the CRT's interface to the system's cryptographic generator, 32 bits a call.
	unsigned int Lo = 0, Hi = 0;
	if( rand_s( &Lo )!=0 || rand_s( &Hi )!=0 )
		return 0;
	Out = ((QWORD)Hi << 32) | (QWORD)Lo;
	return 1;
#else
	FILE* Urandom = fopen( "/dev/urandom", "rb" );
	if( !Urandom )
		return 0;
	UBOOL Ok = fread( &Out, sizeof(Out), 1, Urandom )==1;
	fclose( Urandom );
	return Ok;
#endif
}

static FString GenerateCDKey()
{
	guard(GenerateCDKey);
	QWORD Value = 0;
	if( !CDKeyEntropy( Value ) )
		return TEXT("");

	// 63 bits: the validator reads the 14 symbols back as one 64-bit number and formats it signed.
	// 14 symbols of this alphabet can hold more than 64 bits, so a free draw could overflow that
	// parse, and how an overflow is handled is a property of the C library, not of the key.
	Value &= (QWORD)0x7FFFFFFFFFFFFFFFLL;

	const INT Base = CDKEYBASE;
	TCHAR Random[15];
	for( INT i=13; i>=0; i-- )
	{
		Random[i] = CDKEYBASEMAP[ (INT)(Value % Base) ];
		Value /= Base;
	}
	Random[14] = 0;

	// The validator reads the four groups as  [2][1][0][3]  =  random(14) + check(6).
	FString Full = FString(Random) + CDKeyCheckFor( FString(Random) );
	FString Key  = Full.Mid(10,5) + TEXT("-") + Full.Mid(5,5) + TEXT("-") + Full.Left(5) + TEXT("-") + Full.Mid(15,5);

	// Never write a key the validator itself would turn away.
	if( Key.Len()!=23 || !ValidateCDKey( *Key ) )
		return TEXT("");
	return Key;
	unguard;
}

// The `cdkey` file beside the game: its key, or (no file) a generated key, saved there so the install
// keeps its identity. The key itself is never logged.
static FString CDKeyFromFile()
{
	guard(CDKeyFromFile);
	FString cdkey;
    FArchive *in = GFileManager->CreateFileReader(TEXT("cdkey"));
    if (in == NULL)
    {
        cdkey = GenerateCDKey();
        FArchive *out = cdkey.Len() ? GFileManager->CreateFileWriter(TEXT("cdkey")) : NULL;
        if (out != NULL)
        {
            out->Serialize((void *) appToAnsi(*cdkey), cdkey.Len());
            delete out;
            debugf(TEXT("No cdkey file: generated a key for this install and saved it."));
        }
        else if (cdkey.Len())
        {
            debugf(TEXT("No cdkey file: generated a key for this install, but could not save it."));
        }
        else
        {
            debugf(TEXT("Couldn't open cdkey file."));
        }
    }
    else
    {
        char buf[128];
        int max = in->TotalSize();
        if (max >= sizeof (buf))
            max = sizeof (buf) - 1;
        in->Serialize(buf, max);
        delete in;

        for (int i = 0; i < max; i++)
        {
            char ch = buf[i];
            if ( ! ( ((ch >= '0') && (ch <= '9')) ||
                     ((ch >= 'a') && (ch <= 'z')) ||
                     ((ch >= 'A') && (ch <= 'Z')) ||
                     ((ch == '-')) ) )
            {
                buf[i] = '\0';
                break;
            }
        }

        buf[max] = '\0';  // just in case.
        cdkey = buf;
    }
	return cdkey;
	unguard;
}
#endif

/*-----------------------------------------------------------------------------
	GetRealCDKey
-----------------------------------------------------------------------------*/

static FString GetRealCDKey()
{
	static FString cdkey;

	if( cdkey != TEXT("") )
		return cdkey;

#if defined(_WIN32) && !_XBOX
	// Read the cdkey from the registry.
	TCHAR Temp[256];
	FString Product;
	if( GConfig->GetString( TEXT("Engine.Engine"), TEXT("Product"), Temp, ARRAY_COUNT(Temp) ) )
		Product = Temp;
	HKEY hKey = NULL;
	if( RegOpenKeyX( HKEY_LOCAL_MACHINE, *FString::Printf(TEXT("Software\\Unreal Technology\\Installed Apps\\%s"),*Product), &hKey )==ERROR_SUCCESS )
	{
		TCHAR Buffer[4096]=TEXT("");
		DWORD Type=REG_SZ, BufferSize=sizeof(Buffer);
		if( RegQueryValueExX( hKey, TEXT("CDKey"), 0, &Type, (BYTE*)Buffer, &BufferSize )==ERROR_SUCCESS && Type==REG_SZ )
			cdkey = Buffer;
	}
	// No key in the registry (an install that did not come from the retail installer): the `cdkey`
	// file, generated on first use.
	if( cdkey == TEXT("") )
		cdkey = CDKeyFromFile();
#elif __UNIX__
  #if DEMOVERSION
    cdkey = TEXT("UT2DEM-UT2DEM-UT2DEM-UT2DEM");
  #else
	cdkey = CDKeyFromFile();
  #endif
#else
#   error Please fill in CD Key stuff for your platform!
#endif

	return cdkey;
}

/*-----------------------------------------------------------------------------
	Internal MD5 processing
-----------------------------------------------------------------------------*/

static FString GetDigestString( BYTE* Digest )
{
	FString MD5;
	for( INT i=0; i<16; i++ )
		MD5 += FString::Printf(TEXT("%02x"), Digest[i]);	
	return MD5;
}

static FString MD5HashAnsiString( const TCHAR* String )
{
	const ANSICHAR* AnsiChallenge = appToAnsi( String );
	BYTE Digest[16];
	FMD5Context Context;
	appMD5Init( &Context );
	appMD5Update( &Context, (unsigned char*)AnsiChallenge, appStrlen( String ) );
	appMD5Final( Digest, &Context );
	return GetDigestString( Digest );
}

static INT HexDigit( TCHAR c )
{
	if( c>='0' && c<='9' )
		return c - '0';
	else if( c>='a' && c<='f' )
		return c + 10 - 'a';
	else if( c>='A' && c<='F' )
		return c + 10 - 'A';
	else
		return 0;
}

/*-----------------------------------------------------------------------------
	Global CD Key functions
-----------------------------------------------------------------------------*/

UBOOL ENGINE_API ValidateCDKey()
{
#if DEMOVERSION
	return 1;
#else
	return ValidateCDKey(*GetRealCDKey());
#endif
}

FString ENGINE_API GetCDKeyHash()
{
	return MD5HashAnsiString(*GetRealCDKey());
}

FString ENGINE_API GetCDKeyResponse( const TCHAR* Challenge )
{
	// Append challenge
	FString CDKeyChallenge = GetRealCDKey() + Challenge;

	// MD5
	return MD5HashAnsiString( *CDKeyChallenge );
}

FString ENGINE_API EncryptWithCDKeyHash( const TCHAR* String, const TCHAR* HashAppend )
{
	FString Result;
	FString Key = FString::Printf(TEXT("%s%s"), *GetRealCDKey(), HashAppend );
	FString Hash = MD5HashAnsiString( *Key );

    for( INT i=0;String[i];i++ )
		Result = Result + FString::Printf( TEXT("%02x"), (*Hash)[i%16]^String[i] );

	return Result;
}

FString ENGINE_API DecryptWithCDKeyHash( const TCHAR* String, const TCHAR* HashAppend, const TCHAR* InCDKey )
{
	FString Result, Hash;
	if( InCDKey )
	{
		FString Key = FString::Printf(TEXT("%s%s"), InCDKey, HashAppend );
		Hash = MD5HashAnsiString( *Key );
	}
	else
		Hash = HashAppend;

    for( INT i=0;String[i]&&String[i+1];i+=2 )
	{
		INT Ch = 16*HexDigit(String[i])+HexDigit(String[i+1]);
		Result = Result + FString::Printf( TEXT("%c"), (*Hash)[(i/2)%16]^Ch );
	}

	return Result;
}




/*-----------------------------------------------------------------------------
	The End.
-----------------------------------------------------------------------------*/

