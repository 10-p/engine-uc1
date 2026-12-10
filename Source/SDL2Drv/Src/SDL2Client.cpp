/*=============================================================================
    SDL2Client.cpp: USDL2Client, the SDL2 viewport manager.

    Its tick is UC1's client tick (TU 0x00029f00): the pads (SDL2Pads.cpp), the split-screen viewports that leave and
    the drawing of every viewport (SDL2Split.cpp).
=============================================================================*/

#include "SDL2Drv.h"
#include "SDL2InputTest.h"

#ifdef __EMSCRIPTEN__
// SDL2Viewport.cpp: the page's paste events, typed in PumpEvents.
void SDL2ListenWebPaste();
#endif

/*-----------------------------------------------------------------------------
    Class implementation.
-----------------------------------------------------------------------------*/

IMPLEMENT_CLASS(USDL2Client);

/*-----------------------------------------------------------------------------
    USDL2Client implementation.
-----------------------------------------------------------------------------*/

//
// USDL2Client constructor.
//
USDL2Client::USDL2Client()
{
    guard(USDL2Client::USDL2Client);
    InMenuLoop = 0;
    LastCurrent = NULL;
    Pads = NULL;
    InputTest = NULL;
    FullscreenViewport = -1;
    for( INT i = 0; i < 4; i++ )
        SplitProfGetCount[i] = 0;
    WindowSizeX = WindowSizeY = 0;
    LastKeyboardTime = LastPadTime = 0.0;
    SplitDetail = 0;
    for( INT i = 0; i < ARRAY_COUNT(SavedDetail); i++ )
        SavedDetail[i] = 1;
    unguard;
}

//
// Static init.
//
void USDL2Client::StaticConstructor()
{
    guard(USDL2Client::StaticConstructor);
    new(GetClass(),TEXT("StartupFullscreen"), RF_Public)UBoolProperty(CPP_PROPERTY(StartupFullscreen), TEXT("Display"), CPF_Config );
    // Native desktop fullscreen: borderless at the display's own mode, or exclusive (USDL2Viewport::ResizeViewport).
    new(GetClass(),TEXT("BorderlessFullscreen"), RF_Public)UBoolProperty(CPP_PROPERTY(BorderlessFullscreen), TEXT("Display"), CPF_Config );
    // Split-screen players keep the single player's detail (False: the Xbox's split-screen detail).
    new(GetClass(),TEXT("SplitScreenFullDetail"), RF_Public)UBoolProperty(CPP_PROPERTY(SplitScreenFullDetail), TEXT("Display"), CPF_Config );
    // The pads (SDL2Pads.cpp); read every tick.
    new(GetClass(),TEXT("UseJoystick"),       RF_Public)UBoolProperty(CPP_PROPERTY(UseJoystick),       TEXT("Joystick"), CPF_Config );
    new(GetClass(),TEXT("PadRumble"),         RF_Public)UBoolProperty(CPP_PROPERTY(PadRumble),         TEXT("Joystick"), CPF_Config );
    new(GetClass(),TEXT("PadsStartAtPlayerTwo"),RF_Public)UBoolProperty(CPP_PROPERTY(PadsStartAtPlayerTwo),TEXT("Joystick"), CPF_Config );
    new(GetClass(),TEXT("LogInput"),          RF_Public)UBoolProperty(CPP_PROPERTY(LogInput),          TEXT("Joystick"), CPF_Config );
    // The mouse as the first player's right stick (USDL2Viewport::UpdateMouseStick); read every tick.
    new(GetClass(),TEXT("MouseLook"),         RF_Public)UBoolProperty(CPP_PROPERTY(MouseLook),         TEXT("Mouse"),    CPF_Config );
    new(GetClass(),TEXT("MouseLinear"),       RF_Public)UBoolProperty(CPP_PROPERTY(MouseLinear),       TEXT("Mouse"),    CPF_Config );
    new(GetClass(),TEXT("MouseDegreesPerCount"),RF_Public)UFloatProperty(CPP_PROPERTY(MouseDegreesPerCount),TEXT("Mouse"), CPF_Config );
    new(GetClass(),TEXT("MouseStickCounts"),  RF_Public)UFloatProperty(CPP_PROPERTY(MouseStickCounts), TEXT("Mouse"),    CPF_Config );
    new(GetClass(),TEXT("MouseSmoothing"),    RF_Public)UFloatProperty(CPP_PROPERTY(MouseSmoothing),   TEXT("Mouse"),    CPF_Config );
    // Keyboard keys as pad buttons in the menus ([SDL2Drv.MenuPadKeys]).
    new(GetClass(),TEXT("MenuPadKeys"),       RF_Public)UBoolProperty(CPP_PROPERTY(MenuPadKeys),       TEXT("Mouse"),    CPF_Config );

    // Compiled defaults for the inherited UClient settings. UClient::StaticConstructor (Engine/Src/UnCamMgr.cpp)
    // registers its CPF_Config properties without values, and a retail UT2003.ini has no [SDL2Drv.SDL2Client]
    // section, so without these every one would be zero, and the zeroes are wrong:
    //
    //   TextureLODSet[*] = 0  -> UltraHigh. The ETextureDetail enum lists UltraHigh first, so the zero
    //                            default is the most expensive value, not a safe middle.
    //   Brightness/Contrast/Gamma = 0 -> a black picture.
    //   WindowedViewportX/Y = 0 -> a 0x0 window.
    //   Decals/Coronas/DecoLayers/Projectors/ScreenFlashes = 0 -> silently off.
    //
    // The values are the ones Engine/Config/Default.ini (and its web twin) ships for this section; the ini wins
    // wherever it sets a value.
    CaptureMouse            = 1;
    ScreenFlashes           = 1;
    NoLighting              = 0;
    Decals                  = 1;
    NoDynamicLights         = 0;
    NoFractalAnim           = 0;
    Coronas                 = 1;
    DecoLayers              = 1;
    Projectors              = 1;
    ReportDynamicUploads    = 0;
    StartupFullscreen       = 0;
    BorderlessFullscreen    = 1;
    SplitScreenFullDetail   = 0;
    UseJoystick             = 1;
    PadRumble               = 1;
    PadsStartAtPlayerTwo    = 0;
    LogInput                = 0;
    MouseLook               = 1;
    MouseLinear             = 1;
    MouseDegreesPerCount    = 0.06f;
    MouseStickCounts        = 3000.f;
    MouseSmoothing          = 0.f;
    MenuPadKeys             = 1;

    // The web build does not take its render size from these: USDL2Viewport::ResizeViewport queries the canvas
    // whenever the requested size is 0x0. These are the native window size and the fallback.
    WindowedViewportX       = 1024;
    WindowedViewportY       = 768;
    FullscreenViewportX     = 1280;
    FullscreenViewportY     = 720;
    MenuViewportX           = 640;
    MenuViewportY           = 480;

    Brightness              = 0.8f;
    Contrast                = 0.7f;
    Gamma                   = 0.8f;

    MinDesiredFrameRate     = 35.0f;
    ScaleHUDX               = 0.0f;

    // UltraHigh (== 0) for every LOD set, as the shipped section says.
    for( INT i=0; i<LODSET_MAX; i++ )
        TextureLODSet[i] = 0;

    unguard;
}

//
// Initialize the platform-specific viewport manager subsystem.
//
void USDL2Client::Init( UEngine* InEngine )
{
    guard(USDL2Client::Init);

    // Init base.
    UClient::Init( InEngine );

    // Our log name. RF_Native keeps it out of the purge of unreferenced names.
    NAME_SDL2Input = FName( TEXT("SDL2Input") );
    NAME_SDL2Input.SetFlags( RF_Native );

    // Relative mouse counts exactly as the device sends them (no acceleration, no scaling); an SDL_MOUSE_*
    // environment variable still wins.
    SDL_SetHint( SDL_HINT_MOUSE_RELATIVE_MODE_WARP, "0" );
    SDL_SetHint( SDL_HINT_MOUSE_RELATIVE_SYSTEM_SCALE, "0" );
    SDL_SetHint( SDL_HINT_MOUSE_RELATIVE_SPEED_SCALE, "1.0" );

    // The input test channel's virtual pads are read whether or not the window has the focus.
    FString InputTestFile;
    if( Parse( appCmdLine(), TEXT("INPUTTEST="), InputTestFile ) )
        SDL_SetHint( SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1" );

    if( SDL_InitSubSystem( SDL_INIT_VIDEO ) != 0 )
    {
        const TCHAR *err = appFromAnsi(SDL_GetError());
        appErrorf(TEXT("Couldn't initialize SDL2: %s\n"), err);
    }

    // Enable text input events for console/chat.
    SDL_EventState(SDL_TEXTINPUT, SDL_ENABLE);
#ifdef __EMSCRIPTEN__
    // A paste on the page (Ctrl+V, Shift+Insert, the browser's menu) comes as the page's paste event.
    SDL2ListenWebPaste();
#endif

    // Initialize scancode-to-EInputKey mapping table.
    USDL2Viewport::InitKeyMap();

    // The pads, and the test channel that drives virtual ones.
    InitPads();
    if( InputTestFile.Len() )
        InputTest = new FSDL2InputTest( *InputTestFile );

    // UseJoystick is turned on once for an ini that has not recorded UseJoystickDefaulted: older inis carry
    // `[SDL2Drv.SDL2Client] UseJoystick=False`, which no build read, and honoured as it stands it would turn
    // pads off. From then on the player's own choice stands.
    {
        UBOOL Defaulted = 0;
        GConfig->GetBool( TEXT("SDL2Drv.SDL2Client"), TEXT("UseJoystickDefaulted"), Defaulted );
        if( !Defaulted )
        {
            UseJoystick = 1;
            GConfig->SetBool( TEXT("SDL2Drv.SDL2Client"), TEXT("UseJoystick"), 1 );
            GConfig->SetBool( TEXT("SDL2Drv.SDL2Client"), TEXT("UseJoystickDefaulted"), 1 );
        }
        debugf( NAME_Log, TEXT("SDL2Client: game pads %s (UseJoystick)"), UseJoystick ? TEXT("on") : TEXT("off") );
    }

    // Note configuration.
    PostEditChange();

    // Default res option.
    if( ParseParam(appCmdLine(),TEXT("defaultres")) )
    {
        WindowedViewportX  = FullscreenViewportX  = MenuViewportX   = 640;
        WindowedViewportY  = FullscreenViewportY  = MenuViewportY   = 480;
    }

    debugf( NAME_Init, TEXT("SDL2Client initialized.") );

    unguard;
}

//
// Shut down the platform-specific viewport manager subsystem.
//
void USDL2Client::Destroy()
{
    guard(USDL2Client::Destroy);

    // The viewports first, the split-screen ones before the first, whose window and device they share (a
    // viewport's Destroy takes it out of the list).
    for( INT i = Viewports.Num() - 1; i >= 0; i-- )
        if( i < Viewports.Num() )
        {
            USDL2Viewport* Viewport = (USDL2Viewport*)Viewports(i);
            if( Viewport->SubViewport )
                Viewport->RenDev = NULL;
            Viewport->ConditionalDestroy();
        }

    // Shut down GRenDev.
    Engine->GRenDev->Exit(NULL);

    if( InputTest )
    {
        delete InputTest;
        InputTest = NULL;
    }
    ExitPads();
    SDL_QuitSubSystem( SDL_INIT_VIDEO );

    debugf( NAME_Exit, TEXT("SDL2 client shut down") );
    Super::Destroy();
    unguard;
}

void USDL2Client::TeardownSR()
{
    guard(USDL2Client::TeardownSR);
    // no-op, currently.
    unguard;
}

//
// Failsafe routine to shut down viewport manager subsystem
// after an error has occurred. Not guarded.
//
void USDL2Client::ShutdownAfterError()
{
    debugf( NAME_Exit, TEXT("Executing USDL2Client::ShutdownAfterError") );
    SDL_Quit();

    if (Engine && Engine->Audio)
    {
        Engine->Audio->ConditionalShutdownAfterError();
    }

    for (INT i = Viewports.Num() - 1; i >= 0; i--)
    {
        USDL2Viewport *Viewport = (USDL2Viewport *) Viewports(i);
        Viewport->ConditionalShutdownAfterError();
    }

    Super::ShutdownAfterError();
}

void USDL2Client::NotifyDestroy( void* Src )
{
    guard(USDL2Client::NotifyDestroy);
    unguard;
}

//
// Command line: UC1's client verbs (TU 0x0002a9a5) after the base client's.
//
UBOOL USDL2Client::Exec( const TCHAR* Cmd, FOutputDevice& Ar )
{
    guard(USDL2Client::Exec);
    if( UClient::Exec( Cmd, Ar ) )
        return 1;
    if( PadExec( Cmd, Ar ) )
        return 1;
    if( SplitExec( Cmd, Ar ) )
        return 1;
    return 0;
    unguard;
}

//
// The client's tick (TU 0x00029f00): the input test channel, the pads, the split-screen viewports that leave, and
// the drawing of the viewports.
//
void USDL2Client::Tick()
{
    guard(USDL2Client::Tick);
    if( InputTest )
        InputTest->Tick( this );
    TickPads();
    RemoveLeavingViewports();
    RenderViewports();
    unguard;
}

//
// Create a new viewport.
//
UViewport* USDL2Client::NewViewport( const FName Name )
{
    guard(USDL2Client::NewViewport);
    return new( this, Name )USDL2Viewport();
    unguard;
}

//
// Configuration change.
//
void USDL2Client::PostEditChange()
{
    guard(USDL2Client::PostEditChange);
    Super::PostEditChange();
    unguard;
}

//
// Enable or disable all viewport windows that have ShowFlags set (or all if ShowFlags=0).
//
void USDL2Client::EnableViewportWindows( DWORD ShowFlags, int DoEnable )
{
    guard(USDL2Client::EnableViewportWindows);
    /* no-op for SDL2 */
    unguard;
}

//
// Show or hide all viewport windows that have ShowFlags set (or all if ShowFlags=0).
//
void USDL2Client::ShowViewportWindows( DWORD ShowFlags, int DoShow )
{
    guard(USDL2Client::ShowViewportWindows);
    /* no-op for SDL2 */
    unguard;
}

//
// Make this viewport the current one.
// If Viewport=0, makes no viewport the current one.
//
void USDL2Client::MakeCurrent( UViewport* InViewport )
{
    guard(USDL2Client::MakeCurrent);
    for( INT i=0; i<Viewports.Num(); i++ )
    {
        UViewport* OldViewport = Viewports(i);
        if( OldViewport->Current && OldViewport!=InViewport )
        {
            OldViewport->Current = 0;
            OldViewport->UpdateWindowFrame();
        }
    }
    if( InViewport )
    {
        LastCurrent = InViewport;
        InViewport->Current = 1;
        InViewport->UpdateWindowFrame();
    }
    unguard;
}

// Returns a pointer to the viewport that was last current.
UViewport* USDL2Client::GetLastCurrent()
{
    guard(USDL2Client::GetLastCurrent);
    return LastCurrent;
    unguard;
}

/*-----------------------------------------------------------------------------
    The End.
-----------------------------------------------------------------------------*/
