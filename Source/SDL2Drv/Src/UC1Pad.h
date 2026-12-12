/*=============================================================================
    UC1Pad.h: UC1's game pad port logic (the Title Update XBE's UXboxClient and UXboxViewport pad code) on SDL's
    game controllers, with no engine types, so that the standalone pad test drives exactly the code the game runs.

    A port is one pad record of UC1's client: the pad's handle, its sticks this frame and the frame before, the
    sixteen button positions (0..255), the key being repeated, the lost-controller flag and the rumble state.
    The engine side (SDL2Pads.cpp) gives each update an FUC1PadSink that turns the port's output into
    UEngine::InputEvent and UInput::DirectAxis calls.
=============================================================================*/

#ifndef _INC_UC1PAD
#define _INC_UC1PAD

#include "SDL.h"

// UC1's EInputKey and EInputAction values the pad produces (Engine/Interactions.uc).
enum
{
    UC1_IK_None         = 0x00,
    UC1_IK_Joy1         = 0xC8,     // .. IK_Joy16 = 0xD7, in the order of the button table below
    UC1_IK_JoyX         = 0xE0,     // left stick X
    UC1_IK_JoyY         = 0xE1,     // left stick Y (up is +)
    UC1_IK_JoyU         = 0xE8,     // right stick X
    UC1_IK_JoyV         = 0xE9,     // right stick Y (up is +)

    UC1_IST_Press       = 1,
    UC1_IST_Hold        = 2,
    UC1_IST_Release     = 3,
    UC1_IST_Axis        = 4,
};

enum
{
    UC1_PAD_PORTS       = 4,
    UC1_PAD_BUTTONS     = 16,
    UC1_PAD_THRESHOLD   = 30,       // XINPUT_GAMEPAD_MAX_CROSSTALK: a button is down above it
    UC1_PAD_START       = 12,       // the Start button's index (IK_Joy13)
    UC1_RUMBLE_EFFECTS  = 27,
};

// The pad's buttons in UC1's table order (TU 0x0040cd90 maps button i to IK_Joy1+i): the eight analog buttons A B X Y
// Black White LeftTrigger RightTrigger, then the digital ones DPadUp DPadDown DPadLeft DPadRight Start Back LeftThumb
// RightThumb.
extern const char* const GUC1PadButtonNames[UC1_PAD_BUTTONS];

// The repeat of a held button (TU 0x0002e8d0): first after 0.2 s of appSeconds, then every 0.1 s of the viewport's
// clock. In merge mode a stick moves the viewport's pad only past 0.4 of its travel (0.16 squared).
extern const double GUC1PadRepeatDelay;
extern const double GUC1PadRepeatRate;
extern const float  GUC1PadMergeGate;

//
// A pad's state as UC1 reads it with XInputGetState: the button positions (the analog buttons 0..255, the digital
// ones 0 or 255) and the sticks at sThumb/32768 with up positive, no dead zone and no clamp.
//
struct FUC1PadInput
{
    unsigned char   Buttons[UC1_PAD_BUTTONS];
    float           Left[2];
    float           Right[2];
};

//
// One port of UC1's client (UXboxClient + 0xe4 + port * 0xac).
//
struct FUC1Pad
{
    SDL_GameController* Controller;             // the open pad, NULL for none (the XInput handle)
    int             InstanceID;                 // its SDL joystick instance
    float           Left[2], Right[2];          // the sticks read this frame
    float           PrevLeft[2], PrevRight[2];  // and the frame before
    unsigned char   ButtonPosition[UC1_PAD_BUTTONS];
    int             RepeatKey;                  // the key repeated while held, UC1_IK_None for none
    double          NextRepeatTime;
    unsigned char   LostShown;                  // the lost-controller menu was opened for this port
    float           RumbleStrength[2];          // left (low-frequency) and right (high-frequency) motors, 0..1
    float           RumbleTime[2];              // seconds each side has left (999: until stopped)
    unsigned short  MotorSpeed[2];              // the motor speeds last sent
};

//
// What a port's update gives the game (SDL2Pads.cpp: the engine; the pad test: a recorder).
//
class FUC1PadSink
{
public:
    virtual ~FUC1PadSink() {}
    // A key event to the viewport (UEngine::InputEvent); returns whether something took it.
    virtual bool InputEvent( int Port, int Key, int Action, float Delta ) = 0;
    // An axis nothing took, to the viewport's input bindings (UInput::DirectAxis).
    virtual void DirectAxis( int Port, int Key, float Value, float DeltaSeconds ) = 0;
    // Merge mode: the viewport's pad becomes this port (Player.GamePadIndex).
    virtual void SetGamePadIndex( int Port ) = 0;
};

// Clears a port's record (no pad, nothing held).
void UC1PadReset( FUC1Pad& Pad );

// The controller's state in UC1's terms (XInputGetState). HeldButtons/HeldAxes (bits of SDL's buttons and axes) read
// as pressed: a press the browser made before SDL saw the pad.
void UC1PadRead( SDL_GameController* Controller, FUC1PadInput& Out, unsigned HeldButtons=0, unsigned HeldAxes=0 );

//
// One port's update for the viewport that reads it (UXboxViewport's per-port update, TU 0x0002e8d0): button edges at
// the threshold as key presses and releases, the four stick axes, the repeat of the last pressed button. Merge is
// LevelInfo.bMergeGamepadInput; AppSeconds is appSeconds() now and ViewportTime the viewport's CurrentTime.
//
void UC1PadUpdate( FUC1Pad& Pad, int Port, const FUC1PadInput& In, bool Merge, double AppSeconds,
    double ViewportTime, float DeltaSeconds, FUC1PadSink& Sink );

//
// A port no viewport reads (the client's tick, TU 0x00029f00): its button positions follow the pad, nothing is sent.
// Returns whether Start went down.
//
bool UC1PadUnowned( FUC1Pad& Pad, const FUC1PadInput& In );

// The rumble effect table (TU 0x0040c4d0).
struct FUC1RumbleEffect
{
    float       Strength[2];    // left, right (0..1)
    float       Time[2];        // seconds; 999 until stopped
    const char* Name;
};
extern const FUC1RumbleEffect GUC1RumbleEffects[UC1_RUMBLE_EFFECTS];

// Starts an effect on a port by its name, case-insensitive; an unknown name stops the port (TU 0x00028ff0).
void UC1RumblePlay( FUC1Pad& Pad, const char* Name );
// Stops the port's motors (TU 0x000282d0).
void UC1RumbleStop( FUC1Pad& Pad );
//
// Advances the port's rumble by DeltaSeconds (TU 0x00029110) and returns whether the motor speeds changed (the moment
// UC1 calls XInputSetState). Off: the motors are stopped (a full-screen menu, a paused game, the player's vibration
// option off).
//
bool UC1RumbleUpdate( FUC1Pad& Pad, float DeltaSeconds, bool Off );

//
// The mouse as the right stick (a PC addition): the stick value that, through a binding "Axis <a> SpeedBase=SpeedBase
// DeadZone=DeadZone" and XBoxPlayerInput.Remap(a, Scale, Exponent, RateMax), turns the view at Rate (in Remap's
// output units). Past RateMax it goes beyond the stick's full tilt, along the same curve. Its sign is Rate's.
//
float UC1MouseStickValue( float Rate, float Scale, float Exponent, float RateMax, float SpeedBase, float DeadZone );
// XBoxPlayerInput.Remap: the turn rate a binding's axis value gives (Engine/XBoxPlayerInput.uc).
float UC1Remap( float In, float Scale, float Exponent, float RateMax );
// The binding's axis value for a stick value (UInput's AXIS with SpeedBase, TU 0x000fd7b0).
float UC1AxisValue( float Speed, float SpeedBase, float DeadZone );

#endif
