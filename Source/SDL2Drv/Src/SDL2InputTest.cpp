/*=============================================================================
    SDL2InputTest.cpp: the input test channel (SDL2InputTest.h).
=============================================================================*/

#include "SDL2Drv.h"
#include "SDL2InputTest.h"

// Every SDL controller button and axis, in SDL's own order: with these masks SDL's mapping for a virtual controller
// makes joystick button/axis i controller button/axis i.
enum
{
    VPAD_BUTTONS    = SDL_CONTROLLER_BUTTON_DPAD_RIGHT + 1,
    VPAD_AXES       = SDL_CONTROLLER_AXIS_MAX,
};

static int SDLCALL VirtualPadRumble( void* UserData, Uint16 Low, Uint16 High )
{
    debugf( SDL2INPUT, TEXT("virtual pad %i: rumble low=%u high=%u"), (INT)(PTRINT)UserData, (DWORD)Low, (DWORD)High );
    return 0;
}

FSDL2InputTest::FSDL2InputTest( const TCHAR* InPath )
:   File( NULL )
,   PartialLen( 0 )
,   WatchLeft( 0 )
,   WatchIndex( 0 )
{
    for( INT i = 0; i < MAX_VIRTUAL; i++ )
    {
        Virtual[i] = NULL;
        VirtualID[i] = -1;
    }
    for( INT i = 0; i < 4; i++ )
        AxesShown[i] = 0;
    File = fopen( TCHAR_TO_ANSI(InPath), "r" );
    debugf( SDL2INPUT, TEXT("test channel %s: %s"), InPath, File ? TEXT("open") : TEXT("cannot open") );
}

FSDL2InputTest::~FSDL2InputTest()
{
    for( INT i = 0; i < MAX_VIRTUAL; i++ )
        Detach( i );
    if( File )
        fclose( File );
}

void FSDL2InputTest::Detach( INT Pad )
{
    if( !Virtual[Pad] )
        return;
    SDL_JoystickClose( Virtual[Pad] );
    Virtual[Pad] = NULL;
    for( INT i = 0; i < SDL_NumJoysticks(); i++ )
        if( SDL_JoystickGetDeviceInstanceID( i ) == VirtualID[Pad] )
        {
            SDL_JoystickDetachVirtual( i );
            break;
        }
    VirtualID[Pad] = -1;
}

void FSDL2InputTest::Tick( USDL2Client* Client )
{
    guard(FSDL2InputTest::Tick);
    if( !File )
        return;
    if( WatchLeft > 0 )
    {
        UViewport* V = Client->Viewports.Num() ? Client->Viewports(0) : NULL;
        APlayerController* PC = V ? V->Actor : NULL;
        APawn* Pawn = PC ? PC->Pawn : NULL;
        const FVector Zero( 0.f, 0.f, 0.f );
        const FVector& L = Pawn ? Pawn->Location : Zero;
        const FVector& A = Pawn ? Pawn->Acceleration : Zero;
        debugf( SDL2INPUT, TEXT("watch %s %i t=%.4f yaw=%i pitch=%i loc=%.1f,%.1f,%.1f accel=%.1f,%.1f fov=%.2f"),
            *WatchTag, WatchIndex++, PC && PC->Level ? PC->Level->TimeSeconds : 0.f, PC ? PC->Rotation.Yaw : 0,
            PC ? PC->Rotation.Pitch : 0, L.X, L.Y, L.Z, A.X, A.Y, PC ? PC->DesiredFOV : 0.f );
        WatchLeft--;
    }
    for( ;; )
    {
        int C = fgetc( File );
        if( C == EOF )
        {
            // Lines are appended while the file is read: forget the end of file and look again next tick.
            clearerr( File );
            fseek( File, 0, SEEK_CUR );
            return;
        }
        if( C == '\r' )
            continue;
        if( C != '\n' )
        {
            if( PartialLen < (INT)sizeof(Partial) - 1 )
                Partial[PartialLen++] = (ANSICHAR)C;
            continue;
        }
        Partial[PartialLen] = 0;
        PartialLen = 0;
        if( !Partial[0] || Partial[0] == '#' )
            continue;
        if( Execute( Client, appFromAnsi(Partial) ) )
            return;
    }
    unguard;
}

void FSDL2InputTest::NoteAxes( USDL2Viewport* Viewport, FLOAT DeltaSeconds )
{
    guard(FSDL2InputTest::NoteAxes);
    APlayerController* PC = Viewport->Actor;
    const INT i = Clamp( Viewport->SplitIndex, 0, 3 );
    const UBOOL Any = PC->aBaseX != 0.f || PC->aBaseY != 0.f || PC->aBaseZ != 0.f || PC->aStrafe != 0.f || PC->aUp != 0.f;
    if( Any || AxesShown[i] )
        debugf( SDL2INPUT, TEXT("axes vp=%i dt=%.6f aBaseX=%.3f aBaseY=%.3f aBaseZ=%.3f aStrafe=%.3f aUp=%.3f"),
            Viewport->SplitIndex, DeltaSeconds, PC->aBaseX, PC->aBaseY, PC->aBaseZ, PC->aStrafe, PC->aUp );
    AxesShown[i] = Any;
    unguard;
}

UBOOL FSDL2InputTest::Execute( USDL2Client* Client, const TCHAR* Line )
{
    guard(FSDL2InputTest::Execute);
    debugf( SDL2INPUT, TEXT("test: %s"), Line );
    const TCHAR* Cmd = Line;
    USDL2Viewport* Main = Client->Viewports.Num() ? (USDL2Viewport*)Client->Viewports(0) : NULL;
    if( ParseCommand(&Cmd,TEXT("PAD")) )
    {
        INT Pad = 0;
        while( *Cmd == ' ' )
            Cmd++;
        if( appIsDigit(*Cmd) )
        {
            Pad = Clamp( appAtoi(Cmd), 0, (INT)MAX_VIRTUAL - 1 );
            while( appIsDigit(*Cmd) )
                Cmd++;
        }
        if( ParseCommand(&Cmd,TEXT("ATTACH")) )
        {
            if( Virtual[Pad] )
                return 0;
            SDL_VirtualJoystickDesc Desc;
            SDL_zero( Desc );
            Desc.version     = SDL_VIRTUAL_JOYSTICK_DESC_VERSION;
            Desc.type        = SDL_JOYSTICK_TYPE_GAMECONTROLLER;
            Desc.naxes       = VPAD_AXES;
            Desc.nbuttons    = VPAD_BUTTONS;
            Desc.button_mask = (1u << VPAD_BUTTONS) - 1;
            Desc.axis_mask   = (1u << VPAD_AXES) - 1;
            static const char* Names[MAX_VIRTUAL] = { "UC1 test pad 0", "UC1 test pad 1", "UC1 test pad 2", "UC1 test pad 3" };
            Desc.name        = Names[Pad];
            Desc.userdata    = (void*)(PTRINT)Pad;
            Desc.Rumble      = VirtualPadRumble;
            INT Index = SDL_JoystickAttachVirtualEx( &Desc );
            if( Index < 0 )
            {
                debugf( SDL2INPUT, TEXT("virtual pad %i: attach failed: %s"), Pad, appFromAnsi(SDL_GetError()) );
                return 0;
            }
            Virtual[Pad]   = SDL_JoystickOpen( Index );
            VirtualID[Pad] = Virtual[Pad] ? SDL_JoystickInstanceID( Virtual[Pad] ) : -1;
            // A trigger rests at the bottom of its raw range, which the controller reads as 0.
            if( Virtual[Pad] )
            {
                SDL_JoystickSetVirtualAxis( Virtual[Pad], SDL_CONTROLLER_AXIS_TRIGGERLEFT, -32768 );
                SDL_JoystickSetVirtualAxis( Virtual[Pad], SDL_CONTROLLER_AXIS_TRIGGERRIGHT, -32768 );
            }
            debugf( SDL2INPUT, TEXT("virtual pad %i: joystick %i, game controller %i"), Pad, Index, (INT)SDL_IsGameController(Index) );
            return 1;
        }
        if( ParseCommand(&Cmd,TEXT("DETACH")) )
        {
            Detach( Pad );
            debugf( SDL2INPUT, TEXT("virtual pad %i: detached"), Pad );
            return 1;
        }
        const UBOOL IsButton = ParseCommand(&Cmd,TEXT("BUTTON"));
        if( IsButton || ParseCommand(&Cmd,TEXT("AXIS")) )
        {
            FString Name;
            ParseToken( Cmd, Name, 0 );
            INT Value = appAtoi( Cmd );
            if( IsButton )
            {
                // name[+name...]: the buttons change together, in one input update.
                FString Rest = Name, One;
                while( Rest.Len() )
                {
                    if( !Rest.Split( TEXT("+"), &One, &Rest ) )
                    {
                        One = Rest;
                        Rest = TEXT("");
                    }
                    SDL_GameControllerButton B = SDL_GameControllerGetButtonFromString( TCHAR_TO_ANSI(*One) );
                    if( !Virtual[Pad] || B == SDL_CONTROLLER_BUTTON_INVALID || (INT)B >= (INT)VPAD_BUTTONS )
                    {
                        debugf( SDL2INPUT, TEXT("virtual pad %i: bad button command"), Pad );
                        return 0;
                    }
                    SDL_JoystickSetVirtualButton( Virtual[Pad], B, Value ? SDL_PRESSED : SDL_RELEASED );
                }
            }
            else
            {
                SDL_GameControllerAxis A = SDL_GameControllerGetAxisFromString( TCHAR_TO_ANSI(*Name) );
                if( !Virtual[Pad] || A == SDL_CONTROLLER_AXIS_INVALID )
                {
                    debugf( SDL2INPUT, TEXT("virtual pad %i: bad axis command"), Pad );
                    return 0;
                }
                // SDL maps a trigger's whole raw range onto the controller's 0..32767, rounding down: the smallest raw
                // value that reads as Value.
                if( A == SDL_CONTROLLER_AXIS_TRIGGERLEFT || A == SDL_CONTROLLER_AXIS_TRIGGERRIGHT )
                    Value = -32768 + (INT)(( (QWORD)Clamp( Value, 0, 32767 ) * 65535 + 32766 ) / 32767);
                SDL_JoystickSetVirtualAxis( Virtual[Pad], A, (Sint16)Clamp( Value, -32768, 32767 ) );
            }
            return 1;
        }
        debugf( SDL2INPUT, TEXT("virtual pad: unknown command") );
        return 0;
    }
    else if( ParseCommand(&Cmd,TEXT("MOUSE")) )
    {
        // Relative motion as a mouse in relative mode delivers it, through SDL's queue to the window's viewport.
        FString SX, SY;
        ParseToken( Cmd, SX, 0 );
        ParseToken( Cmd, SY, 0 );
        SDL_Event Ev;
        SDL_zero( Ev );
        Ev.type          = SDL_MOUSEMOTION;
        Ev.motion.windowID = Main && Main->Window ? SDL_GetWindowID( Main->Window ) : 0;
        Ev.motion.xrel   = appAtoi( *SX );
        Ev.motion.yrel   = appAtoi( *SY );
        SDL_PushEvent( &Ev );
        return 1;
    }
    else if( ParseCommand(&Cmd,TEXT("KEY")) )
    {
        FString Name;
        ParseToken( Cmd, Name, 0 );
        const INT Down = appAtoi( Cmd );
        SDL_Scancode Code = SDL_GetScancodeFromName( TCHAR_TO_ANSI(*Name) );
        if( Code == SDL_SCANCODE_UNKNOWN )
        {
            debugf( SDL2INPUT, TEXT("test: key: unknown key %s"), *Name );
            return 0;
        }
        SDL_Event Ev;
        SDL_zero( Ev );
        Ev.type                = Down ? SDL_KEYDOWN : SDL_KEYUP;
        Ev.key.windowID        = Main && Main->Window ? SDL_GetWindowID( Main->Window ) : 0;
        Ev.key.state           = Down ? SDL_PRESSED : SDL_RELEASED;
        Ev.key.keysym.scancode = Code;
        Ev.key.keysym.sym      = SDL_GetKeyFromScancode( Code );
        SDL_PushEvent( &Ev );
        return 1;
    }
    else if( ParseCommand(&Cmd,TEXT("EXEC")) )
    {
        if( Main )
            Main->Exec( Cmd, *GLog );
        return 1;
    }
    else if( ParseCommand(&Cmd,TEXT("RUMBLESTOP")) )
    {
        Client->StopFeedbackEffect( appAtoi( Cmd ) );
        return 1;
    }
    else if( ParseCommand(&Cmd,TEXT("RUMBLE")) )
    {
        FString Port;
        ParseToken( Cmd, Port, 0 );
        while( *Cmd == ' ' )
            Cmd++;
        Client->PlayFeedbackEffect( appAtoi(*Port), Cmd );
        return 1;
    }
    else if( ParseCommand(&Cmd,TEXT("VIEWPORTS")) )
    {
        while( *Cmd == ' ' )
            Cmd++;
        INT FrameX = 0, FrameY = 0;
        if( Main )
            Main->GetFrameSize( FrameX, FrameY );
        ALevelInfo* Info = Main && Main->Actor && Main->Actor->XLevel ? Main->Actor->XLevel->GetLevelInfo() : NULL;
        debugf( SDL2INPUT, TEXT("vps %s n=%i frame=%ix%i fullscreen=%i maxviewports=%i"), Cmd, Client->Viewports.Num(), FrameX,
            FrameY, Client->FullscreenViewport, Info ? Info->MaxViewports : -1 );
        for( INT i = 0; i < Client->Viewports.Num(); i++ )
        {
            USDL2Viewport* V = (USDL2Viewport*)Client->Viewports(i);
            debugf( SDL2INPUT, TEXT("vp %s %i split=%i pad=%i state=%i rect=%i,%i,%i,%i menu=%.1f,%.1f window=%i actor=%s pawn=%i actorstate=%s"),
                Cmd, i, V->SplitIndex, V->GamePadIndex, V->SplitState, V->OriginX, V->OriginY, V->SizeX, V->SizeY,
                V->MenuOffsetX, V->MenuOffsetY, V->Window ? 1 : 0, V->Actor ? V->Actor->GetName() : TEXT("None"),
                V->Actor && V->Actor->Pawn ? 1 : 0,
                V->Actor && V->Actor->GetStateFrame() && V->Actor->GetStateFrame()->StateNode
                    ? V->Actor->GetStateFrame()->StateNode->GetName() : TEXT("None") );
        }
        return 0;
    }
    else if( ParseCommand(&Cmd,TEXT("WATCH")) )
    {
        FString Ticks;
        ParseToken( Cmd, Ticks, 0 );
        ParseToken( Cmd, WatchTag, 0 );
        WatchLeft  = appAtoi( *Ticks );
        WatchIndex = 0;
        return 0;
    }
    else if( ParseCommand(&Cmd,TEXT("LOG")) )
    {
        return 0;
    }
    debugf( SDL2INPUT, TEXT("test: unknown command") );
    return 0;
    unguard;
}
