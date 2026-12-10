/*=============================================================================
	UnObjVer.h: Unreal object version.
	Copyright 1997-1999 Epic Games, Inc. All Rights Reserved.
=============================================================================*/

/*-----------------------------------------------------------------------------
	Version coding.
-----------------------------------------------------------------------------*/

// Offset demo version number by 1000
#if DEMOVERSION
#define DEMO_VERSION_OFFSET 0
#else
#define DEMO_VERSION_OFFSET 1000
#endif


// Earliest engine build that is network compatible with this one.
#define ENGINE_MIN_NET_VERSION (1000+DEMO_VERSION_OFFSET)

// Engine build number, for displaying to end users.
#define ENGINE_VERSION (1107+DEMO_VERSION_OFFSET)

// Base protocol version to negotiate in network play.
#define ENGINE_NEGOTIATION_VERSION (1000+DEMO_VERSION_OFFSET)

// Prevents incorrect files from being loaded.
#define PACKAGE_FILE_TAG 0x9E2A83C1

// The current Unrealfile version: UC1's (packages are loaded and saved as 119/30).
#define PACKAGE_FILE_VERSION 119

// Licensee Version Number.
#define PACKAGE_FILE_VERSION_LICENSEE	0x1E

// UC1's licensee version. From it on, a name-table entry is an INT16 character count, the characters and a NUL,
// UProperty::ArrayDim is 16-bit, and property flag 0x80000000 (CPF_UC1Unused) is set on most members.
#define PACKAGE_LICENSEE_UC1			0x1E
#define VERSION_ENGINE_ONLY				0x00

// The earliest file version which we can load with complete
// backwards compatibility. Must be at least PACKAGE_FILE_VERSION.
#define PACKAGE_MIN_VERSION 60

/*-----------------------------------------------------------------------------
	The End.
-----------------------------------------------------------------------------*/

