//=============================================================================
// Copyright 2001 Digital Extremes - All Rights Reserved.
// Confidential.
//=============================================================================

// TODO: WHY CAN'T WE #include "Engine.h" HERE???
#include "UnIpDrv.h"
#include "XGame.h"

// The package's hardcoded names, registered by the static-link launchers before its classes.
void RegisterNamesXInterface();

#include "XInterfaceClasses.h"
#include "XInterfaceNative.h"

XINTERFACE_API void CalcPivotCoords( EDrawPivot DrawPivot, FLOAT& ScreenX, FLOAT& ScreenY, FLOAT ScreenDX, FLOAT ScreenDY );
XINTERFACE_API bool MemoryIsZero( const void* Memory, size_t Size );

// A widget parameter read in place: the natives keep and change the script variable itself.
#define P_GET_WIDGET_REF(typ,var) GPropAddr=0; Stack.Step( Stack.Object, NULL ); if( GPropObject ) GPropObject->NetDirty(GProperty); typ* var = (typ *)GPropAddr;
