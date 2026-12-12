/*=============================================================================
    UC1Pad.cpp: UC1's game pad port logic (UC1Pad.h).
=============================================================================*/

#include "UC1Pad.h"
#include <string.h>
#include <math.h>

const char* const GUC1PadButtonNames[UC1_PAD_BUTTONS] =
{
    "A", "B", "X", "Y", "Black", "White", "LeftTrigger", "RightTrigger",
    "DPadUp", "DPadDown", "DPadLeft", "DPadRight", "Start", "Back", "LeftThumb", "RightThumb",
};

const double GUC1PadRepeatDelay = 0.2;      // TU 0x003b3a38
const double GUC1PadRepeatRate  = 0.1;      // TU 0x003b3a28
const float  GUC1PadMergeGate   = 0.16f;    // TU 0x003b3a30

// TU 0x0040c4d0. The last entry is the table's end, played for a name that is not in it.
const FUC1RumbleEffect GUC1RumbleEffects[UC1_RUMBLE_EFFECTS] =
{
    { { 1.0f, 1.0f  }, { 1.0f,   1.0f   }, "Default" },
    { { 1.0f, 1.0f  }, { 0.2f,   0.2f   }, "Damage" },
    { { 1.0f, 1.0f  }, { 0.2f,   0.2f   }, "ShieldGunFire" },
    { { 0.2f, 0.2f  }, { 999.f,  999.f  }, "ShieldNoise" },
    { { 0.3f, 0.3f  }, { 0.2f,   0.2f   }, "RocketLauncherPlunger" },
    { { 0.2f, 0.2f  }, { 0.1f,   0.1f   }, "RocketLauncherLoad" },
    { { 1.0f, 1.0f  }, { 0.2f,   0.2f   }, "RocketLauncherFire" },
    { { 0.6f, 1.0f  }, { 0.3f,   0.15f  }, "BLinkGunBeam1" },
    { { 1.0f, 1.0f  }, { 0.2f,   0.2f   }, "BLinkedFire" },
    { { 0.8f, 0.8f  }, { 0.1f,   0.1f   }, "LinkAltFire" },
    { { 1.0f, 1.0f  }, { 999.f,  999.f  }, "minifireb" },
    { { 0.75f,0.75f }, { 999.f,  999.f  }, "minialtfireb" },
    { { 0.3f, 0.3f  }, { 999.f,  999.f  }, "miniempty" },
    { { 0.0f, 1.0f  }, { 0.2f,   0.2f   }, "AssaultRifleFire" },
    { { 1.0f, 1.0f  }, { 0.2f,   0.2f   }, "AssaultRifleAltFire" },
    { { 1.0f, 1.0f  }, { 0.2f,   0.2f   }, "PainterRifleAltFire" },
    { { 0.5f, 0.5f  }, { 0.4f,   0.4f   }, "BioRifleLoad" },
    { { 1.0f, 1.0f  }, { 0.2f,   0.2f   }, "BioRifleFire" },
    { { 1.0f, 1.0f  }, { 0.2f,   0.2f   }, "FlakCannonAltFire" },
    { { 1.0f, 1.0f  }, { 0.2f,   0.2f   }, "FlakCannonFire" },
    { { 1.0f, 1.0f  }, { 0.2f,   0.2f   }, "TranslocatorFire" },
    { { 0.5f, 0.5f  }, { 0.1f,   0.1f   }, "TranslocatorModuleRegeneration" },
    { { 1.0f, 1.0f  }, { 0.2f,   0.2f   }, "ShockRifleFire" },
    { { 1.0f, 1.0f  }, { 0.2f,   0.2f   }, "ShockRifleAltFire" },
    { { 1.0f, 0.5f  }, { 0.3f,   0.3f   }, "LightningGunFire" },
    { { 0.2f, 0.2f  }, { 0.2f,   0.2f   }, "Death" },
    { { 1.0f, 1.0f  }, { 0.4f,   0.4f   }, "BigDeath" },
};
static const FUC1RumbleEffect GUC1RumbleUnknown = { { 0.5f, 0.5f }, { 0.1f, 0.1f }, "" };

void UC1PadReset( FUC1Pad& Pad )
{
    memset( &Pad, 0, sizeof(Pad) );
    Pad.InstanceID = -1;
    Pad.RepeatKey  = UC1_IK_None;
}

// An SDL stick axis as XInput's sThumb (-32768..32767, up positive) over 32768.
static float StickValue( int Raw, bool Flip )
{
    int Value = Flip ? -Raw : Raw;
    if( Value > 32767 )
        Value = 32767;
    return (float)(short)Value * (1.f / 32768.f);
}

void UC1PadRead( SDL_GameController* Controller, FUC1PadInput& Out, unsigned HeldButtons, unsigned HeldAxes )
{
    // The analog buttons: A B X Y are digital on SDL's pads (255 when down), Black and White are the right and left
    // shoulder buttons, the triggers keep their travel (0..32767 to 0..255).
    static const SDL_GameControllerButton Digital[UC1_PAD_BUTTONS] =
    {
        SDL_CONTROLLER_BUTTON_A, SDL_CONTROLLER_BUTTON_B, SDL_CONTROLLER_BUTTON_X, SDL_CONTROLLER_BUTTON_Y,
        SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, SDL_CONTROLLER_BUTTON_LEFTSHOULDER,
        SDL_CONTROLLER_BUTTON_INVALID, SDL_CONTROLLER_BUTTON_INVALID,
        SDL_CONTROLLER_BUTTON_DPAD_UP, SDL_CONTROLLER_BUTTON_DPAD_DOWN, SDL_CONTROLLER_BUTTON_DPAD_LEFT,
        SDL_CONTROLLER_BUTTON_DPAD_RIGHT, SDL_CONTROLLER_BUTTON_START, SDL_CONTROLLER_BUTTON_BACK,
        SDL_CONTROLLER_BUTTON_LEFTSTICK, SDL_CONTROLLER_BUTTON_RIGHTSTICK,
    };
    for( int b = 0; b < UC1_PAD_BUTTONS; b++ )
    {
        if( Digital[b] != SDL_CONTROLLER_BUTTON_INVALID )
        {
            const bool Down = SDL_GameControllerGetButton( Controller, Digital[b] ) || (HeldButtons & (1u << Digital[b]));
            Out.Buttons[b] = Down ? 255 : 0;
        }
        else
        {
            const SDL_GameControllerAxis Axis = b == 6 ? SDL_CONTROLLER_AXIS_TRIGGERLEFT : SDL_CONTROLLER_AXIS_TRIGGERRIGHT;
            int Raw = SDL_GameControllerGetAxis( Controller, Axis );
            if( HeldAxes & (1u << Axis) )
                Raw = 32767;
            if( Raw < 0 )
                Raw = 0;
            Out.Buttons[b] = (unsigned char)( Raw * 255 / 32767 );
        }
    }
    // SDL's stick Y is positive down, XInput's up.
    Out.Left[0]  = StickValue( SDL_GameControllerGetAxis( Controller, SDL_CONTROLLER_AXIS_LEFTX ), false );
    Out.Left[1]  = StickValue( SDL_GameControllerGetAxis( Controller, SDL_CONTROLLER_AXIS_LEFTY ), true );
    Out.Right[0] = StickValue( SDL_GameControllerGetAxis( Controller, SDL_CONTROLLER_AXIS_RIGHTX ), false );
    Out.Right[1] = StickValue( SDL_GameControllerGetAxis( Controller, SDL_CONTROLLER_AXIS_RIGHTY ), true );
}

static float LengthSquared( const float* V )
{
    return V[0] * V[0] + V[1] * V[1];
}

// TU 0x0002e8d0
void UC1PadUpdate( FUC1Pad& Pad, int Port, const FUC1PadInput& In, bool Merge, double AppSeconds,
    double ViewportTime, float DeltaSeconds, FUC1PadSink& Sink )
{
    if( !Pad.Controller )
        return;

    // A pad that can no longer be read sends nothing but the repeat, as a failed XInputGetState.
    if( SDL_GameControllerGetAttached( Pad.Controller ) )
    {
        Pad.Left[0]  = In.Left[0];
        Pad.Left[1]  = In.Left[1];
        Pad.Right[0] = In.Right[0];
        Pad.Right[1] = In.Right[1];

        // Buttons: pressed when the position rises above the threshold, released when it falls to it. A press
        // starts the repeat of its key; any release ends the repeat.
        for( int b = 0; b < UC1_PAD_BUTTONS; b++ )
        {
            const unsigned char Old = Pad.ButtonPosition[b];
            const unsigned char New = In.Buttons[b];
            Pad.ButtonPosition[b] = New;
            if( Old <= UC1_PAD_THRESHOLD && New > UC1_PAD_THRESHOLD )
            {
                if( Merge )
                    Sink.SetGamePadIndex( Port );
                Sink.InputEvent( Port, UC1_IK_Joy1 + b, UC1_IST_Press, 0.f );
                Pad.RepeatKey      = UC1_IK_Joy1 + b;
                Pad.NextRepeatTime = AppSeconds + GUC1PadRepeatDelay;
            }
            else if( Old > UC1_PAD_THRESHOLD && New <= UC1_PAD_THRESHOLD )
            {
                if( Merge )
                    Sink.SetGamePadIndex( Port );
                Sink.InputEvent( Port, UC1_IK_Joy1 + b, UC1_IST_Release, 0.f );
                Pad.RepeatKey = UC1_IK_None;
            }
        }

        // Sticks: every frame, or in merge mode only while a stick of this pad is past the gate (or was last frame),
        // so that the idle pads do not zero the axes of the one in use. Each axis goes to the interactions first and
        // to the bindings when nothing took it.
        if( !Merge
        ||  LengthSquared( Pad.Left ) >= GUC1PadMergeGate || LengthSquared( Pad.PrevLeft ) >= GUC1PadMergeGate
        ||  LengthSquared( Pad.Right ) >= GUC1PadMergeGate || LengthSquared( Pad.PrevRight ) >= GUC1PadMergeGate )
        {
            if( Merge )
                Sink.SetGamePadIndex( Port );
            static const int Keys[4] = { UC1_IK_JoyX, UC1_IK_JoyY, UC1_IK_JoyU, UC1_IK_JoyV };
            const float Values[4] = { Pad.Left[0], Pad.Left[1], Pad.Right[0], Pad.Right[1] };
            for( int a = 0; a < 4; a++ )
                if( !Sink.InputEvent( Port, Keys[a], UC1_IST_Axis, Values[a] ) )
                    Sink.DirectAxis( Port, Keys[a], Values[a], DeltaSeconds );
        }
        Pad.PrevLeft[0]  = Pad.Left[0];
        Pad.PrevLeft[1]  = Pad.Left[1];
        Pad.PrevRight[0] = Pad.Right[0];
        Pad.PrevRight[1] = Pad.Right[1];
    }

    // The held button's repeat, on the viewport's clock.
    if( Pad.RepeatKey != UC1_IK_None && ViewportTime >= Pad.NextRepeatTime )
    {
        if( Merge )
            Sink.SetGamePadIndex( Port );
        Sink.InputEvent( Port, Pad.RepeatKey, UC1_IST_Hold, 0.f );
        Pad.NextRepeatTime = ViewportTime + GUC1PadRepeatRate;
    }
}

// TU 0x00029f00 (the ports no viewport reads)
bool UC1PadUnowned( FUC1Pad& Pad, const FUC1PadInput& In )
{
    if( !Pad.Controller || !SDL_GameControllerGetAttached( Pad.Controller ) )
        return false;
    bool Start = false;
    for( int b = 0; b < UC1_PAD_BUTTONS; b++ )
    {
        const unsigned char Old = Pad.ButtonPosition[b];
        Pad.ButtonPosition[b] = In.Buttons[b];
        if( Old <= UC1_PAD_THRESHOLD && In.Buttons[b] > UC1_PAD_THRESHOLD && b == UC1_PAD_START )
            Start = true;
    }
    return Start;
}

// TU 0x00028ff0
void UC1RumblePlay( FUC1Pad& Pad, const char* Name )
{
    const FUC1RumbleEffect* Effect = &GUC1RumbleUnknown;
    for( int i = 0; i < UC1_RUMBLE_EFFECTS; i++ )
        if( Name && SDL_strcasecmp( GUC1RumbleEffects[i].Name, Name ) == 0 )
        {
            Effect = &GUC1RumbleEffects[i];
            break;
        }
    for( int s = 0; s < 2; s++ )
    {
        Pad.RumbleTime[s]     = Effect->Time[s];
        Pad.RumbleStrength[s] = Effect->Strength[s] > 1.f ? 1.f : Effect->Strength[s];
    }
}

// TU 0x000282d0
void UC1RumbleStop( FUC1Pad& Pad )
{
    Pad.RumbleStrength[0] = Pad.RumbleStrength[1] = 0.f;
}

// TU 0x00029110 (one port)
bool UC1RumbleUpdate( FUC1Pad& Pad, float DeltaSeconds, bool Off )
{
    if( Off )
        Pad.RumbleStrength[0] = Pad.RumbleStrength[1] = 0.f;
    unsigned short Speed[2];
    for( int s = 0; s < 2; s++ )
    {
        Pad.RumbleTime[s] -= DeltaSeconds;
        if( Pad.RumbleTime[s] <= 0.f )
        {
            Pad.RumbleTime[s] = 0.f;
            Pad.RumbleStrength[s] = 0.f;
        }
        Speed[s] = (unsigned short)(int)( Pad.RumbleStrength[s] * 65535.f );
    }
    if( Speed[0] == Pad.MotorSpeed[0] && Speed[1] == Pad.MotorSpeed[1] )
        return false;
    Pad.MotorSpeed[0] = Speed[0];
    Pad.MotorSpeed[1] = Speed[1];
    return true;
}

float UC1Remap( float In, float Scale, float Exponent, float RateMax )
{
    In /= 32768.f;
    const bool Neg = In < 0.f;
    if( Neg )
        In = -In;
    float Out = In * Scale + powf( In, Exponent );
    if( Neg )
        Out = -Out;
    return Out * RateMax / (1.f + Scale);
}

float UC1AxisValue( float Speed, float SpeedBase, float DeadZone )
{
    if( SpeedBase <= 0.f || fabsf( Speed ) <= DeadZone )
        return 0.f;
    return Speed > 0.f ? SpeedBase * (Speed - DeadZone) / (1.f - DeadZone)
                       : -SpeedBase * (-Speed - DeadZone) / (1.f - DeadZone);
}

// The deflection x >= 0 whose share of the fastest turn is Share: (Scale * x + x^Exponent) / (1 + Scale) = Share. A
// share past 1 gives a deflection past the stick's full tilt.
static double RemapInverse( double Share, double Scale, double Exponent )
{
    if( Share <= 0.0 )
        return 0.0;
    if( Exponent <= 0.0 || Scale < 0.0 )
        return Share;
    double Lo = 0.0, Hi = 1.0;
    for( int i = 0; i < 64 && (Scale * Hi + pow( Hi, Exponent )) / (1.0 + Scale) < Share; i++ )
    {
        Lo = Hi;
        Hi *= 2.0;
    }
    for( int i = 0; i < 60; i++ )
    {
        const double X = 0.5 * (Lo + Hi);
        if( (Scale * X + pow( X, Exponent )) / (1.0 + Scale) < Share )
            Lo = X;
        else
            Hi = X;
    }
    return 0.5 * (Lo + Hi);
}

float UC1MouseStickValue( float Rate, float Scale, float Exponent, float RateMax, float SpeedBase, float DeadZone )
{
    if( Rate == 0.f || RateMax <= 0.f || SpeedBase <= 0.f || DeadZone < 0.f || DeadZone >= 1.f )
        return 0.f;
    const double X = RemapInverse( fabs( (double)Rate ) / RateMax, Scale, Exponent );
    if( X <= 0.0 )
        return 0.f;
    // The binding adds SpeedBase * (|v| - DeadZone) / (1 - DeadZone), with no clamp; Remap divides by 32768.
    const float Value = (float)(DeadZone + (1.0 - DeadZone) * X * 32768.0 / SpeedBase);
    return Rate < 0.f ? -Value : Value;
}
