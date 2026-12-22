/*=============================================================================
    SDL2Drv.h: SDL2 viewport and input driver.

    The client owns UC1's four pad ports (SDL2Pads.cpp, from the Title Update XBE's UXboxClient) and the split-screen
    viewports (SDL2Split.cpp): a split-screen player's viewport is a rectangle of the first viewport's window. The
    keyboard and the mouse belong to the first viewport's player (SDL2Viewport.cpp).
=============================================================================*/

#ifndef _INC_SDL2DRV
#define _INC_SDL2DRV

/*----------------------------------------------------------------------------
    API.
----------------------------------------------------------------------------*/

#ifndef SDL2DRV_API
    #define SDL2DRV_API DLL_IMPORT
#endif

/*----------------------------------------------------------------------------
    Dependencies.
----------------------------------------------------------------------------*/

// SDL2DRV_REGISTRATION_ONLY (SDLLaunch's static registration): stand-ins for
// the SDL types, without the SDL headers.
#ifdef SDL2DRV_REGISTRATION_ONLY
    struct SDL_Window;
    typedef void* SDL_GLContext;
    enum { SDL2DRV_MAX_SCANCODES = 512 };
#else
    #include "SDL.h"
    enum { SDL2DRV_MAX_SCANCODES = SDL_NUM_SCANCODES };
#endif

// Unreal includes.
#include "Engine.h"
#include "UnRender.h"

/*-----------------------------------------------------------------------------
    Declarations.
-----------------------------------------------------------------------------*/

// Classes.
class USDL2Viewport;
class USDL2Client;
class FSDL2InputTest;
struct FSDL2Pads;

/*-----------------------------------------------------------------------------
    USDL2Client.
-----------------------------------------------------------------------------*/

//
// SDL2 implementation of the client.
//
class USDL2Client : public UClient, public FNotifyHook
{
    DECLARE_CLASS(USDL2Client,UClient,CLASS_Transient|CLASS_Config,SDL2Drv)

    // Configuration.
    BITFIELD            StartupFullscreen;
    BITFIELD            BorderlessFullscreen; // fullscreen is the display's own mode at its size; off: a mode change to FullscreenViewportX/Y
    BITFIELD            SplitScreenFullDetail; // split-screen players keep the single player's detail (else the Xbox's)
    BITFIELD            UseJoystick;        // game pads on (default) or off; read every tick
    BITFIELD            PadRumble;          // the pads' motors run (the game's own vibration option still applies)
    BITFIELD            PadsStartAtPlayerTwo; // pads take ports 1-3: port 0 is the keyboard's player, a pad's Start joins
    BITFIELD            LogInput;           // an SDL2Input log line for every pad event
    BITFIELD            MouseLook;          // in play the mouse is the first player's right stick (IK_JoyU/IK_JoyV)
    BITFIELD            MouseLinear;        // the mouse's speed is the view's turn rate, at any speed
    FLOAT               MouseDegreesPerCount; // MouseLinear: degrees of turn per mouse count at the default view
    FLOAT               MouseStickCounts;   // without MouseLinear: mouse counts a second that tilt the stick fully
    FLOAT               MouseSmoothing;     // seconds the mouse's rate is averaged over (0: none)
    BITFIELD            MenuPadKeys;        // keys are pad buttons in UC1's menus ([SDL2Drv.MenuPadKeys]) and the order panel

    // Variables.
    UBOOL               InMenuLoop;
    FSDL2Pads*          Pads;               // the four pad ports (SDL2Pads.cpp)
    FSDL2InputTest*     InputTest;          // the input test channel (-INPUTTEST=), NULL without it
    INT                 FullscreenViewport; // the viewport index drawn alone (FULLSCREENVIEWPORT), -1 for the split layout
    INT                 SplitProfGetCount[4]; // SPLIT_PROF_GET answers given per port
    FString             RelaunchProfile[4];   // the profile each port's player had when the level changed (PROF<port>=)
    INT                 WindowSizeX,        // the window's frame, which the split-screen layout divides
                        WindowSizeY;
    DOUBLE              LastKeyboardTime;   // appSeconds of the keyboard's or the mouse's last use
    DOUBLE              LastPadTime;        // appSeconds of the last button press on the first player's pad
    UBOOL               SplitDetail;        // the split-screen detail is in force
    INT                 SavedDetail[5];     // the player's Coronas, Decals, NoDynamicLights, DecoLayers, DetailTextures

    // Constructors.
    USDL2Client();
    void StaticConstructor();

    // FNotifyHook interface.
    void NotifyDestroy( void* Src );

    // UObject interface.
    void Destroy();
    void PostEditChange();
    void ShutdownAfterError();

    // UClient interface.
    void Init( UEngine* InEngine );
    void ShowViewportWindows( DWORD ShowFlags, INT DoShow );
    void EnableViewportWindows( DWORD ShowFlags, INT DoEnable );
    UBOOL Exec( const TCHAR* Cmd, FOutputDevice& Ar=*GLog );
    void Tick();
    void MakeCurrent( UViewport* InViewport );
    UViewport* GetLastCurrent();
    class UViewport* NewViewport( const FName Name );
    void TeardownSR();
    void PlayFeedbackEffect( INT Port, const TCHAR* EffectName );
    void StopFeedbackEffect( INT Port );
    void NotifyLevelLoaded();
    FString GetRelaunchProfile( INT Port );

    // Events (SDL2Viewport.cpp).
    void PumpEvents();
    USDL2Viewport* KeyboardViewport();

    // Pads (SDL2Pads.cpp).
    void InitPads();
    void ExitPads();
    void PadAdded( INT DeviceIndex );
    void PadRemoved( INT InstanceID );
    void PadsOnOff();
    void UpdateViewportPads( USDL2Viewport* Viewport, FLOAT DeltaSeconds );
    void TickPads();
    void TickRumble();
    UBOOL PadConnected( INT Port );
    UViewport* PadOwner( INT Port );
    UBOOL LoggingInput();
    UBOOL PadExec( const TCHAR* Cmd, FOutputDevice& Ar );
    void ShowLostController( UViewport* Viewport );
    void ResetPads();

    // Split screen (SDL2Split.cpp).
    UBOOL SplitExec( const TCHAR* Cmd, FOutputDevice& Ar );
    UBOOL CannotAddSplit( ALevelInfo* Info );
    UViewport* OpenNewViewport( FURL& URL );
    void UpdateSplit();
    void TryJoinSplit( INT Port );
    void ShowSplitMessage( UViewport* Viewport, const TCHAR* Msg );
    void OpenMenuOnViewport( const TCHAR* MenuClass, const TCHAR* Args, UViewport* Viewport );
    void RemoveLeavingViewports();
    void RenderViewports();
    UBOOL MenuBlocksLevel( UViewport* Viewport );
};

/*-----------------------------------------------------------------------------
    USDL2Viewport.
-----------------------------------------------------------------------------*/

//
// An SDL2 viewport.
//
class USDL2Viewport : public UViewport
{
    DECLARE_CLASS(USDL2Viewport,UViewport,CLASS_Transient,SDL2Drv)
    DECLARE_WITHIN(USDL2Client)

    // Variables.
    SDL_Window*         Window;
    SDL_GLContext       GLContext;
    DWORD               BlitFlags;
    DWORD               ViewportButtonFlags;
    UBOOL               SubViewport;        // a split-screen player's rectangle of the first viewport's window
    FLOAT               MouseCounts[2];     // the mouse's relative motion since the last input update (x right, y up)
    FLOAT               MouseRate[2];       // its smoothed rate, counts a second
    FLOAT               MouseStick[2];      // the right stick values the mouse gave last update (0 when idle)

    // SDL2 scancode to EInputKey translation map (static, shared across all viewports).
    static BYTE         KeyMap[SDL2DRV_MAX_SCANCODES];
    static const BYTE   MouseButtonMap[6];
    static void         InitKeyMap();

    // Constructor.
    USDL2Viewport();

    // UObject interface.
    void Destroy();
    void ShutdownAfterError();

    // UPlayer interface.
    void ReadInput( FLOAT DeltaSeconds );

    // UViewport interface.
    UBOOL Lock( BYTE* HitData=NULL, INT* HitSize=0 );
    UBOOL Exec( const TCHAR* Cmd, FOutputDevice& Ar );
    UBOOL ResizeViewport( DWORD BlitFlags, INT NewX=INDEX_NONE, INT NewY=INDEX_NONE, UBOOL bSaveSize=true );
    UBOOL IsFullscreen();
    void Unlock();
    void Repaint( UBOOL Blit );
    void SetModeCursor();
    void UpdateWindowFrame();
    void OpenWindow( PTRINT ParentWindow, UBOOL Temporary, INT NewX, INT NewY, INT OpenX, INT OpenY );
    void CloseWindow();
    void UpdateInput( UBOOL Reset, FLOAT DeltaSeconds );
    void* GetWindow();
    void SetMouseCapture( UBOOL Capture, UBOOL Clip, UBOOL FocusOnly );
    void GetFrameSize( INT& X, INT& Y );

    // USDL2Viewport interface.
    void ToggleFullscreen();
    void EndFullscreen();
#ifndef SDL2DRV_REGISTRATION_ONLY
    void HandleEvent( const SDL_Event& Ev );
#endif
    void UpdateMouseStick( FLOAT DeltaSeconds );
    UBOOL MenuShown();
    BYTE MenuPadKey( BYTE Key );
    USDL2Viewport* GetWindowViewport();

    UBOOL CauseInputEvent( INT iKey, EInputAction Action, FLOAT Delta=0.0 );
    void Paste( const char* Utf8, const TCHAR* From );
    virtual UBOOL TryRenderDevice( const TCHAR* ClassName, INT NewX, INT NewY, UBOOL Fullscreen );
    TCHAR* GetLocalizedKeyName( EInputKey Key );
};

// SDL2Input: the log name of the input lines (LogInput and the input test channel).
extern FName NAME_SDL2Input;
#define SDL2INPUT ((EName)NAME_SDL2Input.GetIndex())

#define AUTO_INITIALIZE_REGISTRANTS_SDL2DRV \
    USDL2Viewport::StaticClass(); \
    USDL2Client::StaticClass();

#endif //_INC_SDL2DRV
/*-----------------------------------------------------------------------------
    The End.
-----------------------------------------------------------------------------*/
