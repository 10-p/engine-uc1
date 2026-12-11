/*=============================================================================
    SDL2Pads.cpp: UC1's four pad ports on SDL's game controllers.

    The Title Update XBE is the specification (analysis: input.md): the client keeps the four pads (UXboxClient's
    tick TU 0x00029f00 opens and closes them, watches the ports no viewport reads for Start, opens the lost-controller
    menu and drives the rumble), and each viewport reads its own port, or all four while the level merges the pads
    (UXboxViewport::UpdateInput TU 0x0002ed60, per port TU 0x0002e8d0, in UC1Pad.cpp).

    A pad takes the first free port when SDL reports it (PadsStartAtPlayerTwo: from port 1, port 0 being the
    keyboard's player). The first viewport's player also has the keyboard and the mouse: a lost pad opens that
    player's lost-controller menu only while the pad, not the keyboard, was the device last used.
=============================================================================*/

#ifdef __EMSCRIPTEN__
// Before the engine headers: emscripten/html5.h pulls in <time.h>, whose clock() UnFile.h's clock macro would mangle.
#include <emscripten/em_asm.h>
#include <emscripten/html5.h>
#include <string.h>
#endif
#include "SDL2Drv.h"
#include "SDL2InputTest.h"
#include "UC1Pad.h"

FName NAME_SDL2Input;

//
// The pad ports, the client's part of UC1's pad state.
//
struct FSDL2Pads
{
    FUC1Pad     Port[UC1_PAD_PORTS];
    char        Name[UC1_PAD_PORTS][64];
    UBOOL       Initialized;
    UBOOL       On;                 // UseJoystick as last applied
    INT         BootCount;          // pads open when the client started (UXboxClient + 0x3a8)
    DOUBLE      RumbleTime;         // appSeconds of the last rumble update (UXboxClient + 0x3a4)
    DOUBLE      RumbleSentTime[UC1_PAD_PORTS];
    _WORD       RumbleSent[UC1_PAD_PORTS][2];   // the motor speeds the device has
#ifdef __EMSCRIPTEN__
    // SDL's Emscripten joystick driver has no rumble; the browser's Gamepad haptics stand in. -1: no actuator.
    INT         WebIndex[UC1_PAD_PORTS];
    UBOOL       WebHaptics[UC1_PAD_PORTS];
    DOUBLE      WebHoldUntil[UC1_PAD_PORTS];
    // The press that made the browser list the pad, which SDL takes as the pad's resting state: SDL button and axis
    // bits, read as pressed by the first read.
    DWORD       HeldButtons[UC1_PAD_PORTS];
    DWORD       HeldAxes[UC1_PAD_PORTS];
#endif
};

#ifdef __EMSCRIPTEN__
/*-----------------------------------------------------------------------------
    The browser's pads.

    Run on the page's main thread (the engine runs on a worker, where there is no navigator.getGamepads): the probe
    and the read at connect are synchronous proxied calls, the effects asynchronous ones. (In the EM_ASM blocks: no
    top-level commas and no // comments.)
-----------------------------------------------------------------------------*/

//
// The browser's index of a pad SDL opened: the Ordinal-th listed pad with the id SDL named the joystick by. Returns
// (index << 1) | has-dual-rumble, or -1 when no listed pad has that id.
//
static INT WebPadProbe( const char* Id, INT Ordinal )
{
    return MAIN_THREAD_EM_ASM_INT({
        if (typeof navigator === 'undefined' || !navigator.getGamepads) return -1;
        var id = UTF8ToString($0);
        var k = $1;
        var pads = navigator.getGamepads();
        for (var i = 0; i < pads.length; i++) {
            var g = pads[i];
            if (!g || g.id !== id || k-- > 0) continue;
            var a = g.vibrationActuator;
            var dual = !!a && typeof a.playEffect === 'function' &&
                (!a.effects || a.effects.indexOf('dual-rumble') >= 0) && (!a.type || a.type === 'dual-rumble');
            return (g.index << 1) | (dual ? 1 : 0);
        }
        return -1;
    }, Id, Ordinal );
}

//
// The buttons pressed on the browser's pad Index now (bit i = Gamepad.buttons[i].pressed), 0 if it is not listed.
//
static DWORD WebPadPressed( INT Index )
{
    return (DWORD)MAIN_THREAD_EM_ASM_INT({
        var pads = navigator.getGamepads ? navigator.getGamepads() : [];
        var g = pads[$0];
        if (!g || !g.buttons) return 0;
        var m = 0;
        for (var i = 0; i < g.buttons.length && i < 31; i++)
            if (g.buttons[i] && g.buttons[i].pressed) m = m | (1 << i);
        return m;
    }, Index );
}

//
// One effect on the browser's pad Index: the left (low-frequency) motor is the strong one, the right the weak one;
// magnitudes 0..1. DurationMs 0 stops it.
//
static void WebPadEffect( INT Index, DOUBLE Strong, DOUBLE Weak, INT DurationMs )
{
    MAIN_THREAD_ASYNC_EM_ASM({
        var pads = navigator.getGamepads ? navigator.getGamepads() : [];
        var g = pads[$0];
        var a = g && g.vibrationActuator;
        if (!a || typeof a.playEffect !== 'function') return;
        var p = $3 > 0 || typeof a.reset !== 'function'
            ? a.playEffect('dual-rumble', { startDelay: 0, duration: $3, weakMagnitude: $2, strongMagnitude: $1 })
            : a.reset();
        if (p && typeof p.catch === 'function') p.catch(function () {});
    }, Index, Strong, Weak, DurationMs );
}
#endif

/*-----------------------------------------------------------------------------
    The engine's side of a port's update.
-----------------------------------------------------------------------------*/

static const TCHAR* ActionName( INT Action )
{
    switch( Action )
    {
        case UC1_IST_Press:   return TEXT("Press");
        case UC1_IST_Hold:    return TEXT("Hold");
        case UC1_IST_Release: return TEXT("Release");
        case UC1_IST_Axis:    return TEXT("Axis");
        default:              return TEXT("?");
    }
}

//
// A port's output to its viewport: key events through UEngine::InputEvent, the axes nothing took to the viewport's
// bindings.
//
class FSDL2PadSink : public FUC1PadSink
{
public:
    USDL2Client*    Client;
    USDL2Viewport*  Viewport;
    FSDL2PadSink( USDL2Client* InClient, USDL2Viewport* InViewport ) : Client( InClient ), Viewport( InViewport ) {}

    bool InputEvent( int Port, int Key, int Action, float Delta )
    {
        if( Action == UC1_IST_Press && Viewport == Client->Viewports(0) )
            Client->LastPadTime = appSeconds();
        const UBOOL Taken = Client->Engine->InputEvent( Viewport, (EInputKey)Key, (EInputAction)Action, Delta );
        if( Client->LoggingInput() )
            debugf( SDL2INPUT, TEXT("event vp=%i port=%i key=%s action=%s delta=%.6f taken=%i"), Viewport->SplitIndex,
                Port, Viewport->Input ? Viewport->Input->GetKeyName( (EInputKey)Key ) : TEXT("?"), ActionName( Action ),
                Delta, (INT)Taken );
        return Taken != 0;
    }
    void DirectAxis( int Port, int Key, float Value, float DeltaSeconds )
    {
        if( !Viewport->Input )
            return;
        Viewport->Input->DirectAxis( (EInputKey)Key, Value, DeltaSeconds );
        if( Client->LoggingInput() && Value != 0.f )
            debugf( SDL2INPUT, TEXT("axis vp=%i port=%i key=%s value=%.6f"), Viewport->SplitIndex, Port,
                Viewport->Input->GetKeyName( (EInputKey)Key ), Value );
    }
    void SetGamePadIndex( int Port )
    {
        // PadsStartAtPlayerTwo: the keyboard and mouse alone are player one, so a pad that drives the merged menus
        // does not take player one's port (the Xbox moves the player to the pad used, TU 0x0002e8d0); its Start in a
        // game then joins a split-screen player.
        if( Client->PadsStartAtPlayerTwo && Viewport->SplitIndex == 0 )
            return;
        if( Viewport->Actor && Viewport->GamePadIndex != Port )
        {
            if( Client->LoggingInput() )
                debugf( SDL2INPUT, TEXT("merge vp=%i pad %i -> %i"), Viewport->SplitIndex, Viewport->GamePadIndex, Port );
            Viewport->GamePadIndex = Port;
        }
    }
};

//
// Whether the viewport's level merges the four pads into it (LevelInfo.bMergeGamepadInput: the menu level, the
// attract mode), or a movie, which reads every pad (TU 0x0002fa20), is up.
//
static UBOOL MergesPads( UViewport* Viewport )
{
    if( GIsPlayingMovie )
        return 1;
    return Viewport->Actor && Viewport->Actor->XLevel && Viewport->Actor->XLevel->GetLevelInfo()
        && Viewport->Actor->XLevel->GetLevelInfo()->bMergeGamepadInput;
}

/*-----------------------------------------------------------------------------
    Setup.
-----------------------------------------------------------------------------*/

UBOOL USDL2Client::LoggingInput()
{
    return LogInput || InputTest != NULL;
}

//
// The pads present at start are opened at once and counted, as UC1's client does at init (TU 0x000286d0).
//
void USDL2Client::InitPads()
{
    guard(USDL2Client::InitPads);
    Pads = new FSDL2Pads;
    appMemzero( Pads, sizeof(FSDL2Pads) );
    for( INT i = 0; i < UC1_PAD_PORTS; i++ )
    {
        UC1PadReset( Pads->Port[i] );
#ifdef __EMSCRIPTEN__
        Pads->WebIndex[i] = -1;
#endif
    }
    if( SDL_InitSubSystem( SDL_INIT_GAMECONTROLLER ) != 0 )
    {
        debugf( NAME_Init, TEXT("SDL2 pads: SDL_INIT_GAMECONTROLLER failed: %s"), appFromAnsi(SDL_GetError()) );
        return;
    }
    Pads->Initialized = 1;
    Pads->On = UseJoystick != 0;
    Pads->RumbleTime = appSeconds();
    if( Pads->On )
        for( INT i = 0; i < SDL_NumJoysticks(); i++ )
            PadAdded( i );
    for( INT i = 0; i < UC1_PAD_PORTS; i++ )
        if( Pads->Port[i].Controller )
            Pads->BootCount++;
    debugf( NAME_Init, TEXT("SDL2 pads: %i of %i joystick(s) open as pads%s"), Pads->BootCount, SDL_NumJoysticks(),
        Pads->On ? TEXT("") : TEXT(" (UseJoystick=False)") );
    unguard;
}

void USDL2Client::ExitPads()
{
    guard(USDL2Client::ExitPads);
    if( !Pads )
        return;
    for( INT i = 0; i < UC1_PAD_PORTS; i++ )
        if( Pads->Port[i].Controller )
        {
            SDL_GameControllerRumble( Pads->Port[i].Controller, 0, 0, 0 );
            SDL_GameControllerClose( Pads->Port[i].Controller );
            Pads->Port[i].Controller = NULL;
        }
    if( Pads->Initialized )
        SDL_QuitSubSystem( SDL_INIT_GAMECONTROLLER );
    delete Pads;
    Pads = NULL;
    unguard;
}

//
// A pad arrived: the first free port (XInputOpen on the port it was plugged into).
//
void USDL2Client::PadAdded( INT DeviceIndex )
{
    guard(USDL2Client::PadAdded);
    if( !Pads || !Pads->Initialized || !Pads->On || !SDL_IsGameController( DeviceIndex ) )
        return;
    const SDL_JoystickID ID = SDL_JoystickGetDeviceInstanceID( DeviceIndex );
    for( INT i = 0; i < UC1_PAD_PORTS; i++ )
        if( Pads->Port[i].Controller && Pads->Port[i].InstanceID == ID )
            return;
    INT Slot = INDEX_NONE;
    for( INT i = PadsStartAtPlayerTwo ? 1 : 0; i < UC1_PAD_PORTS && Slot == INDEX_NONE; i++ )
        if( !Pads->Port[i].Controller )
            Slot = i;
    if( Slot == INDEX_NONE )
    {
        debugf( NAME_Log, TEXT("SDL2 pads: every port is in use, pad ignored") );
        return;
    }
    SDL_GameController* GC = SDL_GameControllerOpen( DeviceIndex );
    if( !GC )
    {
        debugf( NAME_Log, TEXT("SDL2 pads: SDL_GameControllerOpen failed: %s"), appFromAnsi(SDL_GetError()) );
        return;
    }
    // The port keeps its button positions: a button still down in them from a pad that went is released by the
    // first read of this one (UC1 never clears them).
    FUC1Pad& Pad = Pads->Port[Slot];
    Pad.Controller = GC;
    Pad.InstanceID = ID;
    const char* Name = SDL_GameControllerName( GC );
    SDL_strlcpy( Pads->Name[Slot], Name ? Name : "pad", sizeof(Pads->Name[Slot]) );
    debugf( NAME_Log, TEXT("SDL2 pads: pad %i connected: %s%s"), Slot, appFromAnsi(Pads->Name[Slot]),
        SDL_GameControllerHasRumble(GC) ? TEXT(" (rumble)") : TEXT("") );
#ifdef __EMSCRIPTEN__
    Pads->WebIndex[Slot] = -1;
    Pads->WebHaptics[Slot] = 0;
    Pads->HeldButtons[Slot] = Pads->HeldAxes[Slot] = 0;
    {
        const char* JoyName = SDL_JoystickName( SDL_GameControllerGetJoystick(GC) );
        INT Ordinal = 0;
        for( INT i = 0; i < UC1_PAD_PORTS; i++ )
            if( i != Slot && Pads->Port[i].Controller && Pads->Port[i].InstanceID < ID && JoyName )
            {
                const char* Other = SDL_JoystickName( SDL_GameControllerGetJoystick(Pads->Port[i].Controller) );
                if( Other && !SDL_strcmp(Other, JoyName) )
                    Ordinal++;
            }
        const INT Probe = JoyName ? WebPadProbe( JoyName, Ordinal ) : -1;
        Pads->WebIndex[Slot]   = Probe >= 0 ? (Probe >> 1) : -1;
        Pads->WebHaptics[Slot] = Probe >= 0 && (Probe & 1) && !SDL_GameControllerHasRumble(GC);
        if( !SDL_GameControllerHasRumble(GC) )
            debugf( NAME_Log, TEXT("SDL2 pads: pad %i rumble: %s"), Slot, Pads->WebHaptics[Slot]
                ? TEXT("the browser's dual-rumble vibrationActuator") : TEXT("none in this browser") );
        // The press that made the browser list this pad is SDL's resting state: the first read takes it as down.
        const DWORD Pressed = Pads->WebIndex[Slot] >= 0 ? WebPadPressed( Pads->WebIndex[Slot] ) : 0;
        for( INT b = 0; b < SDL_CONTROLLER_BUTTON_MAX && b < 32 && Pressed; b++ )
        {
            SDL_GameControllerButtonBind Bind = SDL_GameControllerGetBindForButton( GC, (SDL_GameControllerButton)b );
            if( Bind.bindType == SDL_CONTROLLER_BINDTYPE_BUTTON && Bind.value.button >= 0 && Bind.value.button < 31
            &&  (Pressed & (1u << Bind.value.button)) )
                Pads->HeldButtons[Slot] |= 1u << b;
        }
        for( INT a = 0; a < SDL_CONTROLLER_AXIS_MAX && Pressed; a++ )
        {
            SDL_GameControllerButtonBind Bind = SDL_GameControllerGetBindForAxis( GC, (SDL_GameControllerAxis)a );
            if( Bind.bindType == SDL_CONTROLLER_BINDTYPE_BUTTON && Bind.value.button >= 0 && Bind.value.button < 31
            &&  (Pressed & (1u << Bind.value.button)) )
                Pads->HeldAxes[Slot] |= 1u << a;
        }
        if( Pressed )
            debugf( NAME_Log, TEXT("SDL2 pads: pad %i appeared with browser buttons 0x%x down"), Slot, Pressed );
    }
#endif
    unguard;
}

//
// A pad went: its port's handle closes (XInputClose). On the Xbox the port keeps its button positions and the pad's
// return releases them; here the keyboard's player may play on without the pad, so what it held is released now.
//
void USDL2Client::PadRemoved( INT InstanceID )
{
    guard(USDL2Client::PadRemoved);
    if( !Pads )
        return;
    for( INT i = 0; i < UC1_PAD_PORTS; i++ )
        if( Pads->Port[i].Controller && Pads->Port[i].InstanceID == InstanceID )
        {
            debugf( NAME_Log, TEXT("SDL2 pads: pad %i disconnected: %s"), i, appFromAnsi(Pads->Name[i]) );
            FUC1Pad& Pad = Pads->Port[i];
            UViewport* Owner = PadOwner( i );
            for( INT b = 0; b < UC1_PAD_BUTTONS; b++ )
                if( Pad.ButtonPosition[b] > UC1_PAD_THRESHOLD )
                {
                    Pad.ButtonPosition[b] = 0;
                    if( Owner && Owner->Input )
                        Engine->InputEvent( Owner, (EInputKey)(UC1_IK_Joy1 + b), IST_Release );
                }
            Pad.RepeatKey = UC1_IK_None;
            SDL_GameControllerClose( Pads->Port[i].Controller );
            Pads->Port[i].Controller = NULL;
            Pads->Port[i].InstanceID = -1;
            Pads->Port[i].MotorSpeed[0] = Pads->Port[i].MotorSpeed[1] = 0;
            Pads->RumbleSent[i][0] = Pads->RumbleSent[i][1] = 0;
        }
    unguard;
}

//
// UseJoystick, every tick (the game's own option sets it on this live client). Off: every pad closes and what its
// buttons held is released; on: the pads present open.
//
void USDL2Client::PadsOnOff()
{
    guard(USDL2Client::PadsOnOff);
    if( !Pads || !Pads->Initialized || (UseJoystick != 0) == Pads->On )
        return;
    Pads->On = UseJoystick != 0;
    debugf( NAME_Log, TEXT("SDL2 pads: %s (UseJoystick)"), Pads->On ? TEXT("on") : TEXT("off") );
    if( Pads->On )
    {
        for( INT i = 0; i < SDL_NumJoysticks(); i++ )
            PadAdded( i );
        return;
    }
    for( INT Port = 0; Port < UC1_PAD_PORTS; Port++ )
    {
        FUC1Pad& Pad = Pads->Port[Port];
        if( !Pad.Controller )
            continue;
        UViewport* Owner = PadOwner( Port );
        for( INT b = 0; b < UC1_PAD_BUTTONS; b++ )
            if( Pad.ButtonPosition[b] > UC1_PAD_THRESHOLD && Owner && Owner->Input )
                Engine->InputEvent( Owner, (EInputKey)(UC1_IK_Joy1 + b), IST_Release );
        SDL_GameControllerRumble( Pad.Controller, 0, 0, 0 );
        SDL_GameControllerClose( Pad.Controller );
        UC1PadReset( Pad );
    }
    unguard;
}

UBOOL USDL2Client::PadConnected( INT Port )
{
    return Pads && Port >= 0 && Port < UC1_PAD_PORTS && Pads->Port[Port].Controller != NULL;
}

//
// The viewport that reads a port: the one whose GamePadIndex it is.
//
UViewport* USDL2Client::PadOwner( INT Port )
{
    for( INT i = 0; i < Viewports.Num(); i++ )
        if( Viewports(i)->GamePadIndex == Port )
            return Viewports(i);
    return NULL;
}

/*-----------------------------------------------------------------------------
    Reading.
-----------------------------------------------------------------------------*/

#ifdef __EMSCRIPTEN__
//
// The triggers' travel as the browser gives it (the standard layout's buttons 6 and 7, Gamepad.buttons[i].value):
// SDL's Emscripten driver reports those buttons as on or off at the browser's own threshold, and UC1's is 30/255.
//
static void WebPadTriggers( INT WebIndex, FUC1PadInput& In )
{
    EmscriptenGamepadEvent State;
    if( WebIndex < 0 || emscripten_get_gamepad_status( WebIndex, &State ) != EMSCRIPTEN_RESULT_SUCCESS )
        return;
    if( strcmp( State.mapping, "standard" ) != 0 || State.numButtons < 8 )
        return;
    for( INT t = 0; t < 2; t++ )
        In.Buttons[6 + t] = (BYTE)Clamp( (INT)( State.analogButton[6 + t] * 255.0 ), 0, 255 );
}
#endif

//
// A port's pad in UC1's terms (XInputGetState); in the browser with the press that listed the pad and the triggers'
// travel.
//
static void ReadPort( FSDL2Pads* Pads, INT Port, FUC1PadInput& In )
{
#ifdef __EMSCRIPTEN__
    UC1PadRead( Pads->Port[Port].Controller, In, Pads->HeldButtons[Port], Pads->HeldAxes[Port] );
    Pads->HeldButtons[Port] = Pads->HeldAxes[Port] = 0;
    WebPadTriggers( Pads->WebIndex[Port], In );
#else
    UC1PadRead( Pads->Port[Port].Controller, In );
#endif
}

//
// The viewport's input update (TU 0x0002ed60): in a level that merges the pads all four ports, else the viewport's
// own (a network split-screen player's is its replicated NetSplitID).
//
void USDL2Client::UpdateViewportPads( USDL2Viewport* Viewport, FLOAT DeltaSeconds )
{
    guard(USDL2Client::UpdateViewportPads);
    if( !Pads || !Pads->Initialized || !Viewport->Actor || !Viewport->Input )
        return;
    FSDL2PadSink Sink( this, Viewport );
    const UBOOL Merge = MergesPads( Viewport );
    const DOUBLE Now = appSeconds();
    FUC1PadInput In;
    if( Merge )
    {
        for( INT Port = 0; Port < UC1_PAD_PORTS; Port++ )
        {
            FUC1Pad& Pad = Pads->Port[Port];
            if( !Pad.Controller )
                continue;
            ReadPort( Pads, Port, In );
            UC1PadUpdate( Pad, Port, In, true, Now, Viewport->CurrentTime, DeltaSeconds, Sink );
        }
        return;
    }
    if( Viewport->Input->Viewport )
    {
        if( Viewport->Actor->NetSplitID != -1 )
            Viewport->GamePadIndex = Viewport->Actor->NetSplitID;
        const INT Port = Viewport->GamePadIndex;
        if( Port >= 0 && Port < UC1_PAD_PORTS && Pads->Port[Port].Controller )
        {
            FUC1Pad& Pad = Pads->Port[Port];
            ReadPort( Pads, Port, In );
            UC1PadUpdate( Pad, Port, In, false, Now, Viewport->CurrentTime, DeltaSeconds, Sink );
        }
    }
    unguard;
}

//
// Whether the lost-controller menu is for this viewport now: always for a pad-only player; for the first viewport's
// player, who also has the keyboard and the mouse, while the pad was the device last used (never with
// PadsStartAtPlayerTwo, where that player is the keyboard's alone).
//
static UBOOL LostControllerApplies( USDL2Client* Client, UViewport* Viewport )
{
    if( Client->Viewports.Num() && Viewport != Client->Viewports(0) )
        return 1;
    if( Client->PadsStartAtPlayerTwo )
        return 0;
    return Client->LastPadTime > 0.0 && Client->LastPadTime >= Client->LastKeyboardTime;
}

//
// The client's per-frame pad work (TU 0x00029f00): ports that come back clear their lost-controller flag, a port
// whose viewport lost its pad opens that player's lost-controller menu (not while the pads merge), the ports no
// viewport reads follow their pads and their Start joins a split-screen player on a game map, and in the menu level
// a client with no pad left opens the first player's lost-controller menu. Then the rumble.
//
void USDL2Client::TickPads()
{
    guard(USDL2Client::TickPads);
    if( !Pads || !Pads->Initialized )
        return;
    PadsOnOff();

    // The level: the menu level (its package's name starts with MenuLevel) or the attract mode (RollingDemo=true).
    UBOOL MenuLevel = 1, RollingDemo = 0;
    if( Viewports.Num() && Viewports(0)->Actor && Viewports(0)->Actor->XLevel )
    {
        ULevel* Level = Viewports(0)->Actor->XLevel;
        MenuLevel   = appStrnicmp( Level->GetOuter()->GetName(), TEXT("MenuLevel"), 9 ) == 0;
        RollingDemo = Level->URL.HasOption( TEXT("RollingDemo=true") );
    }

    INT Connected = 0;
    for( INT Port = 0; Port < UC1_PAD_PORTS; Port++ )
    {
        FUC1Pad& Pad = Pads->Port[Port];
        if( Pad.Controller )
        {
            Connected++;
            Pad.LostShown = 0;
        }
        UViewport* Owner = PadOwner( Port );
        if( Owner )
        {
            if( !Pad.Controller && !Pad.LostShown && Owner->Actor && !MergesPads( Owner )
            &&  LostControllerApplies( this, Owner ) )
            {
                ShowLostController( Owner );
                Pad.LostShown = 1;
            }
            continue;
        }
        if( !Pad.Controller )
            continue;
        FUC1PadInput In;
        ReadPort( Pads, Port, In );
        if( UC1PadUnowned( Pad, In ) && !MenuLevel && !RollingDemo )
        {
            if( LoggingInput() )
                debugf( SDL2INPUT, TEXT("join port=%i: Start on a pad no viewport reads"), Port );
            TryJoinSplit( Port );
        }
    }
    if( !Connected && MenuLevel && Pads->BootCount && !RollingDemo && Viewports.Num()
    &&  LostControllerApplies( this, Viewports(0) ) )
    {
        FUC1Pad& Pad = Pads->Port[Clamp( Viewports(0)->GamePadIndex, 0, UC1_PAD_PORTS - 1 )];
        if( !Pad.LostShown )
        {
            ShowLostController( Viewports(0) );
            Pad.LostShown = 1;
        }
    }

    TickRumble();
    unguard;
}

//
// The pads as a freshly started game has them: the Xbox relaunched the game for every level, opening the pads
// present (UXboxClient's init, TU 0x000286d0) with nothing held, repeated, lost or rumbling.
//
void USDL2Client::ResetPads()
{
    guard(USDL2Client::ResetPads);
    if( !Pads )
        return;
    Pads->BootCount = 0;
    for( INT Port = 0; Port < UC1_PAD_PORTS; Port++ )
    {
        FUC1Pad& Pad = Pads->Port[Port];
        SDL_GameController* Controller = Pad.Controller;
        const INT InstanceID = Pad.InstanceID;
        if( Controller )
            SDL_GameControllerRumble( Controller, 0, 0, 0 );
        UC1PadReset( Pad );
        Pad.Controller = Controller;
        Pad.InstanceID = InstanceID;
        Pads->RumbleSent[Port][0] = Pads->RumbleSent[Port][1] = 0;
        if( Controller )
            Pads->BootCount++;
    }
    Pads->RumbleTime = appSeconds();
    unguard;
}

//
// XInterfaceCommon.MenuLostController on the viewport's console, with its pad's port (TU 0x00029480).
//
void USDL2Client::ShowLostController( UViewport* Viewport )
{
    guard(USDL2Client::ShowLostController);
    const INT Port = Clamp( Viewport->GamePadIndex, 0, UC1_PAD_PORTS - 1 );
    debugf( NAME_Log, TEXT("SDL2 pads: player %i lost the pad on port %i"), Viewport->SplitIndex, Port );
    OpenMenuOnViewport( TEXT("XInterfaceCommon.MenuLostController"), *FString::Printf( TEXT("%d"), Port ), Viewport );
    unguard;
}

/*-----------------------------------------------------------------------------
    Rumble.
-----------------------------------------------------------------------------*/

void USDL2Client::PlayFeedbackEffect( INT Port, const TCHAR* EffectName )
{
    guard(USDL2Client::PlayFeedbackEffect);
    if( !Pads || Port < 0 || Port >= UC1_PAD_PORTS )
        return;
    UC1RumblePlay( Pads->Port[Port], TCHAR_TO_ANSI(EffectName) );
    if( LoggingInput() )
        debugf( SDL2INPUT, TEXT("rumble port=%i effect=%s strength=%.2f,%.2f time=%.2f,%.2f"), Port, EffectName,
            Pads->Port[Port].RumbleStrength[0], Pads->Port[Port].RumbleStrength[1],
            Pads->Port[Port].RumbleTime[0], Pads->Port[Port].RumbleTime[1] );
    unguard;
}

void USDL2Client::StopFeedbackEffect( INT Port )
{
    guard(USDL2Client::StopFeedbackEffect);
    if( !Pads || Port < 0 || Port >= UC1_PAD_PORTS )
        return;
    UC1RumbleStop( Pads->Port[Port] );
    unguard;
}

//
// Whether a viewport's console shows a menu the level is not drawn behind or that covers the screen.
//
UBOOL USDL2Client::MenuBlocksLevel( UViewport* Viewport )
{
    UConsole* Console = Viewport && Viewport->Actor && Viewport->Actor->Player
        ? Cast<UConsole>( Viewport->Actor->Player->Console ) : NULL;
    return Console && Console->CurMenu && (Console->CurMenu->bFullscreenOnly || !Console->CurMenu->bRenderLevel);
}

//
// The motors of every port (TU 0x00029110): off under a menu that hides or covers the level, while one viewport is
// drawn alone, or for a port whose player's vibration option is off or whose game is paused. A port's player is its
// viewport's, else the first viewport's.
//
void USDL2Client::TickRumble()
{
    guard(USDL2Client::TickRumble);
    const DOUBLE Now = appSeconds();
    FLOAT Delta = (FLOAT)(Now - Pads->RumbleTime);
    Pads->RumbleTime = Now;
    if( Delta <= 0.f )
        Delta = 0.f;

    UBOOL AllOff = FullscreenViewport != -1;
    for( INT i = 0; i < Viewports.Num() && !AllOff; i++ )
        if( MenuBlocksLevel( Viewports(i) ) )
            AllOff = 1;

    for( INT Port = 0; Port < UC1_PAD_PORTS; Port++ )
    {
        FUC1Pad& Pad = Pads->Port[Port];
        if( !Pad.Controller )
            continue;
        UViewport* Owner = PadOwner( Port );
        if( !Owner && Viewports.Num() )
            Owner = Viewports(0);
        APlayerController* PC = Owner ? Owner->Actor : NULL;
        const UBOOL Off = AllOff || !PC || !PC->Player || !PC->bEnableDamageForceFeedback || !PC->bForceFeedbackSupported
            || (PC->XLevel && PC->XLevel->IsPaused());
        if( !UC1RumbleUpdate( Pad, Delta, Off != 0 ) && !(Pad.MotorSpeed[0] | Pad.MotorSpeed[1]) )
            continue;

        // The motors run until told otherwise on the Xbox: SDL's request lasts a second and is renewed.
        _WORD Left = PadRumble ? Pad.MotorSpeed[0] : 0, Right = PadRumble ? Pad.MotorSpeed[1] : 0;
        _WORD* Sent = Pads->RumbleSent[Port];
        const UBOOL Changed = Sent[0] != Left || Sent[1] != Right;
        if( !Changed && (!(Left | Right) || Now - Pads->RumbleSentTime[Port] < 0.5) )
            continue;
        Sent[0] = Left;
        Sent[1] = Right;
        Pads->RumbleSentTime[Port] = Now;
#ifdef __EMSCRIPTEN__
        if( Pads->WebHaptics[Port] )
        {
            // The browser plays an effect for a time: until the next change the table's times allow, renewed.
            FLOAT Hold = 0.f;
            for( INT s = 0; s < 2; s++ )
                if( Pad.RumbleStrength[s] > 0.f && (Hold == 0.f || Pad.RumbleTime[s] < Hold) )
                    Hold = Pad.RumbleTime[s];
            const INT DurationMs = (Left | Right) ? Clamp( appRound( 1000.f * Min( Hold, 1.f ) ) + 50, 50, 1050 ) : 0;
            WebPadEffect( Pads->WebIndex[Port], Left / 65535.0, Right / 65535.0, DurationMs );
            if( Changed && LoggingInput() )
                debugf( SDL2INPUT, TEXT("motors port=%i left=%u right=%u browser %i ms"), Port, (DWORD)Left, (DWORD)Right, DurationMs );
            continue;
        }
#endif
        const INT Result = SDL_GameControllerRumble( Pad.Controller, Left, Right, (Left | Right) ? 1000 : 0 );
        if( Changed && LoggingInput() )
            debugf( SDL2INPUT, TEXT("motors port=%i left=%u right=%u sdl=%i"), Port, (DWORD)Left, (DWORD)Right, Result );
    }
    unguard;
}

/*-----------------------------------------------------------------------------
    Console commands.
-----------------------------------------------------------------------------*/

UBOOL USDL2Client::PadExec( const TCHAR* Cmd, FOutputDevice& Ar )
{
    guard(USDL2Client::PadExec);
    const TCHAR* Str = Cmd;
    if( ParseCommand( &Str, TEXT("XCLIENT") ) )
    {
        // XCLIENT CONTROLLER_CONNECTED <port>: whether the port (0..3) has a pad (TU 0x0002b857).
        if( ParseCommand( &Str, TEXT("CONTROLLER_CONNECTED") ) )
        {
            Ar.Log( PadConnected( Clamp( appAtoi(Str), 0, UC1_PAD_PORTS - 1 ) ) ? TEXT("TRUE") : TEXT("FALSE") );
            return 1;
        }
        return 0;
    }
    else if( ParseCommand( &Str, TEXT("NOTIFY_LEVEL_CHANGE") ) )
    {
        // A new level: the viewports' pads stop rumbling (TU 0x0002aa02). The Xbox then relaunched the game with
        // each player's pad and profile on the command line (XLIVE GET_RELAUNCH, TU 0x000173e0: PROF<pad>=, the
        // player's ProfileName or its URL's Name=), which SPLIT_PROF_GET reads in the next level.
        for( INT i = 0; i < 4; i++ )
            RelaunchProfile[i] = TEXT("");
        for( INT i = 0; i < Viewports.Num(); i++ )
        {
            APlayerController* PC = Viewports(i)->Actor;
            const INT Port = Viewports(i)->GamePadIndex;
            if( !PC || Port < 0 || Port > 3 )
                continue;
            RelaunchProfile[Port] = PC->ProfileName.Len() ? PC->ProfileName
                : FString( PC->XLevel ? PC->XLevel->URL.GetOption( TEXT("Name="), TEXT("") ) : TEXT("") );
        }
        if( Pads )
        {
            for( INT i = 0; i < Viewports.Num(); i++ )
            {
                const INT Port = Viewports(i)->GamePadIndex;
                if( Port >= 0 && Port < UC1_PAD_PORTS )
                    UC1RumbleStop( Pads->Port[Port] );
            }
            TickRumble();
        }
        return 1;
    }
    else if( ParseCommand( &Str, TEXT("PADS") ) )
    {
        for( INT i = 0; Pads && i < UC1_PAD_PORTS; i++ )
        {
            const FUC1Pad& P = Pads->Port[i];
            UViewport* Owner = PadOwner( i );
            FString Buttons;
            for( INT b = 0; b < UC1_PAD_BUTTONS; b++ )
                Buttons += FString::Printf( TEXT("%s%i"), b ? TEXT(",") : TEXT(""), (INT)P.ButtonPosition[b] );
            if( P.Controller )
                Ar.Logf( TEXT("pad %i: %s, player %s, sticks %.3f %.3f %.3f %.3f, buttons %s"), i, appFromAnsi(Pads->Name[i]),
                    Owner ? *FString::Printf( TEXT("%i"), Owner->SplitIndex ) : TEXT("none"),
                    P.Left[0], P.Left[1], P.Right[0], P.Right[1], *Buttons );
            else
                Ar.Logf( TEXT("pad %i: empty"), i );
        }
        return 1;
    }
    return 0;
    unguard;
}

/*-----------------------------------------------------------------------------
    The End.
-----------------------------------------------------------------------------*/
