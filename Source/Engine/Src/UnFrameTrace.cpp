/*=============================================================================
	UnFrameTrace.cpp: a per-frame trace of what the first viewport draws around
	the player's own pawn (not Epic's). The same command and line as the other
	engines of the frontend. Quiet unless asked for.

	For every drawn frame the trace says where the camera of that frame was, where the
	pawn was drawn and where on the screen that is, and how much the mouse moved for that
	frame, so a view that turns unevenly or a pawn that lags or snaps in front of a
	following camera shows up as numbers.

	Console command (also the input test channel's "exec ...", the web's ue_exec_command):
	  FRAMETRACE <frames> [tag]   one "frametrace" line for each of the next <frames>
	                              frames the first viewport draws with a pawn to view
	                              (0 stops it)

	A line, logged under the name FrameTrace (positions world units, rotations Unreal
	units, screen in viewport pixels):
	  frametrace <tag> <i> t=<Level.TimeSeconds> dt=<the frame's DeltaSeconds> cam=(x,y,z) camrot=(p,y,r)
	  fov=<the FOV drawn with, AutoFOV included> view=<W>x<H> pawn=(x,y,z) vel=(x,y,z)
	  bob=(x,y,z) root=(x,y,z) scr=(x,y) rscr=(x,y) phys=<n> look=<mouse|-> mouse=(dx,dy,n)
	  wall=<appSeconds> lag=<z> stick=(u,v)
	pawn: the view target's Location; bob: its WalkBob; root: the skeletal mesh's root bone as
	posed for the frame (world space; = pawn when the mesh is not skeletal); scr / rscr: pawn /
	root projected with the frame's camera as FCameraSceneNode does; mouse: the relative mouse
	motion of play the frame's input update took (counts, x right and y down, and how many
	motion events brought them); look: mouse when the mouse tilted the right stick for the
	frame, else -; stick: the right stick values the mouse gave (IK_JoyU, IK_JoyV); wall: the
	time the line was written; lag: how far the mesh is drawn from its resting place,
	vertically (PrePivot - the class's PrePivot).
=============================================================================*/

#include "EnginePrivate.h"

static FName FrameTraceLogName()
{
	// RF_Native keeps a run-time name out of the purge of unreferenced names.
	static FName Name;
	if( Name==NAME_None )
	{
		Name = FName( TEXT("FrameTrace") );
		Name.SetFlags( RF_Native );
	}
	return Name;
}
#define NAME_FrameTrace ((EName)FrameTraceLogName().GetIndex())

static INT		GFrameTraceLeft			= 0;
static INT		GFrameTraceIndex		= 0;
static FString	GFrameTraceTag;
static FLOAT	GFrameTraceDelta		= 0.f;
static INT		GFrameTraceMouseX		= 0;
static INT		GFrameTraceMouseY		= 0;
static INT		GFrameTraceMouseEvents	= 0;
static FLOAT	GFrameTraceStickU		= 0.f;
static FLOAT	GFrameTraceStickV		= 0.f;

// The engine's tick, before the frame it draws.
ENGINE_API void UfrontFrameTraceTick( FLOAT DeltaSeconds )
{
	GFrameTraceDelta = DeltaSeconds;
}

// One relative mouse motion of play as the viewport received it (USDL2Viewport, SDL_MOUSEMOTION).
ENGINE_API void UfrontFrameTraceMouse( INT DX, INT DY )
{
	GFrameTraceMouseX += DX;
	GFrameTraceMouseY += DY;
	GFrameTraceMouseEvents++;
}

// The right stick values the mouse gave in the input update (USDL2Viewport::UpdateMouseStick).
ENGINE_API void UfrontFrameTraceMouseStick( FLOAT U, FLOAT V )
{
	GFrameTraceStickU = U;
	GFrameTraceStickV = V;
}

ENGINE_API UBOOL UfrontFrameTraceExec( const TCHAR* Cmd, FOutputDevice& Ar )
{
	guard(UfrontFrameTraceExec);
	if( !ParseCommand(&Cmd,TEXT("FRAMETRACE")) )
		return 0;
	FString Frames, Tag;
	ParseToken( Cmd, Frames, 0 );
	if( !ParseToken( Cmd, Tag, 0 ) )
		Tag = TEXT("f");
	GFrameTraceLeft  = Max( 0, appAtoi(*Frames) );
	GFrameTraceIndex = 0;
	GFrameTraceTag   = Tag;
	debugf( NAME_FrameTrace, TEXT("frametrace %s armed for %i frames"), *GFrameTraceTag, GFrameTraceLeft );
	return 1;
	unguard;
}

//
// A world point in the viewport's pixels, as FCameraSceneNode::UpdateMatrices projects it for a player viewport (a
// split-screen player's rectangle, smaller than its frame, keeps an aspect between 1 and 2).
//
static UBOOL ProjectToViewport( UViewport* Viewport, const FVector& CamLoc, const FRotator& CamRot, FLOAT Fov, const FVector& P, FLOAT& OutX, FLOAT& OutY )
{
	FCoords	C		= GMath.UnitCoords / CamRot;
	FVector	D		= P - CamLoc;
	FLOAT	Fwd		= D | C.XAxis;
	FLOAT	Right	= D | C.YAxis;
	FLOAT	Up		= D | C.ZAxis;
	OutX = OutY = -1.f;
	if( Fwd < 1.f || Viewport->SizeX <= 0 || Viewport->SizeY <= 0 )
		return 0;
	FLOAT	Tan		= appTan( Fov * PI / 360.f );
	FLOAT	Aspect	= (FLOAT)Viewport->SizeX / (FLOAT)Viewport->SizeY;
	INT		FrameX = 0, FrameY = 0;
	Viewport->GetFrameSize( FrameX, FrameY );
	if( FrameX != Viewport->SizeX || FrameY != Viewport->SizeY )
		Aspect = Clamp( Aspect, 1.f, 2.f );
	OutX = 0.5f * Viewport->SizeX * (1.f + Right / (Fwd * Tan));
	OutY = 0.5f * Viewport->SizeY * (1.f - Up * Aspect / (Fwd * Tan));
	return 1;
}

//
// Called by UGameEngine::Draw for the first viewport after the frame was drawn, with the camera it was drawn with (the
// AutoFOV scope still applied: FovAngle is the FOV of the picture).
//
ENGINE_API void UfrontFrameTraceDraw( UViewport* Viewport, const FVector& CamLoc, const FRotator& CamRot )
{
	guard(UfrontFrameTraceDraw);
	const INT MouseX = GFrameTraceMouseX, MouseY = GFrameTraceMouseY, MouseEvents = GFrameTraceMouseEvents;
	const FLOAT StickU = GFrameTraceStickU, StickV = GFrameTraceStickV;
	GFrameTraceMouseX = GFrameTraceMouseY = GFrameTraceMouseEvents = 0;
	GFrameTraceStickU = GFrameTraceStickV = 0.f;
	if( GFrameTraceLeft <= 0 || !Viewport || !Viewport->Actor )
		return;
	APlayerController* PC = Viewport->Actor;
	APawn* Pawn = PC->ViewTarget && PC->ViewTarget->IsA(APawn::StaticClass()) ? (APawn*)PC->ViewTarget : PC->Pawn;
	if( !Pawn || Pawn->bDeleteMe )
		return;
	GFrameTraceLeft--;

	FLOAT Fov = PC->FovAngle;
	FVector Root = Pawn->Location;
	if( Pawn->Mesh && Pawn->Mesh->IsA(USkeletalMesh::StaticClass()) )
	{
		USkeletalMeshInstance* Inst = (USkeletalMeshInstance*)Pawn->Mesh->MeshGetInstance( Pawn );
		if( Inst )
			Root = Inst->GetBoneCoords( 0 ).Origin;
	}
	FLOAT SX, SY, RX, RY;
	ProjectToViewport( Viewport, CamLoc, CamRot, Fov, Pawn->Location, SX, SY );
	ProjectToViewport( Viewport, CamLoc, CamRot, Fov, Root, RX, RY );
	const FLOAT Lag = Pawn->PrePivot.Z - Pawn->GetClass()->GetDefaultActor()->PrePivot.Z;
	debugf( NAME_FrameTrace,
		TEXT("frametrace %s %i t=%.5f dt=%.5f cam=(%.2f,%.2f,%.2f) camrot=(%i,%i,%i) fov=%.3f view=%ix%i pawn=(%.2f,%.2f,%.2f) vel=(%.1f,%.1f,%.1f) bob=(%.2f,%.2f,%.2f) root=(%.2f,%.2f,%.2f) scr=(%.2f,%.2f) rscr=(%.2f,%.2f) phys=%i look=%s mouse=(%i,%i,%i) wall=%.5f lag=%.3f stick=(%.5f,%.5f)"),
		*GFrameTraceTag, GFrameTraceIndex++,
		PC->Level ? PC->Level->TimeSeconds : 0.f, GFrameTraceDelta,
		CamLoc.X, CamLoc.Y, CamLoc.Z, CamRot.Pitch, CamRot.Yaw, CamRot.Roll,
		Fov, Viewport->SizeX, Viewport->SizeY,
		Pawn->Location.X, Pawn->Location.Y, Pawn->Location.Z,
		Pawn->Velocity.X, Pawn->Velocity.Y, Pawn->Velocity.Z,
		Pawn->WalkBob.X, Pawn->WalkBob.Y, Pawn->WalkBob.Z,
		Root.X, Root.Y, Root.Z,
		SX, SY, RX, RY,
		(INT)Pawn->Physics,
		(StickU != 0.f || StickV != 0.f) ? TEXT("mouse") : TEXT("-"),
		MouseX, MouseY, MouseEvents, appSeconds(),
		Lag, StickU, StickV );
	if( GFrameTraceLeft == 0 )
		debugf( NAME_FrameTrace, TEXT("frametrace %s done after %i frames"), *GFrameTraceTag, GFrameTraceIndex );
	unguard;
}

/*-----------------------------------------------------------------------------
	The End.
-----------------------------------------------------------------------------*/
