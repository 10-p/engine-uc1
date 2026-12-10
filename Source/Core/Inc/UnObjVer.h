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

// UC1's packages are version 119 with licensee 30 (a few animation packages: 28). In them a name-table entry is an
// INT16 character count, the characters and a NUL, UProperty::ArrayDim is 16-bit, struct properties are binary
// (UStruct::SerializeBin), and property flag 0x80000000 (CPF_UC1Unused) is set on most members.
#define UC1_ARCHIVE(Ar)					((Ar).Ver()==119 && (Ar).LicenseeVer()>=0x1C)

// Struct properties are tagged-property lists from UT2003's licensee version 0x1C on; before it and in UC1's
// packages they are binary.
#define STRUCTS_AS_TAGS(Ar)				((Ar).LicenseeVer() >= 0x1C && !UC1_ARCHIVE(Ar))
#define VERSION_ENGINE_ONLY				0x00

// The earliest file version which we can load with complete
// backwards compatibility. Must be at least PACKAGE_FILE_VERSION.
#define PACKAGE_MIN_VERSION 60

/*-----------------------------------------------------------------------------
	The End.
-----------------------------------------------------------------------------*/

