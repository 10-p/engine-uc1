/*=============================================================================
    UC1PadTest.cpp: the pad layer's test, headless.

    Drives UC1's pad port logic (UC1Pad.cpp, the code the game runs) with SDL virtual game controllers and a clock of
    its own, records what it sends to the game and checks it against the Title Update XBE's behaviour: the button map
    and the 30/255 threshold, the stick values (sThumb/32768, up positive, no dead zone), the repeat (0.2 s, then 0.1 s
    of the viewport's clock; any release ends it), the merge mode's 0.4 gate and pad index, the ports no viewport reads
    (Start), a pad's departure and return, the rumble table, and the mouse's right-stick values. Exit status 0 when
    every check passes. Needs no display: SDL runs with its dummy video driver and only the joystick subsystems.
=============================================================================*/

#include "UC1Pad.h"
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <math.h>
#include <string>
#include <vector>

static int GChecks = 0, GFailures = 0;

static void Check( bool Ok, const char* What, const std::string& Detail = std::string() )
{
    GChecks++;
    if( !Ok )
    {
        GFailures++;
        printf( "FAIL %s %s\n", What, Detail.c_str() );
    }
}

static std::string Format( const char* Fmt, ... )
{
    char Buffer[512];
    va_list Args;
    va_start( Args, Fmt );
    vsnprintf( Buffer, sizeof(Buffer), Fmt, Args );
    va_end( Args );
    return Buffer;
}

static const char* KeyName( int Key )
{
    static char Buffer[16];
    if( Key >= UC1_IK_Joy1 && Key < UC1_IK_Joy1 + 16 )
        snprintf( Buffer, sizeof(Buffer), "Joy%d", Key - UC1_IK_Joy1 + 1 );
    else if( Key == UC1_IK_JoyX ) return "JoyX";
    else if( Key == UC1_IK_JoyY ) return "JoyY";
    else if( Key == UC1_IK_JoyU ) return "JoyU";
    else if( Key == UC1_IK_JoyV ) return "JoyV";
    else snprintf( Buffer, sizeof(Buffer), "0x%02x", Key );
    return Buffer;
}

static const char* ActionName( int Action )
{
    switch( Action )
    {
        case UC1_IST_Press: return "Press";
        case UC1_IST_Hold: return "Hold";
        case UC1_IST_Release: return "Release";
        case UC1_IST_Axis: return "Axis";
    }
    return "?";
}

//
// Records the stream: "Joy1 Press", "JoyX Axis 0.500000", "JoyX Direct 0.500000", "Pad 2".
//
class FRecorder : public FUC1PadSink
{
public:
    std::vector<std::string> Events;
    bool TakeAxes;      // an interaction takes the axis events (no DirectAxis)
    int GamePadIndex;
    FRecorder() : TakeAxes( false ), GamePadIndex( 0 ) {}
    bool InputEvent( int Port, int Key, int Action, float Delta )
    {
        if( Action == UC1_IST_Axis )
            Events.push_back( Format( "%s Axis %.6f", KeyName( Key ), Delta ) );
        else
            Events.push_back( Format( "%s %s", KeyName( Key ), ActionName( Action ) ) );
        return Action == UC1_IST_Axis ? TakeAxes : true;
    }
    void DirectAxis( int Port, int Key, float Value, float DeltaSeconds )
    {
        Events.push_back( Format( "%s Direct %.6f", KeyName( Key ), Value ) );
    }
    void SetGamePadIndex( int Port )
    {
        GamePadIndex = Port;
        Events.push_back( Format( "Pad %d", Port ) );
    }
    // The events other than the four axes (Axis and Direct lines).
    std::vector<std::string> Keys() const
    {
        std::vector<std::string> Out;
        for( size_t i = 0; i < Events.size(); i++ )
            if( Events[i].find( " Axis " ) == std::string::npos && Events[i].find( " Direct " ) == std::string::npos )
                Out.push_back( Events[i] );
        return Out;
    }
    void Clear() { Events.clear(); }
};

static std::string Join( const std::vector<std::string>& V )
{
    std::string Out;
    for( size_t i = 0; i < V.size(); i++ )
        Out += (i ? ", " : "") + V[i];
    return "[" + Out + "]";
}

static void CheckKeys( const FRecorder& R, const std::vector<std::string>& Expected, const char* What )
{
    const std::vector<std::string> Got = R.Keys();
    Check( Got == Expected, What, "got " + Join( Got ) + " expected " + Join( Expected ) );
}

/*-----------------------------------------------------------------------------
    A virtual pad.
-----------------------------------------------------------------------------*/

struct FVirtualPad
{
    SDL_Joystick*       Joystick;
    SDL_GameController* Controller;
    int                 Index;
    unsigned short      LastLow, LastHigh;
};

static int SDLCALL VirtualRumble( void* UserData, Uint16 Low, Uint16 High )
{
    FVirtualPad* Pad = (FVirtualPad*)UserData;
    Pad->LastLow = Low;
    Pad->LastHigh = High;
    return 0;
}

static bool Attach( FVirtualPad& Pad, const char* Name )
{
    SDL_VirtualJoystickDesc Desc;
    SDL_zero( Desc );
    Desc.version     = SDL_VIRTUAL_JOYSTICK_DESC_VERSION;
    Desc.type        = SDL_JOYSTICK_TYPE_GAMECONTROLLER;
    Desc.naxes       = SDL_CONTROLLER_AXIS_MAX;
    Desc.nbuttons    = SDL_CONTROLLER_BUTTON_DPAD_RIGHT + 1;
    Desc.button_mask = (1u << Desc.nbuttons) - 1;
    Desc.axis_mask   = (1u << Desc.naxes) - 1;
    Desc.name        = Name;
    Desc.userdata    = &Pad;
    Desc.Rumble      = VirtualRumble;
    Pad.Index = SDL_JoystickAttachVirtualEx( &Desc );
    if( Pad.Index < 0 )
        return false;
    Pad.Joystick = SDL_JoystickOpen( Pad.Index );
    SDL_JoystickSetVirtualAxis( Pad.Joystick, SDL_CONTROLLER_AXIS_TRIGGERLEFT, -32768 );
    SDL_JoystickSetVirtualAxis( Pad.Joystick, SDL_CONTROLLER_AXIS_TRIGGERRIGHT, -32768 );
    SDL_JoystickUpdate();
    Pad.Controller = SDL_GameControllerOpen( Pad.Index );
    Pad.LastLow = Pad.LastHigh = 0;
    return Pad.Controller != NULL;
}

static void Detach( FVirtualPad& Pad )
{
    const SDL_JoystickID ID = SDL_JoystickInstanceID( Pad.Joystick );
    SDL_JoystickClose( Pad.Joystick );
    for( int i = 0; i < SDL_NumJoysticks(); i++ )
        if( SDL_JoystickGetDeviceInstanceID( i ) == ID )
        {
            SDL_JoystickDetachVirtual( i );
            break;
        }
    SDL_JoystickUpdate();
    Pad.Joystick = NULL;
}

static void Button( FVirtualPad& Pad, SDL_GameControllerButton B, bool Down )
{
    SDL_JoystickSetVirtualButton( Pad.Joystick, B, Down ? SDL_PRESSED : SDL_RELEASED );
}

static void Axis( FVirtualPad& Pad, SDL_GameControllerAxis A, int Value )
{
    SDL_JoystickSetVirtualAxis( Pad.Joystick, A, (Sint16)Value );
}

// A trigger's raw value whose controller value is Value (0..32767).
static void Trigger( FVirtualPad& Pad, SDL_GameControllerAxis A, int Value )
{
    for( int Raw = -32768; Raw <= 32767; Raw++ )
    {
        SDL_JoystickSetVirtualAxis( Pad.Joystick, A, (Sint16)Raw );
        SDL_JoystickUpdate();
        if( SDL_GameControllerGetAxis( Pad.Controller, A ) >= Value )
            return;
    }
}

/*-----------------------------------------------------------------------------
    The frame loop.
-----------------------------------------------------------------------------*/

struct FFrame
{
    double AppSeconds;      // appSeconds() at the input update
    double ViewportTime;    // the viewport's CurrentTime (its last lock, a frame behind)
    float  DeltaSeconds;
};

static FFrame GFrame = { 1000.0, 999.984, 1.f / 60.f };

static void Step( FUC1Pad& Port, int PortIndex, FRecorder& R, bool Merge = false )
{
    SDL_JoystickUpdate();
    FUC1PadInput In;
    if( Port.Controller && SDL_GameControllerGetAttached( Port.Controller ) )
        UC1PadRead( Port.Controller, In );
    else
        memset( &In, 0, sizeof(In) );
    UC1PadUpdate( Port, PortIndex, In, Merge, GFrame.AppSeconds, GFrame.ViewportTime, GFrame.DeltaSeconds, R );
    GFrame.ViewportTime = GFrame.AppSeconds;
    GFrame.AppSeconds  += GFrame.DeltaSeconds;
}

/*-----------------------------------------------------------------------------
    The checks.
-----------------------------------------------------------------------------*/

static void TestButtons( FVirtualPad& V, FUC1Pad& P )
{
    FRecorder R;
    Step( P, 0, R );
    CheckKeys( R, {}, "rest: no key events" );
    Check( R.Events.size() == 8, "rest: four axes, each an Axis event then DirectAxis", Join( R.Events ) );
    Check( R.Events.size() == 8 && R.Events[0] == "JoyX Axis 0.000000" && R.Events[1] == "JoyX Direct 0.000000"
        && R.Events[6] == "JoyV Axis 0.000000" && R.Events[7] == "JoyV Direct 0.000000", "rest: axis order JoyX JoyY JoyU JoyV", Join( R.Events ) );

    // The button table: SDL control -> IK_Joy1..16 (A B X Y Black White LT RT DPad Start Back LThumb RThumb).
    struct { SDL_GameControllerButton B; const char* Key; } Map[] =
    {
        { SDL_CONTROLLER_BUTTON_A, "Joy1" }, { SDL_CONTROLLER_BUTTON_B, "Joy2" }, { SDL_CONTROLLER_BUTTON_X, "Joy3" },
        { SDL_CONTROLLER_BUTTON_Y, "Joy4" }, { SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, "Joy5" },
        { SDL_CONTROLLER_BUTTON_LEFTSHOULDER, "Joy6" }, { SDL_CONTROLLER_BUTTON_DPAD_UP, "Joy9" },
        { SDL_CONTROLLER_BUTTON_DPAD_DOWN, "Joy10" }, { SDL_CONTROLLER_BUTTON_DPAD_LEFT, "Joy11" },
        { SDL_CONTROLLER_BUTTON_DPAD_RIGHT, "Joy12" }, { SDL_CONTROLLER_BUTTON_START, "Joy13" },
        { SDL_CONTROLLER_BUTTON_BACK, "Joy14" }, { SDL_CONTROLLER_BUTTON_LEFTSTICK, "Joy15" },
        { SDL_CONTROLLER_BUTTON_RIGHTSTICK, "Joy16" },
    };
    for( size_t i = 0; i < sizeof(Map) / sizeof(Map[0]); i++ )
    {
        R.Clear();
        Button( V, Map[i].B, true );
        Step( P, 0, R );
        Button( V, Map[i].B, false );
        Step( P, 0, R );
        CheckKeys( R, { std::string(Map[i].Key) + " Press", std::string(Map[i].Key) + " Release" },
            (std::string("button map ") + Map[i].Key).c_str() );
    }

    // The triggers are analog buttons: down above 30 of 255 (controller value * 255 / 32767).
    struct { SDL_GameControllerAxis A; const char* Key; } Triggers[] =
        { { SDL_CONTROLLER_AXIS_TRIGGERLEFT, "Joy7" }, { SDL_CONTROLLER_AXIS_TRIGGERRIGHT, "Joy8" } };
    for( int t = 0; t < 2; t++ )
    {
        R.Clear();
        Trigger( V, Triggers[t].A, 3855 );          // 30 of 255
        Step( P, 0, R );
        Check( P.ButtonPosition[6 + t] == 30, "trigger position 30", Format( "%d", P.ButtonPosition[6 + t] ) );
        CheckKeys( R, {}, "trigger at 30: no press" );
        Trigger( V, Triggers[t].A, 3984 );          // 31 of 255
        Step( P, 0, R );
        Check( P.ButtonPosition[6 + t] == 31, "trigger position 31", Format( "%d", P.ButtonPosition[6 + t] ) );
        CheckKeys( R, { std::string(Triggers[t].Key) + " Press" }, "trigger above 30: press" );
        R.Clear();
        Trigger( V, Triggers[t].A, 32767 );
        Step( P, 0, R );
        Check( P.ButtonPosition[6 + t] == 255, "trigger position 255", Format( "%d", P.ButtonPosition[6 + t] ) );
        CheckKeys( R, {}, "trigger held: no second press" );
        Axis( V, Triggers[t].A, -32768 );
        Trigger( V, Triggers[t].A, 3855 );
        Step( P, 0, R );
        CheckKeys( R, { std::string(Triggers[t].Key) + " Release" }, "trigger back to 30: release" );
        Axis( V, Triggers[t].A, -32768 );
        Step( P, 0, R );
    }
}

static void TestSticks( FVirtualPad& V, FUC1Pad& P )
{
    FRecorder R;
    Axis( V, SDL_CONTROLLER_AXIS_LEFTX, 16384 );
    Axis( V, SDL_CONTROLLER_AXIS_LEFTY, -32768 );   // SDL: up
    Axis( V, SDL_CONTROLLER_AXIS_RIGHTX, -32768 );
    Axis( V, SDL_CONTROLLER_AXIS_RIGHTY, 9830 );    // SDL: down
    Step( P, 0, R );
    std::vector<std::string> Expected =
    {
        "JoyX Axis 0.500000", "JoyX Direct 0.500000",
        "JoyY Axis 0.999969", "JoyY Direct 0.999969",
        "JoyU Axis -1.000000", "JoyU Direct -1.000000",
        "JoyV Axis -0.299988", "JoyV Direct -0.299988",
    };
    Check( R.Events == Expected, "sticks: sThumb/32768, up positive, no dead zone", Join( R.Events ) );
    R.Clear();
    R.TakeAxes = true;
    Step( P, 0, R );
    Check( R.Events.size() == 4, "sticks: an axis taken by an interaction is not given to the bindings", Join( R.Events ) );
    R.TakeAxes = false;
    Axis( V, SDL_CONTROLLER_AXIS_LEFTX, 0 );
    Axis( V, SDL_CONTROLLER_AXIS_LEFTY, 0 );
    Axis( V, SDL_CONTROLLER_AXIS_RIGHTX, 0 );
    Axis( V, SDL_CONTROLLER_AXIS_RIGHTY, 0 );
    Step( P, 0, R );
}

static void TestRepeat( FVirtualPad& V, FUC1Pad& P )
{
    FRecorder R;
    GFrame.DeltaSeconds = 0.01f;
    const double Pressed = GFrame.AppSeconds;
    Button( V, SDL_CONTROLLER_BUTTON_DPAD_UP, true );
    Step( P, 0, R );
    std::vector<double> Holds;
    for( int i = 0; i < 60; i++ )
    {
        R.Clear();
        const double ViewportTime = GFrame.ViewportTime;
        Step( P, 0, R );
        if( !R.Keys().empty() )
        {
            Check( R.Keys() == std::vector<std::string>{ "Joy9 Hold" }, "repeat: IST_Hold of the held key", Join( R.Keys() ) );
            Holds.push_back( ViewportTime - Pressed );
        }
    }
    // Pressed at appSeconds t: the first hold once the viewport's clock reaches t + 0.2, then every 0.1 s of it.
    Check( Holds.size() == 4, "repeat: four holds in 0.6 s", Format( "%d", (int)Holds.size() ) );
    if( Holds.size() == 4 )
    {
        Check( fabs( Holds[0] - 0.20 ) < 0.0101, "repeat: first after 0.2 s", Format( "%.4f", Holds[0] ) );
        Check( fabs( Holds[1] - Holds[0] - 0.1 ) < 0.0101, "repeat: then every 0.1 s", Format( "%.4f", Holds[1] - Holds[0] ) );
        Check( fabs( Holds[3] - Holds[2] - 0.1 ) < 0.0101, "repeat: every 0.1 s", Format( "%.4f", Holds[3] - Holds[2] ) );
    }

    // Any release ends the repeat: A pressed while Up is held repeats A; Up's release stops it.
    R.Clear();
    Button( V, SDL_CONTROLLER_BUTTON_A, true );
    Step( P, 0, R );
    Button( V, SDL_CONTROLLER_BUTTON_DPAD_UP, false );
    Step( P, 0, R );
    for( int i = 0; i < 40; i++ )
        Step( P, 0, R );
    CheckKeys( R, { "Joy1 Press", "Joy9 Release" }, "repeat: any release ends it" );
    Button( V, SDL_CONTROLLER_BUTTON_A, false );
    R.Clear();
    Step( P, 0, R );
    CheckKeys( R, { "Joy1 Release" }, "repeat: release" );
    GFrame.DeltaSeconds = 1.f / 60.f;
}

static void TestMerge( FVirtualPad& V, FUC1Pad& P )
{
    FRecorder R;
    R.GamePadIndex = 0;
    Step( P, 2, R, true );
    Check( R.Events.empty(), "merge: idle sticks send nothing", Join( R.Events ) );

    // 0.39 of the stick's travel is under the 0.4 gate; 0.4 (0.16 squared) passes it.
    Axis( V, SDL_CONTROLLER_AXIS_LEFTX, 12780 );
    Step( P, 2, R, true );
    Check( R.Events.empty(), "merge: a stick under 0.4 sends nothing", Join( R.Events ) );
    Axis( V, SDL_CONTROLLER_AXIS_LEFTX, 13108 );
    Step( P, 2, R, true );
    Check( R.Events.size() == 9 && R.Events[0] == "Pad 2", "merge: a stick at 0.4 sends the axes and takes the pad index", Join( R.Events ) );
    R.Clear();
    Axis( V, SDL_CONTROLLER_AXIS_LEFTX, 0 );
    Step( P, 2, R, true );
    Check( R.Events.size() == 9 && R.Events[1] == "JoyX Axis 0.000000", "merge: the frame after, the centred stick is sent once", Join( R.Events ) );
    R.Clear();
    Step( P, 2, R, true );
    Check( R.Events.empty(), "merge: then nothing", Join( R.Events ) );

    // Button edges set the pad index first.
    Button( V, SDL_CONTROLLER_BUTTON_B, true );
    Step( P, 2, R, true );
    Button( V, SDL_CONTROLLER_BUTTON_B, false );
    Step( P, 2, R, true );
    CheckKeys( R, { "Pad 2", "Joy2 Press", "Pad 2", "Joy2 Release" }, "merge: each edge takes the pad index first" );
}

static void TestUnowned( FVirtualPad& V, FUC1Pad& P )
{
    FUC1PadInput In;
    SDL_JoystickUpdate();
    UC1PadRead( P.Controller, In );
    Check( !UC1PadUnowned( P, In ), "unowned: nothing pressed" );
    Button( V, SDL_CONTROLLER_BUTTON_A, true );
    SDL_JoystickUpdate();
    UC1PadRead( P.Controller, In );
    Check( !UC1PadUnowned( P, In ), "unowned: A is not Start" );
    Button( V, SDL_CONTROLLER_BUTTON_START, true );
    SDL_JoystickUpdate();
    UC1PadRead( P.Controller, In );
    Check( UC1PadUnowned( P, In ), "unowned: Start's press" );
    SDL_JoystickUpdate();
    UC1PadRead( P.Controller, In );
    Check( !UC1PadUnowned( P, In ), "unowned: Start held is one press" );
    Button( V, SDL_CONTROLLER_BUTTON_START, false );
    Button( V, SDL_CONTROLLER_BUTTON_A, false );
    SDL_JoystickUpdate();
    UC1PadRead( P.Controller, In );
    UC1PadUnowned( P, In );
}

static void TestHotPlug( FVirtualPad& V, FUC1Pad& P, int& Index )
{
    FRecorder R;
    Button( V, SDL_CONTROLLER_BUTTON_DPAD_LEFT, true );
    Step( P, 0, R );
    // The pad goes while Left is held: the port keeps its positions and repeats the held key, as UC1 does.
    Detach( V );
    SDL_GameControllerClose( P.Controller );
    P.Controller = NULL;
    R.Clear();
    for( int i = 0; i < 30; i++ )
        Step( P, 0, R );
    Check( R.Events.empty(), "hot-plug: a port with no pad sends nothing", Join( R.Events ) );
    Check( P.ButtonPosition[10] == 255, "hot-plug: the port keeps its positions" );
    // A pad back on the port: its first read releases what the old one held.
    Attach( V, "UC1 pad test 0" );
    P.Controller = V.Controller;
    R.Clear();
    Step( P, 0, R );
    CheckKeys( R, { "Joy11 Release" }, "hot-plug: the returning pad's first read releases the held key" );
}

static void TestRumble()
{
    FUC1Pad P;
    UC1PadReset( P );
    UC1RumblePlay( P, "damage" );
    Check( UC1RumbleUpdate( P, 0.f, false ) && P.MotorSpeed[0] == 65535 && P.MotorSpeed[1] == 65535,
        "rumble: Damage (case-insensitive) at full strength", Format( "%u %u", P.MotorSpeed[0], P.MotorSpeed[1] ) );
    Check( !UC1RumbleUpdate( P, 0.1f, false ), "rumble: unchanged while it runs" );
    Check( UC1RumbleUpdate( P, 0.11f, false ) && P.MotorSpeed[0] == 0 && P.MotorSpeed[1] == 0, "rumble: Damage stops after 0.2 s" );
    UC1RumblePlay( P, "LightningGunFire" );
    UC1RumbleUpdate( P, 0.f, false );
    Check( P.MotorSpeed[0] == 65535 && P.MotorSpeed[1] == 32767, "rumble: LightningGunFire left 1.0 right 0.5",
        Format( "%u %u", P.MotorSpeed[0], P.MotorSpeed[1] ) );
    UC1RumblePlay( P, "BLinkGunBeam1" );
    UC1RumbleUpdate( P, 0.f, false );
    UC1RumbleUpdate( P, 0.16f, false );
    Check( P.MotorSpeed[0] == 39321 && P.MotorSpeed[1] == 0, "rumble: BLinkGunBeam1's right side ends first",
        Format( "%u %u", P.MotorSpeed[0], P.MotorSpeed[1] ) );
    UC1RumblePlay( P, "minifireb" );
    UC1RumbleUpdate( P, 0.f, false );
    UC1RumbleUpdate( P, 60.f, false );
    Check( P.MotorSpeed[0] == 65535, "rumble: a 999 s effect runs until stopped" );
    UC1RumbleStop( P );
    Check( UC1RumbleUpdate( P, 0.f, false ) && P.MotorSpeed[0] == 0 && P.MotorSpeed[1] == 0, "rumble: stop" );
    UC1RumblePlay( P, "NoSuchEffect" );
    UC1RumbleUpdate( P, 0.f, false );
    Check( P.MotorSpeed[0] == 32767 && P.MotorSpeed[1] == 32767, "rumble: an unknown name plays the table's end (0.5 for 0.1 s)",
        Format( "%u %u", P.MotorSpeed[0], P.MotorSpeed[1] ) );
    UC1RumblePlay( P, "Default" );
    UC1RumbleUpdate( P, 0.f, true );
    Check( P.MotorSpeed[0] == 0 && P.MotorSpeed[1] == 0, "rumble: off (menu, pause, the player's option)" );
    Check( GUC1RumbleEffects[UC1_RUMBLE_EFFECTS - 1].Name && !strcmp( GUC1RumbleEffects[UC1_RUMBLE_EFFECTS - 1].Name, "BigDeath" ),
        "rumble: 27 effects" );
}

static void TestMouse()
{
    // UC1's look: binding "Axis aBaseX SpeedBase=32768.0 DeadZone=0.4", Remap with the Hybrid preset (0.5, 4) and the
    // default rate maxima. The stick value given for a rate must turn the view at that rate.
    const float Rates[] = { 1.f, 37.5f, 300.f, 749.f, 1499.f, -600.f };
    for( size_t i = 0; i < sizeof(Rates) / sizeof(Rates[0]); i++ )
    {
        const float V = UC1MouseStickValue( Rates[i], 0.5f, 4.f, 1500.f, 32768.f, 0.4f );
        const float Got = UC1Remap( UC1AxisValue( V, 32768.f, 0.4f ), 0.5f, 4.f, 1500.f );
        Check( fabsf( Got - Rates[i] ) < 0.01f * fabsf( Rates[i] ) + 0.01f, "mouse: the stick value turns at the rate asked",
            Format( "rate %.3f value %.6f turns %.3f", Rates[i], V, Got ) );
    }
    // Past the stick's fastest turn the value goes past its full tilt, and still turns at the rate asked: no cap.
    const float Fast[] = { 1500.f, 1501.f, 5000.f, 40000.f, -250000.f };
    for( size_t i = 0; i < sizeof(Fast) / sizeof(Fast[0]); i++ )
    {
        const float V = UC1MouseStickValue( Fast[i], 0.5f, 4.f, 1500.f, 32768.f, 0.4f );
        const float Got = UC1Remap( UC1AxisValue( V, 32768.f, 0.4f ), 0.5f, 4.f, 1500.f );
        Check( fabsf( Got - Fast[i] ) < 1e-4f * fabsf( Fast[i] ) && (fabsf( Fast[i] ) <= 1500.f || fabsf( V ) > 1.f),
            "mouse: past the fastest turn, the stick value turns at the rate asked", Format( "rate %.1f value %.6f turns %.3f",
            Fast[i], V, Got ) );
        const float Lin = UC1MouseStickValue( Fast[i], 0.f, 1.f, 1500.f, 32768.f, 0.4f );
        const float GotLin = UC1Remap( UC1AxisValue( Lin, 32768.f, 0.4f ), 0.f, 1.f, 1500.f );
        Check( fabsf( GotLin - Fast[i] ) < 1e-4f * fabsf( Fast[i] ), "mouse: the Linear preset has no cap either",
            Format( "rate %.1f value %.6f turns %.3f", Fast[i], Lin, GotLin ) );
    }
    Check( UC1MouseStickValue( 0.f, 0.5f, 4.f, 1500.f, 32768.f, 0.4f ) == 0.f, "mouse: no motion, no tilt" );
    const float Linear = UC1MouseStickValue( 375.f, 0.f, 1.f, 750.f, 32768.f, 0.4f );
    Check( fabsf( Linear - 0.7f ) < 1e-5f, "mouse: the Linear preset at half rate is half past the dead zone", Format( "%.6f", Linear ) );
}

int main( int argc, char** argv )
{
    SDL_SetHint( SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1" );
    if( SDL_Init( SDL_INIT_GAMECONTROLLER ) != 0 )
    {
        printf( "SDL_Init failed: %s\n", SDL_GetError() );
        return 2;
    }
    FVirtualPad V;
    if( !Attach( V, "UC1 pad test 0" ) )
    {
        printf( "virtual pad failed: %s\n", SDL_GetError() );
        return 2;
    }
    FUC1Pad P;
    UC1PadReset( P );
    P.Controller = V.Controller;
    P.InstanceID = SDL_JoystickInstanceID( V.Joystick );
    int Index = V.Index;

    TestButtons( V, P );
    TestSticks( V, P );
    TestRepeat( V, P );
    TestMerge( V, P );
    TestUnowned( V, P );
    TestHotPlug( V, P, Index );
    TestRumble();
    TestMouse();

    SDL_Quit();
    printf( "uc1-padtest: %d checks, %d failed\n", GChecks, GFailures );
    return GFailures ? 1 : 0;
}
