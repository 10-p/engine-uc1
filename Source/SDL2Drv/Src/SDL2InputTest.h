/*=============================================================================
    SDL2InputTest.h: the input test channel (-INPUTTEST=<file> on the command line).

    A test harness appends command lines to <file>; the client runs them as they arrive, at the start of its tick
    (while a boot screen or a movie is up, at each of its input updates).
    Pad commands drive virtual game controllers made with SDL's virtual joystick API (each takes the first free pad
    port as a real pad does), so everything from SDL's game controller onwards is the real path; every key event,
    axis and rumble change the pads cause is logged (SDL2Input lines). Commands:
      pad [<n>] attach | pad [<n>] detach      <n> = virtual pad 0..3 (default 0)
      pad [<n>] button <sdl button name> <0|1>  a b x y back guide start leftstick rightstick leftshoulder
                                                rightshoulder dpup dpdown dpleft dpright; <name>+<name>...
                                                changes them together, in one input update
      pad [<n>] axis <sdl axis name> <value>    leftx lefty rightx righty: -32768..32767 (y down is +);
                                                lefttrigger righttrigger: 0..32767
      mouse <dx> <dy>                           one relative mouse motion of the window (y down is +)
      key <key name> <0|1>                      a keyboard key of the window (SDL's scancode name, e.g. W, Space)
      exec <console command>                    run on the first viewport
      rumble <port> <effect>                    the pad rumble table's effect on a port
      rumblestop <port>                         stops a port's rumble
      viewports <tag>                           a "SDL2Input: vps <tag> ..." line (count, window, the level's
                                                MaxViewports), then one "SDL2Input: vp <tag> ..." line per viewport
                                                (rectangle, pad, state)
      watch <ticks> <tag>                       one "SDL2Input: watch <tag> <i> ..." line per client tick (view, pawn)
      log <text>                                a marker line
    Every player tick also logs the player's input axes after the input update ("SDL2Input: axes ..."), when any is
    not zero. Without the switch nothing here runs.
=============================================================================*/

#include <stdio.h>

class FSDL2InputTest
{
public:
    FSDL2InputTest( const TCHAR* InPath );
    ~FSDL2InputTest();
    // Runs the commands that have arrived, stopping after one that changes a virtual pad, the mouse or a key so that
    // every change is seen by at least one input update.
    void Tick( USDL2Client* Client );
    // The input axes the player's tick receives.
    void NoteAxes( USDL2Viewport* Viewport, FLOAT DeltaSeconds );

private:
    enum { MAX_VIRTUAL = 4 };
    FILE*           File;
    ANSICHAR        Partial[1024];
    INT             PartialLen;
    SDL_Joystick*   Virtual[MAX_VIRTUAL];
    SDL_JoystickID  VirtualID[MAX_VIRTUAL];
    INT             WatchLeft;
    INT             WatchIndex;
    FString         WatchTag;
    UBOOL           AxesShown[4];
    UBOOL Execute( USDL2Client* Client, const TCHAR* Line );
    void Detach( INT Pad );
};
