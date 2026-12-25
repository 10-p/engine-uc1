/*=============================================================================
    SDL2Viewport.cpp: USDL2Viewport, the SDL2 viewport on every target.
    Adapted from SDLDrv's SDLViewport.cpp (the UE2 interface) and UE1's NSDLViewport.cpp (the SDL2 calls).
=============================================================================*/

#if defined(__EMSCRIPTEN__) && defined(__EMSCRIPTEN_PTHREADS__)
// The worker creates and presents its own WebGL context (ResizeViewport). Included before the engine headers:
// emscripten/html5.h pulls in <time.h>, whose clock() declaration UnFile.h's clock(Timer) macro would mangle.
#include <stdint.h>
#include <emscripten/html5.h>
#include <emscripten/html5_webgl.h>
#endif

#include "SDL2Drv.h"
#include "SDL2InputTest.h"
#include "UC1Pad.h"
#include "UnPaste.h"

// The frame trace's mouse motion of play and the right stick values the mouse gave, per frame (UnFrameTrace.cpp).
ENGINE_API void UfrontFrameTraceMouse( INT DX, INT DY );
ENGINE_API void UfrontFrameTraceMouseStick( FLOAT U, FLOAT V );

#ifdef __EMSCRIPTEN__
#include <pthread.h>

// SDL2Paste.js: the page's paste events go to Callback on Thread with the pasted text (UTF-8, NUL-terminated), cut to
// what MaxChars typed characters can need.
extern "C" void uc1_web_listen_paste( bool (*Callback)( int EventType, void* Text, void* UserData ), pthread_t Thread,
    int MaxChars );

// The UTF-8 text of each paste the page handed over since the last PumpEvents. Only the engine's thread touches it: the
// page's pastes arrive on it through Emscripten's proxying queue, as its key events do.
static TArray<FString> GWebPastes;

static bool WebPasteArrived( int EventType, void* Text, void* UserData )
{
    // The bytes as they are (TCHAR is 8-bit here): Paste decodes them as UTF-8.
    new(GWebPastes) FString( (const TCHAR*)Text );
    return 0;
}

// The page's paste event, whose text the page gives without asking for permission (SDL2Client's Init).
void SDL2ListenWebPaste()
{
    uc1_web_listen_paste( WebPasteArrived, pthread_self(), PASTE_MAX_CHARACTERS );
}
#endif

#if defined(__EMSCRIPTEN__) && defined(__EMSCRIPTEN_PTHREADS__)
#include <math.h>
// The canvas backing store follows the canvas's device-pixel size. SDL2's Emscripten backend reports the CSS size
// (its pixel_ratio is 1 without SDL_WINDOW_ALLOW_HIGHDPI); passing the device size on to SetRes -> ResizeViewport ->
// SDL_SetWindowSize makes SDL size the backing store to it, report it from SDL_GetWindowSize and rescale menu mouse
// coordinates. Both calls are proxied to the main thread. Returns false when the box reads 0x0 (display:none), so
// the caller keeps SDL's own numbers.
static UBOOL ufrontCanvasDevicePixelSize( INT& OutW, INT& OutH )
{
    double CssW = 0.0, CssH = 0.0;
    if( emscripten_get_element_css_size( "#canvas", &CssW, &CssH ) != EMSCRIPTEN_RESULT_SUCCESS )
        return 0;
    const double Dpr = emscripten_get_device_pixel_ratio();
    // lround, not floor: a 1000.8 css box at 1.25 is 1251 device pixels.
    const INT W = (INT)lround( CssW * Dpr ), H = (INT)lround( CssH * Dpr );
    if( W <= 0 || H <= 0 )
        return 0;
    OutW = W; OutH = H;
    return 1;
}
#endif

#if !defined(__EMSCRIPTEN__) && !defined(__ANDROID__)
// The size borderless fullscreen gives the window: the desktop mode of its display (the first display before the
// window exists). X and Y stay as they are when SDL cannot tell.
static void BorderlessSize( SDL_Window* Window, INT& X, INT& Y )
{
    SDL_DisplayMode Desktop;
    if( SDL_GetDesktopDisplayMode( Window ? SDL_GetWindowDisplayIndex( Window ) : 0, &Desktop ) == 0 )
    {
        X = Desktop.w;
        Y = Desktop.h;
    }
}
#endif

#if defined(__ANDROID__)
// Android touch overlay glue. The Java on-screen overlay runs on the UI
// thread and cannot touch the engine directly; it writes intent through the JNI
// functions below and USDL2Viewport::UpdateInput (engine thread) drains it once
// per tick.
#include <jni.h>
#include <atomic>
#include <mutex>
#include <vector>
#endif

/*-----------------------------------------------------------------------------
    Class implementation.
-----------------------------------------------------------------------------*/

IMPLEMENT_CLASS(USDL2Viewport);

/*-----------------------------------------------------------------------------
    Static data.
-----------------------------------------------------------------------------*/

//
// SDL2 scancode to EInputKey translation map.
//
BYTE USDL2Viewport::KeyMap[SDL2DRV_MAX_SCANCODES];

//
// SDL_BUTTON_ -> EInputKey translation map.
// UE2 supports IK_Mouse4/IK_Mouse5 (unlike UE1 which maps to IK_None).
//
const BYTE USDL2Viewport::MouseButtonMap[6] =
{
    /* invalid           */ IK_None,
    /* SDL_BUTTON_LEFT   */ IK_LeftMouse,
    /* SDL_BUTTON_MIDDLE */ IK_MiddleMouse,
    /* SDL_BUTTON_RIGHT  */ IK_RightMouse,
    /* SDL_BUTTON_X1     */ IK_Unknown05,	// UT2003's key table names slots 5 and 6, UT2004's IK_Mouse4/IK_Mouse5, Unknown
    /* SDL_BUTTON_X2     */ IK_Unknown06
};

// The Enter of Alt+Enter is held: it toggled the full screen, so its auto-repeat and its release go nowhere (the
// menus and the console act on Enter).
static UBOOL GToggleEnterHeld = 0;

#if defined(__ANDROID__)
/*-----------------------------------------------------------------------------
    Android touch input glue.

    The on-screen touch overlay (a Java View above the SDL surface, see
    Android/app/src/main/java/com/uc1/android/GameActivity.java) drives gameplay input in landscape: a left-half
    virtual move stick, a right-half drag-look, and FIRE/ALTFIRE/JUMP/CROUCH/
    NEXTWEAPON/MENU buttons. The overlay disables itself while a menu is up (keyed
    on the engine's own bShowWindowsMouse, published below) so menu touches fall
    through to SDL's touch->mouse synthesis (tap-to-click).

    The overlay runs on the Android UI thread, so it cannot call CauseInputEvent
    directly. Instead it writes intent into the shared state here via JNI; the
    engine-thread consumer in UpdateInput drains it once per tick into the exact
    same CauseInputEvent calls a mouse/gamepad would produce. All targets map to
    keys UT2003's DefUser.ini already binds, so no ini editing is needed:
      move stick    -> IK_JoyX / IK_JoyY   (Axis aStrafe / Axis aBaseY Invert=-1)
      drag-look     -> IK_MouseX / IK_MouseY (aMouseX/aMouseY, like the real mouse)
      FIRE/ALTFIRE  -> IK_LeftMouse / IK_RightMouse
      JUMP/CROUCH   -> IK_Space / IK_C
      NEXTWEAPON    -> IK_MouseWheelDown (momentary press+release)
      MENU          -> IK_Escape

    Gyro aiming (GyroAim.java, the launcher's switch and sensitivities) sends the view's turn in degrees; in play
    UpdateInput makes it the player's turn and look-up axes in rotation units, apart from the mouse's sensitivity,
    smoothing and inversion, slowed by the zoom as the mouse is; while a menu is up, or over a load, it drops it.
-----------------------------------------------------------------------------*/

// Semantic button ids -- keep in sync with GameActivity.TouchOverlayView.
enum EAndroidTouchButton
{
    ATB_Fire       = 0,
    ATB_AltFire    = 1,
    ATB_Jump       = 2,
    ATB_Crouch     = 3,
    ATB_NextWeapon = 4,
    ATB_Menu       = 5,
};

// Published each tick from bShowWindowsMouse so the Java overlay knows menu vs
// gameplay. Engine thread writes, UI thread reads.
static volatile bool                   GAndroidMenuVisible = false;

// Left virtual stick: held-absolute value in [-1,1]. Single writer (UI), single
// reader (engine); last-writer-wins is exactly the held-stick semantics we want.
static std::atomic<float>              GAndroidMoveX( 0.f );
static std::atomic<float>              GAndroidMoveY( 0.f );

// Right drag-look: raw pixel delta accumulated by the UI thread, consumed+reset
// each tick by the engine thread (same summing the mouse does across a frame).
static std::atomic<float>              GAndroidLookX( 0.f );
static std::atomic<float>              GAndroidLookY( 0.f );
static float                           GAndroidLastMoveX = 0.f;
static float                           GAndroidLastMoveY = 0.f;

// Look sensitivity: raw finger pixels are fed as mouse-axis deltas, then scaled by
// the player's own mouse sensitivity binding. 1.0 == "a screen pixel is a mouse count".
static const float                     GAndroidLookScale = 1.0f;

// Gyro aiming's turn in view degrees, to the right and up: the UI thread adds, the engine thread takes and clears it
// each tick.
static std::atomic<float>              GAndroidGyroYaw( 0.f );
static std::atomic<float>              GAndroidGyroPitch( 0.f );

// Pending button edges. A queue (not a level) so a tap that presses AND releases
// between two engine ticks still fires. Low volume; a plain mutex is ample.
struct FAndroidButtonEdge { INT Key; BYTE Action; };
static std::mutex                      GAndroidBtnMutex;
static std::vector<FAndroidButtonEdge> GAndroidBtnQueue;

static void AndroidQueueButton( INT Key, EInputAction Action )
{
    std::lock_guard<std::mutex> Lock( GAndroidBtnMutex );
    FAndroidButtonEdge E; E.Key = Key; E.Action = (BYTE)Action;
    GAndroidBtnQueue.push_back( E );
}

// Atomic float add (no std::atomic<float> arithmetic before C++20) for the
// accumulate-from-UI-thread look channel.
static inline void AndroidAtomicAddF( std::atomic<float>& A, float V )
{
    float Old = A.load( std::memory_order_relaxed );
    while( !A.compare_exchange_weak( Old, Old + V, std::memory_order_relaxed ) ) {}
}

// The gyro's degrees waiting for the player's tick and the fractions of a rotation unit not applied yet (yaw, pitch),
// and with -UFRONTLOG its totals in play and the zoom of its last turn.
static FLOAT                           GAndroidGyroPending[2] = { 0.f, 0.f };
static FLOAT                           GAndroidGyroCarry[2] = { 0.f, 0.f };
static DOUBLE                          GAndroidGyroDegrees[2] = { 0.0, 0.0 };
static INT                             GAndroidGyroUnits[2] = { 0, 0 };
static FLOAT                           GAndroidGyroZoom = 1.f;
static DOUBLE                          GAndroidGyroLastTime = 0.0;
static UBOOL                           GAndroidGyroUnlogged = 0;
// The last update's time: the turn sent while the game did not tick for half a second (a load) is not aim.
static DOUBLE                          GAndroidGyroTickTime = 0.0;

// Degrees as whole rotation units (65536 a turn, toward zero), the fraction carried to the next tick.
static INT AndroidGyroUnits( FLOAT Degrees, FLOAT& Carry )
{
    const FLOAT Units = Degrees * ( 65536.f / 360.f ) + Carry;
    const INT Whole = (INT)Units;
    Carry = Units - (FLOAT)Whole;
    return Whole;
}

// The axis value that turns exactly Units when the script turns UnitsPerAxis times the axis, cut to whole units: half
// a unit past it, so the cut lands on it.
static FLOAT AndroidGyroAxis( INT Units, FLOAT UnitsPerAxis )
{
    if( Units == 0 )
        return 0.f;
    return ( (FLOAT)Units + ( Units > 0 ? 0.5f : -0.5f ) ) / UnitsPerAxis;
}

// With -UFRONTLOG, the totals applied in play once the gyro has rested for a quarter of a second: the degrees before
// the zoom, the units after it.
static void AndroidGyroNote( FLOAT YawDegrees, FLOAT PitchDegrees, INT YawUnits, INT PitchUnits, FLOAT Zoom )
{
    const DOUBLE Now = appSeconds();
    if( YawDegrees != 0.f || PitchDegrees != 0.f )
    {
        GAndroidGyroDegrees[0] += YawDegrees;
        GAndroidGyroDegrees[1] += PitchDegrees;
        GAndroidGyroUnits[0] += YawUnits;
        GAndroidGyroUnits[1] += PitchUnits;
        GAndroidGyroZoom = Zoom;
        GAndroidGyroLastTime = Now;
        GAndroidGyroUnlogged = 1;
    }
    else if( GAndroidGyroUnlogged && Now - GAndroidGyroLastTime >= 0.25 )
    {
        GAndroidGyroUnlogged = 0;
        if( GUfrontLog )
            debugf( NAME_Log, TEXT("Gyro: %.3f degrees right and %.3f up in play in all, %i yaw and %i pitch units (zoom %.4f)"),
                GAndroidGyroDegrees[0], GAndroidGyroDegrees[1], GAndroidGyroUnits[0], GAndroidGyroUnits[1], GAndroidGyroZoom );
    }
}

extern "C" {

JNIEXPORT jboolean JNICALL
Java_com_uc1_android_GameActivity_nativeIsMenuVisible( JNIEnv*, jclass )
{
    return GAndroidMenuVisible ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT void JNICALL
Java_com_uc1_android_GameActivity_nativeTouchAxis( JNIEnv*, jclass, jint Axis, jfloat Value )
{
    // Axis 0 = strafe (X), 1 = forward (Y); Value in [-1,1].
    if( Axis == 0 )
        GAndroidMoveX.store( Value, std::memory_order_relaxed );
    else if( Axis == 1 )
        GAndroidMoveY.store( Value, std::memory_order_relaxed );
}

JNIEXPORT void JNICALL
Java_com_uc1_android_GameActivity_nativeTouchLook( JNIEnv*, jclass, jfloat DX, jfloat DY )
{
    AndroidAtomicAddF( GAndroidLookX, DX );
    AndroidAtomicAddF( GAndroidLookY, DY );
}

JNIEXPORT void JNICALL
Java_com_uc1_android_GameActivity_nativeGyroLook( JNIEnv*, jclass, jfloat YawDegrees, jfloat PitchDegrees )
{
    AndroidAtomicAddF( GAndroidGyroYaw, YawDegrees );
    AndroidAtomicAddF( GAndroidGyroPitch, PitchDegrees );
}

JNIEXPORT void JNICALL
Java_com_uc1_android_GameActivity_nativeTouchButton( JNIEnv*, jclass, jint Button, jboolean Down )
{
    INT Key = IK_None;
    switch( Button )
    {
    case ATB_Fire:       Key = IK_LeftMouse;      break;
    case ATB_AltFire:    Key = IK_RightMouse;     break;
    case ATB_Jump:       Key = IK_Space;          break;
    case ATB_Crouch:     Key = IK_C;              break;
    case ATB_NextWeapon: Key = IK_MouseWheelDown; break;
    case ATB_Menu:       Key = IK_Escape;         break;
    default: return;
    }

    // Mouse wheel is momentary: emit a single press+release on the down edge.
    if( Key == IK_MouseWheelDown )
    {
        if( Down )
        {
            AndroidQueueButton( Key, IST_Press );
            AndroidQueueButton( Key, IST_Release );
        }
        return;
    }

    AndroidQueueButton( Key, Down ? IST_Press : IST_Release );
}

} // extern "C"

#endif // __ANDROID__

/*-----------------------------------------------------------------------------
    Key map initialization.
    Uses SDL2 scancodes (physical key positions) for layout-independent mapping.
    Adapted from NSDLViewport.cpp InitKeyMap, using UE2 EInputKey values.
-----------------------------------------------------------------------------*/

void USDL2Viewport::InitKeyMap()
{
    #define INIT_KEY_RANGE( AStart, AEnd, BStart, BEnd ) \
        for( DWORD Key = AStart; Key <= AEnd; ++Key ) KeyMap[Key] = BStart + ( Key - AStart )

    appMemset( KeyMap, 0, sizeof( KeyMap ) );

    // Modifiers -- UE2 has distinct IK_LShift/IK_RShift/IK_LControl/IK_RControl.
    KeyMap[SDL_SCANCODE_LSHIFT] = IK_LShift;
    KeyMap[SDL_SCANCODE_RSHIFT] = IK_RShift;
    KeyMap[SDL_SCANCODE_LCTRL]  = IK_LControl;
    KeyMap[SDL_SCANCODE_RCTRL]  = IK_RControl;
    KeyMap[SDL_SCANCODE_LALT]   = IK_Alt;
    KeyMap[SDL_SCANCODE_RALT]   = IK_Alt;

    // TTY / Navigation keys.
    KeyMap[SDL_SCANCODE_ESCAPE]    = IK_Escape;
    KeyMap[SDL_SCANCODE_RETURN]    = IK_Enter;
    KeyMap[SDL_SCANCODE_TAB]       = IK_Tab;
    KeyMap[SDL_SCANCODE_BACKSPACE] = IK_Backspace;
    KeyMap[SDL_SCANCODE_SPACE]     = IK_Space;
    KeyMap[SDL_SCANCODE_GRAVE]     = IK_Tilde;  // Console toggle key (backtick/tilde).

    // Arrow keys.
    KeyMap[SDL_SCANCODE_LEFT]  = IK_Left;
    KeyMap[SDL_SCANCODE_RIGHT] = IK_Right;
    KeyMap[SDL_SCANCODE_UP]    = IK_Up;
    KeyMap[SDL_SCANCODE_DOWN]  = IK_Down;

    // Navigation cluster.
    KeyMap[SDL_SCANCODE_HOME]     = IK_Home;
    KeyMap[SDL_SCANCODE_END]      = IK_End;
    KeyMap[SDL_SCANCODE_PAGEUP]   = IK_PageUp;
    KeyMap[SDL_SCANCODE_PAGEDOWN] = IK_PageDown;
    KeyMap[SDL_SCANCODE_INSERT]   = IK_Insert;
    KeyMap[SDL_SCANCODE_DELETE]   = IK_Delete;

    // Letters A-Z (range macro).
    INIT_KEY_RANGE( SDL_SCANCODE_A, SDL_SCANCODE_Z, IK_A, IK_Z );

    // Numbers 1-9 (range macro) and 0 (special case).
    INIT_KEY_RANGE( SDL_SCANCODE_1, SDL_SCANCODE_9, IK_1, IK_9 );
    KeyMap[SDL_SCANCODE_0] = IK_0;

    // Function keys F1-F12 (range macro).
    INIT_KEY_RANGE( SDL_SCANCODE_F1, SDL_SCANCODE_F12, IK_F1, IK_F12 );

    // Punctuation.
    KeyMap[SDL_SCANCODE_SEMICOLON]    = IK_Semicolon;
    KeyMap[SDL_SCANCODE_EQUALS]       = IK_Equals;
    KeyMap[SDL_SCANCODE_COMMA]        = IK_Comma;
    KeyMap[SDL_SCANCODE_MINUS]        = IK_Minus;
    KeyMap[SDL_SCANCODE_PERIOD]       = IK_Period;
    KeyMap[SDL_SCANCODE_SLASH]        = IK_Slash;
    KeyMap[SDL_SCANCODE_BACKSLASH]    = IK_Backslash;
    KeyMap[SDL_SCANCODE_LEFTBRACKET]  = IK_LeftBracket;
    KeyMap[SDL_SCANCODE_RIGHTBRACKET] = IK_RightBracket;
    KeyMap[SDL_SCANCODE_APOSTROPHE]   = IK_SingleQuote;

    // Numpad 1-9 (range macro), 0 and extras.
    INIT_KEY_RANGE( SDL_SCANCODE_KP_1, SDL_SCANCODE_KP_9, IK_NumPad1, IK_NumPad9 );
    KeyMap[SDL_SCANCODE_KP_0]        = IK_NumPad0;
    KeyMap[SDL_SCANCODE_KP_PERIOD]   = IK_NumPadPeriod;
    KeyMap[SDL_SCANCODE_KP_ENTER]    = IK_Enter;
    KeyMap[SDL_SCANCODE_KP_MULTIPLY] = IK_GreyStar;
    KeyMap[SDL_SCANCODE_KP_PLUS]     = IK_GreyPlus;
    KeyMap[SDL_SCANCODE_KP_MINUS]    = IK_GreyMinus;
    KeyMap[SDL_SCANCODE_KP_DIVIDE]   = IK_GreySlash;

    // Lock keys and misc.
    KeyMap[SDL_SCANCODE_CAPSLOCK]     = IK_CapsLock;
    KeyMap[SDL_SCANCODE_NUMLOCKCLEAR] = IK_NumLock;
    KeyMap[SDL_SCANCODE_SCROLLLOCK]   = IK_ScrollLock;
    KeyMap[SDL_SCANCODE_PAUSE]        = IK_Pause;
    KeyMap[SDL_SCANCODE_PRINTSCREEN]  = IK_PrintScrn;

    #undef INIT_KEY_RANGE
}

/*-----------------------------------------------------------------------------
    USDL2Viewport Init/Exit.
-----------------------------------------------------------------------------*/

//
// Constructor.
//
USDL2Viewport::USDL2Viewport()
:   UViewport()
{
    guard(USDL2Viewport::USDL2Viewport);
    Window              = NULL;
    GLContext           = NULL;
    BlitFlags           = 0;
    ViewportButtonFlags = 0;
    SubViewport         = 0;
    MouseCounts[0] = MouseCounts[1] = 0.f;
    MouseRate[0]   = MouseRate[1]   = 0.f;
    MouseStick[0]  = MouseStick[1]  = 0.f;
    unguard;
}

//
// Destroy.
//
void USDL2Viewport::Destroy()
{
    guard(USDL2Viewport::Destroy);
    CloseWindow();
    Super::Destroy();
    unguard;
}

//
// Error shutdown.
//
void USDL2Viewport::ShutdownAfterError()
{
    guard(USDL2Viewport::ShutdownAfterError);
    // The client's SDL_Quit closes the window and releases the mouse; no renderer or script call runs here.
    Super::ShutdownAfterError();
    unguard;
}

/*-----------------------------------------------------------------------------
    Locking.
-----------------------------------------------------------------------------*/

UBOOL USDL2Viewport::Lock( BYTE* HitData, INT* HitSize )
{
    guard(USDL2Viewport::Lock);
    return UViewport::Lock(HitData, HitSize);
    unguard;
}

void USDL2Viewport::Unlock()
{
    guard(USDL2Viewport::Unlock);
    UViewport::Unlock();
    unguard;
}

/*-----------------------------------------------------------------------------
    Command line.
-----------------------------------------------------------------------------*/

UBOOL USDL2Viewport::Exec( const TCHAR* Cmd, FOutputDevice& Ar )
{
    guard(USDL2Viewport::Exec);
    if( UViewport::Exec( Cmd, Ar ) )
    {
        return 1;
    }
    else if( SubViewport && (ParseCommand(&Cmd,TEXT("SETRES")) || ParseCommand(&Cmd,TEXT("TOGGLEFULLSCREEN"))
        || ParseCommand(&Cmd,TEXT("ENDFULLSCREEN"))) )
    {
        // The window is the first viewport's.
        return 1;
    }
    else if( ParseCommand(&Cmd,TEXT("ENDFULLSCREEN")) )
    {
        if( BlitFlags & BLIT_Fullscreen )
            EndFullscreen();
        return 1;
    }
    else if( ParseCommand(&Cmd,TEXT("TOGGLEFULLSCREEN")) )
    {
        ToggleFullscreen();
        return 1;
    }
    else if( ParseCommand(&Cmd,TEXT("GETCURRENTRES")) )
    {
        Ar.Logf( TEXT("%ix%i"), SizeX, SizeY );
        return 1;
    }
    else if( ParseCommand(&Cmd,TEXT("GETCURRENTCOLORDEPTH")) )
    {
        Ar.Logf( TEXT("%i"), (ColorBytes?ColorBytes:2)*8 );
        return 1;
    }
    else if( ParseCommand(&Cmd,TEXT("GETCOLORDEPTHS")) )
    {
        Ar.Log( TEXT("32") );
        return 1;
    }
    else if( ParseCommand(&Cmd,TEXT("GETCURRENTRENDERDEVICE")) )
    {
        Ar.Log( RenDev ? RenDev->GetClass()->GetPathName() : TEXT("") );
        return 1;
    }
    else if( ParseCommand(&Cmd,TEXT("SUPPORTEDRESOLUTION")) )
    {
        INT     Width = 0,
                Height = 0,
                BitDepth = 0;
        UBOOL   Supported = 0;

        if(Parse(Cmd,TEXT("WIDTH="),Width) && Parse(Cmd,TEXT("HEIGHT="),Height) && Parse(Cmd,TEXT("BITDEPTH="),BitDepth))
        {
            // SDL2: window manager handles mode validation.
            Supported = 1;
        }

        Ar.Logf(TEXT("%u"),Supported);

        return 1;
    }

    else if( ParseCommand(&Cmd,TEXT("SETRES")) )
    {
        INT X=appAtoi(Cmd);
        const TCHAR* CmdTemp = appStrchr(Cmd,'x') ? appStrchr(Cmd,'x')+1 : appStrchr(Cmd,'X') ? appStrchr(Cmd,'X')+1 : TEXT("");
        INT Y=appAtoi(CmdTemp);
        Cmd = CmdTemp;
        CmdTemp = appStrchr(Cmd,'x') ? appStrchr(Cmd,'x')+1 : appStrchr(Cmd,'X') ? appStrchr(Cmd,'X')+1 : TEXT("");
        INT BPP=appAtoi(CmdTemp);
        Cmd = CmdTemp;
        UBOOL   Fullscreen = IsFullscreen() || FullscreenOnly;
        if(appStrchr(Cmd,'w') || appStrchr(Cmd,'W'))
            Fullscreen = 0;
        else if(appStrchr(Cmd,'f') || appStrchr(Cmd,'F'))
            Fullscreen = 1;
        if( X && Y )
        {
            INT ColorBytes = 0;
            switch( BPP )
            {
            case 16:
                ColorBytes = 2;
                break;
            case 24:
            case 32:
                ColorBytes = 4;
                break;
            }
            UBOOL Borderless = 0;
            INT DeviceX = X, DeviceY = Y;
#if !defined(__EMSCRIPTEN__) && !defined(__ANDROID__)
            USDL2Client* C = GetOuterUSDL2Client();
            Borderless = Fullscreen && C->BorderlessFullscreen;
            if( Borderless )
                BorderlessSize( Window, DeviceX, DeviceY );
            else if( IsFullscreen() && C->BorderlessFullscreen && X == SizeX && Y == SizeY )
            {
                // Leaving borderless fullscreen at its own size (the Display page's Full Screen box) gives the
                // window back its size, as Alt+Enter does.
                DeviceX = X = C->WindowedViewportX;
                DeviceY = Y = C->WindowedViewportY;
            }
#endif
            // Borderless fullscreen keeps the display's size, and the GUI gets that size.
            if( Borderless && IsFullscreen() )
                debugf( NAME_Log, TEXT("SETRES %ix%i not applied: borderless fullscreen stays at %ix%i"), X, Y, SizeX, SizeY );
            else if( !RenDev->SetRes( this, DeviceX, DeviceY, Fullscreen || FullscreenOnly, ColorBytes ) )
                EndFullscreen();

        }
        return 1;
    }

    else if( ParseCommand(&Cmd,TEXT("SETMOUSE")) )
    {
        const TCHAR* CmdTemp = Cmd;
        INT X, Y;

        X = appAtoi(CmdTemp);

        while( appIsDigit( *CmdTemp) )
            CmdTemp++;

        while( appIsSpace( *CmdTemp) )
            CmdTemp++;

        Y = appAtoi(CmdTemp);

        // X, Y are on the menus' canvas: the viewport's 2D rectangle (UIFit) inside its rectangle of the window.
        INT FitX, FitY, FitW, FitH;
        ufrontUiFitRect( this, FitX, FitY, FitW, FitH );
        WindowsMouseX = X;
        WindowsMouseY = Y;
        if( Window )
            SDL_WarpMouseInWindow(Window, OriginX + FitX + X, OriginY + FitY + Y);
        return 1;
    }

    else return 0;
    unguard;
}

/*-----------------------------------------------------------------------------
    Window management.
-----------------------------------------------------------------------------*/

//
// Open this viewport's window.
//
void USDL2Viewport::OpenWindow( PTRINT InParentWindow, UBOOL IsTemporary, INT NewX, INT NewY, INT OpenX, INT OpenY )
{
    guard(USDL2Viewport::OpenWindow);

    check(Actor);
    UBOOL DoRepaint=0, DoSetActive=0;
    USDL2Client* C = GetOuterUSDL2Client();

    // A split-screen viewport (ParentWindow 1, TU 0x0002ede0) draws into the first viewport's window with its
    // render device: nothing to create.
    if( SubViewport )
    {
        bWindowsMouseAvailable = GetWindowViewport()->bWindowsMouseAvailable;
        return;
    }

#if !defined(__EMSCRIPTEN__)
    // Not on the web: Align rounds up, and a backing store 1 px wider than the canvas box is a fractional
    // rescale in the browser (blur). PixoDrv, the only even-width consumer, is not in the web build.
    if( NewX!=INDEX_NONE )
        NewX = Align( NewX, 2 );
#endif

    // Create frame buffer.
    if( IsTemporary )
    {
        BlitFlags     = BLIT_Temporary;
        ColorBytes    = 2;
        SizeX         = NewX;
        SizeY         = NewY;
        ScreenPointer = (BYTE*)appMalloc( 2 * NewX * NewY, TEXT("TemporaryViewportData") );
    }

    // Create rendering device.
    if( !RenDev && !GIsEditor && ParseParam(appCmdLine(),TEXT("windowed")) )
        TryRenderDevice( TEXT("ini:Engine.Engine.RenderDevice"), NewX, NewY, 0 );
    if( !RenDev )
        TryRenderDevice( TEXT("ini:Engine.Engine.RenderDevice"), NewX, NewY, GIsEditor ? 0 : C->StartupFullscreen );

    // A render device that gets no window or GL context ends the game with its name rather than running without one.
    if( !RenDev )
        appErrorf( TEXT("Render device %s could not start: no window or GL context for it"),
            GConfig->GetStr( TEXT("Engine.Engine"), TEXT("RenderDevice"), TEXT("System") ) );
    RenDev->UpdateGamma( this );
    UpdateWindowFrame();

    unguard;
}

//
// Close a viewport window.
//
void USDL2Viewport::CloseWindow()
{
    guard(USDL2Viewport::CloseWindow);
    if( GLContext )
    {
        SDL_GL_DeleteContext( GLContext );
        GLContext = NULL;
    }
    if( Window )
    {
        SDL_DestroyWindow( Window );
        Window = NULL;
    }
    unguard;
}

/*-----------------------------------------------------------------------------
    USDL2Viewport operations.
-----------------------------------------------------------------------------*/

//
// Repaint the viewport.
//
void USDL2Viewport::Repaint( UBOOL Blit )
{
    guard(USDL2Viewport::Repaint);
    GetOuterUSDL2Client()->Engine->Draw( this, Blit );
    unguard;
}

//
// Return whether fullscreen.
//
UBOOL USDL2Viewport::IsFullscreen()
{
    guard(USDL2Viewport::IsFullscreen);
    return (BlitFlags & BLIT_Fullscreen) ? 1 : 0;
    unguard;
}

//
// Set the mouse cursor.
//
void USDL2Viewport::SetModeCursor()
{
    guard(USDL2Viewport::SetModeCursor);
    /* no-op stub */
    unguard;
}

//
// Update window title bar.
//
void USDL2Viewport::UpdateWindowFrame()
{
    guard(USDL2Viewport::UpdateWindowFrame);

    if( !Window || (BlitFlags&BLIT_Fullscreen) || (BlitFlags&BLIT_Temporary) || !Actor)
        return;

    SDL_SetWindowTitle( Window, "Unreal Championship" );

    unguard;
}

//
// Return the viewport's window.
//
void* USDL2Viewport::GetWindow()
{
    guard(USDL2Viewport::GetWindow);
    return SubViewport ? (void*)GetWindowViewport()->Window : (void*)Window;
    unguard;
}

//
// The window's size: the frame the split-screen viewports are rectangles of.
//
void USDL2Viewport::GetFrameSize( INT& X, INT& Y )
{
    USDL2Client* Client = GetOuterUSDL2Client();
    if( Client->WindowSizeX > 0 && Client->WindowSizeY > 0 )
    {
        X = Client->WindowSizeX;
        Y = Client->WindowSizeY;
    }
    else
        UViewport::GetFrameSize( X, Y );
}

/*-----------------------------------------------------------------------------
    Viewport modes.
-----------------------------------------------------------------------------*/

//
// Try switching to a new rendering device.
//
UBOOL USDL2Viewport::TryRenderDevice( const TCHAR* ClassName, INT NewX, INT NewY, UBOOL Fullscreen )
{
    guard(USDL2Viewport::TryRenderDevice);

    UClass* RenderClass = UObject::StaticLoadClass( URenderDevice::StaticClass(), NULL, ClassName, NULL, 0, NULL );

    // Shut down a rendering device of another class; one of the same class only changes its mode (SetRes).
    guard(ShutdownOldRenDev);
    if( RenDev && RenDev != GetOuterUSDL2Client()->Engine->GRenDev && RenDev->GetClass() != RenderClass )
    {
        RenDev->Exit(this);
        delete RenDev;
        RenDev = NULL;
    }
    unguard;

    // Use appropriate defaults.
    USDL2Client* C = GetOuterUSDL2Client();
    if( NewX==INDEX_NONE )
        NewX = (Fullscreen || FullscreenOnly) ? C->FullscreenViewportX : C->WindowedViewportX;
    if( NewY==INDEX_NONE )
        NewY = (Fullscreen || FullscreenOnly) ? C->FullscreenViewportY : C->WindowedViewportY;
#if !defined(__EMSCRIPTEN__) && !defined(__ANDROID__)
    // A borderless fullscreen device is made at the size the window will have.
    if( Fullscreen && C->BorderlessFullscreen )
        BorderlessSize( Window, NewX, NewY );
#endif

    if( RenderClass )
    {
        if( RenderClass == GetOuterUSDL2Client()->Engine->GRenDev->GetClass() )
        {
            RenDev = GetOuterUSDL2Client()->Engine->GRenDev;
        }
        else if( !RenDev || RenDev->GetClass() != RenderClass )
        {
            RenDev = ConstructObject<URenderDevice>( RenderClass, this );
            RenDev->Init();
        }

        if( RenDev->SetRes( this, NewX, NewY, Fullscreen | FullscreenOnly, ColorBytes ) )
        {
            if( GIsRunning )
                Actor->GetLevel()->DetailChange( RenDev->HighDetailActors );
        }
        else
        {
            debugf( NAME_Log, LocalizeError(TEXT("Failed3D"),TEXT("SDL2Drv")) );
            if( RenDev != GetOuterUSDL2Client()->Engine->GRenDev )
                delete RenDev;
            RenDev = NULL;
        }
    }

    if( !GIsEditor )
    {
        if ( Input )
            Input->ResetInput();
    }

    return RenDev != NULL;
    unguard;
}

//
// If in fullscreen mode, end it and return to windowed.
//
void USDL2Viewport::EndFullscreen()
{
    guard(USDL2Viewport::EndFullscreen);
    USDL2Client* Client = GetOuterUSDL2Client();
    debugf(TEXT("EndFullscreen"));
    if( RenDev && (BlitFlags & (BLIT_Direct3D|BLIT_OpenGL)) && !FullscreenOnly )
    {
        RenDev->SetRes( this, Client->WindowedViewportX, Client->WindowedViewportY, 0 );
    }
    else if( RenDev && (BlitFlags & BLIT_OpenGL) )
    {
        RenDev->SetRes( this, INDEX_NONE, INDEX_NONE, FullscreenOnly );
    }
    UpdateWindowFrame();

    if ( Input )
        Input->ResetInput();

    unguard;
}

//
// Toggle fullscreen.
//
void USDL2Viewport::ToggleFullscreen()
{
    guard(USDL2Viewport::ToggleFullscreen);
    if( BlitFlags & BLIT_Fullscreen )
    {
        EndFullscreen();
        SetMouseCapture(1,1,0);
    }
    else if( !(Actor->ShowFlags & SHOW_ChildWindow) )
    {
        debugf(TEXT("AttemptFullscreen"));
        const INT WindowX = SizeX, WindowY = SizeY;
        TryRenderDevice( TEXT("ini:Engine.Engine.RenderDevice"), INDEX_NONE, INDEX_NONE, 1 );
        // The mode was refused: back to the window.
        if( !RenDev )
            TryRenderDevice( TEXT("ini:Engine.Engine.RenderDevice"), WindowX, WindowY, 0 );
        if( !RenDev )
            appErrorf( TEXT("Render device %s could not start: no window or GL context for it"),
                GConfig->GetStr( TEXT("Engine.Engine"), TEXT("RenderDevice"), TEXT("System") ) );
    }
    unguard;
}

/*-----------------------------------------------------------------------------
    Resize viewport.
    Called by the render device's SetRes via TryRenderDevice.
    Creates the SDL2 window and the GL context.
-----------------------------------------------------------------------------*/

UBOOL USDL2Viewport::ResizeViewport( DWORD NewBlitFlags, INT InNewX, INT InNewY, UBOOL bSaveSize )
{
    guard(USDL2Viewport::ResizeViewport);
    USDL2Client* Client = GetOuterUSDL2Client();

    // A split-screen viewport's size is its rectangle of the window (UpdateSplit): it has no window to resize.
    if( SubViewport )
        return 1;

    // Remember viewport for audio.
    UViewport* SavedViewport = NULL;
    if( Client->Engine->Audio && !GIsEditor && !(GetFlags() & RF_Destroyed) )
        SavedViewport = Client->Engine->Audio->GetViewport();

    // Accept default parameters.
    INT NewX = InNewX!=INDEX_NONE ? InNewX : (NewBlitFlags&BLIT_Fullscreen) ? Client->FullscreenViewportX : Client->WindowedViewportX;
    INT NewY = InNewX!=INDEX_NONE ? InNewY : (NewBlitFlags&BLIT_Fullscreen) ? Client->FullscreenViewportY : Client->WindowedViewportY;

    // Align NewX.
    check(NewX>=0);
    check(NewY>=0);
#if !defined(__EMSCRIPTEN__)
    NewX = Align(NewX,2); // not on the web (see OpenWindow)
#endif

    if( !(NewBlitFlags & BLIT_Temporary) )
    {
        ScreenPointer = NULL;
    }

    // Set new info.
    DWORD OldBlitFlags = BlitFlags;
    BlitFlags          = NewBlitFlags & ~BLIT_ParameterFlags;
    SizeX              = NewX;
    SizeY              = NewY;

    // Enable the engine's absolute Windows-mouse path (as WinViewport does:
    // bWindowsMouseAvailable = !(NewBlitFlags & BLIT_Fullscreen)). The browser canvas is
    // always "windowed", so this is on there. The GUI then drives bShowWindowsMouse on menu
    // open/close (GUIController::SetControllerStatus), which releases pointer-lock and
    // makes the GUI hit-test WindowsMouseX/Y as an absolute position (Scale==1.0).
    bWindowsMouseAvailable = !(NewBlitFlags & BLIT_Fullscreen);

    // SDL2 window creation.
    if( !Window )
    {
#if defined(__ANDROID__)
        // Lock the game to landscape. AndroidManifest pins screenOrientation=landscape, but SDLActivity
        // overrides it at runtime from SDL_HINT_ORIENTATIONS and the window shape (an empty hint and a
        // portrait-shaped window give a portrait surface while the engine renders landscape, and
        // BLASTBufferQueue rejects the buffer). A landscape-only hint makes the surface match the engine.
        SDL_SetHint( SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight" );
#endif
        INT OpenX = NewX, OpenY = NewY;
#if !defined(__EMSCRIPTEN__) && !defined(__ANDROID__)
        // A window opened for fullscreen opens at the windowed size, the one it returns to.
        if( (NewBlitFlags & BLIT_Fullscreen) && Client->WindowedViewportX > 0 && Client->WindowedViewportY > 0 )
        {
            OpenX = Client->WindowedViewportX;
            OpenY = Client->WindowedViewportY;
        }
#endif
        Window = SDL_CreateWindow(
            "Unreal Championship",
            SDL_WINDOWPOS_CENTERED,
            SDL_WINDOWPOS_CENTERED,
            OpenX,
            OpenY,
#if defined(__EMSCRIPTEN__) && defined(__EMSCRIPTEN_PTHREADS__)
            // No SDL GL window: SDL_WINDOW_OPENGL brings up SDL's EGL path, Emscripten proxies EGL to the
            // browser main thread, and the canvas has been transferred to this worker, so getContext() there
            // throws InvalidStateError (Emscripten #24792). The WebGL context is created below; SDL is here
            // for the window and input only.
            SDL_WINDOW_RESIZABLE
#else
            SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE
#endif
        );
#if !(defined(__EMSCRIPTEN__) && defined(__EMSCRIPTEN_PTHREADS__))
        // The window fails when no EGL/GLX/WGL config has the multisampling the render device asked for (an
        // emulator, some GPUs). Antialiasing is a request, so the window is made once more without it.
        if( !Window )
        {
            debugf( NAME_Warning, TEXT("SDL_CreateWindow failed (%s); creating it without multisampling"),
                appFromAnsi(SDL_GetError()) );
            SDL_GL_SetAttribute( SDL_GL_MULTISAMPLEBUFFERS, 0 );
            SDL_GL_SetAttribute( SDL_GL_MULTISAMPLESAMPLES, 0 );
            Window = SDL_CreateWindow( "Unreal Championship", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                OpenX, OpenY, SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE );
        }
#endif
        if( !Window )
        {
            appErrorf( TEXT("SDL_CreateWindow failed: %s"), appFromAnsi(SDL_GetError()) );
            return 0;
        }
        // No system pointer over the game window (SetMouseCapture).
        SDL_ShowCursor( SDL_DISABLE );
        // On Emscripten, if resolution was 0x0, query the actual canvas size.
        // SDL2's Emscripten backend maps the window to the HTML canvas element.
        if( NewX == 0 || NewY == 0 )
        {
            SDL_GetWindowSize( Window, &NewX, &NewY );
            SizeX = NewX;
            SizeY = NewY;
        }
#if defined(__EMSCRIPTEN__) && defined(__EMSCRIPTEN_PTHREADS__)
        // Adopt the canvas's device-pixel size here: SDL sends its create-time RESIZED(css) only when the CSS
        // box differs from the requested size, so an ini size equal to the box would never reach the RESIZED
        // handler and the backing store would stay in CSS pixels. SDL_SetWindowSize sizes it exactly.
        {
            INT DevX = 0, DevY = 0;
            if( ufrontCanvasDevicePixelSize( DevX, DevY ) && ( DevX != NewX || DevY != NewY ) )
            {
                NewX = DevX;
                NewY = DevY;
                SDL_SetWindowSize( Window, NewX, NewY );
                SizeX = NewX;
                SizeY = NewY;
            }
        }
#endif
    }
#if defined(__EMSCRIPTEN__) || defined(__ANDROID__)
    else
    {
        SDL_SetWindowSize( Window, NewX, NewY );
    }
#endif

    // Handle fullscreen.
#if defined(__ANDROID__)
    // Android: always immersive fullscreen. A phone has no windowed mode, and requesting
    // FULLSCREEN_DESKTOP makes SDL call SDLActivity.setWindowStyle(true), which applies
    // SYSTEM_UI_FLAG_FULLSCREEN | HIDE_NAVIGATION | IMMERSIVE_STICKY -- hiding the status bar and the
    // navigation/home slider so the game uses the whole display (the surface grows to the full display;
    // WINDOWEVENT_RESIZED then re-runs the drawable-size SetRes below).
    SDL_SetWindowFullscreen( Window, SDL_WINDOW_FULLSCREEN_DESKTOP );
#elif defined(__EMSCRIPTEN__)
    if( NewBlitFlags & BLIT_Fullscreen )
    {
        SDL_SetWindowFullscreen( Window, SDL_WINDOW_FULLSCREEN_DESKTOP );
    }
    else
    {
        SDL_SetWindowFullscreen( Window, 0 );
    }
#else
    if( !(NewBlitFlags & BLIT_Fullscreen) )
    {
        // Windowed: out of fullscreen first, so the size is the window's and no display mode follows it.
        SDL_SetWindowFullscreen( Window, 0 );
        SDL_SetWindowSize( Window, NewX, NewY );
    }
    else if( Client->BorderlessFullscreen )
    {
        // Borderless: SDL's desktop fullscreen. The display keeps its mode and the viewport takes the window's
        // size; the size asked for and the profile's fullscreen size are left as they are.
        SDL_SetWindowFullscreen( Window, SDL_WINDOW_FULLSCREEN_DESKTOP );
        SDL_GetWindowSize( Window, &NewX, &NewY );
        SizeX     = NewX;
        SizeY     = NewY;
        bSaveSize = 0;
        debugf( NAME_Log, TEXT("SDL2Viewport: borderless fullscreen at %ix%i"), SizeX, SizeY );
    }
    else
    {
        // Exclusive: the display changes to the mode nearest the window's size.
        SDL_SetWindowSize( Window, NewX, NewY );
        SDL_SetWindowFullscreen( Window, SDL_WINDOW_FULLSCREEN );
    }
#endif

    // GL context creation.
    // GL4ESDrv: GLES 2.0 context for GL4ES output.
    // OpenGLDrv: Compatibility profile for fixed-function pipeline.
    if( !GLContext )
    {
#if defined(__EMSCRIPTEN__) && defined(__EMSCRIPTEN_PTHREADS__)
        // Create the WebGL context directly, not through SDL2: SDL2's Emscripten GL path is EGL, which
        // Emscripten proxies to the browser main thread, and the canvas belongs to this worker
        // (-sPROXY_TO_PTHREAD), so SDL_GL_CreateContext would fail with InvalidStateError (Emscripten
        // #24792). The worker renders on its own context, with no per-call proxying.
        //
        // SDL2 still owns the window and all input. The SDL_GL_SetAttribute hints in the #else below (and in
        // GL4ESRenderDevice::SetRes) do not apply here, so their equivalents are Emscripten attributes. One
        // context serves every web device: GL4ESDrv renders into it, Engine.NullRenderDevice never draws.
        EmscriptenWebGLContextAttributes Attrs;
        emscripten_webgl_init_context_attributes( &Attrs );
        // WebGL 2 (OpenGL ES 3), on which GL4ES runs its OpenGL ES 3 back end (GL4ESRenderDevice::SetRes).
        Attrs.majorVersion              = 2;
        Attrs.minorVersion              = 0;
        Attrs.alpha                     = 0;
        Attrs.depth                     = 1;
        // GL4ESRenderDevice::SetRes never asks SDL for a stencil buffer, so the web context has none
        // either: the same pixel format as the native path.
        Attrs.stencil                   = 0;
        // MSAA is decided here on the threaded web build (SDL never creates the context, so
        // GL4ESRenderDevice::SetRes's SDL_GL_MULTISAMPLE* hints do not apply). WebGL exposes a boolean and picks
        // the sample count itself, so the configured count only decides on/off. NumAASamples (0 = off) is read
        // from the active render device's ini section, through the old MultisampleBuffers/MultisampleSamples
        // pair when it is absent; the default (4) is UGL4ESRenderDevice::StaticConstructor's.
        {
            INT AASamples = 4;
            const TCHAR* RenDevStr = GConfig->GetStr( TEXT("Engine.Engine"), TEXT("RenderDevice"), TEXT("System") );
            if( RenDevStr && *RenDevStr && !GConfig->GetInt( RenDevStr, TEXT("NumAASamples"), AASamples, TEXT("System") ) )
            {
                INT MsBuffers = 1, MsSamples = 4;
                UBOOL HaveOld = GConfig->GetInt( RenDevStr, TEXT("MultisampleBuffers"), MsBuffers, TEXT("System") );
                HaveOld = GConfig->GetInt( RenDevStr, TEXT("MultisampleSamples"), MsSamples, TEXT("System") ) || HaveOld;
                if( HaveOld )
                    AASamples = ( MsBuffers > 0 && MsSamples > 1 ) ? MsSamples : 0;
            }
            AASamples = UC1MultisampleCount( AASamples );
            Attrs.antialias = AASamples > 1 ? 1 : 0;
            // NAME_Log: the inis suppress Init once the engine is up, and the viewport comes after. The
            // buffers/samples wording is the one the host's antialiasing check matches.
            debugf( NAME_Log, TEXT("WebGL antialias=%i (buffers=%i samples=%i from [%s])"),
                (INT)Attrs.antialias, AASamples > 1 ? 1 : 0, AASamples > 1 ? AASamples : 0, RenDevStr ? RenDevStr : TEXT("<none>") );
        }
        // explicitSwapControl + renderViaOffscreenBackBuffer make the frame ours to present: without them
        // the browser composites at its own cadence and commit_frame() does nothing on a worker.
        Attrs.explicitSwapControl       = 1;
        Attrs.renderViaOffscreenBackBuffer = 1;
        EMSCRIPTEN_WEBGL_CONTEXT_HANDLE WebGLCtx = emscripten_webgl_create_context( "#canvas", &Attrs );
        if( WebGLCtx <= 0 )
        {
            debugf( NAME_Warning, TEXT("Could not create WebGL 2 context on the worker (handle %i)"), (INT)WebGLCtx );
            return 0;
        }
        if( emscripten_webgl_make_context_current( WebGLCtx ) != EMSCRIPTEN_RESULT_SUCCESS )
        {
            debugf( NAME_Init, TEXT("Could not make the worker WebGL context current") );
            return 0;
        }
        // Stash it where the rest of the viewport already tests for "do we have GL".
        GLContext = (SDL_GLContext)(intptr_t)WebGLCtx;
        debugf( NAME_Init, TEXT("Created WebGL 2.0 context on the worker (handle %i)"), (INT)WebGLCtx );
#else
        // Check which render device is active.
        const TCHAR* RenDevStr = GConfig->GetStr(TEXT("Engine.Engine"), TEXT("RenderDevice"), TEXT("System"));
        const UBOOL IsOpenGL4 = appStrfind(RenDevStr, TEXT("OpenGL4Drv")) != NULL;
        UBOOL WantES = 0;
        if( IsOpenGL4 )
        {
            // OpenGL4Drv: OpenGL 4.1 core (forward compatible, which macOS requires), or OpenGL ES 3.0.
#if defined(__ANDROID__) || defined(__EMSCRIPTEN__)
            WantES = 1;
#else
            GConfig->GetBool( RenDevStr, TEXT("UseOpenGLES"), WantES, TEXT("System") );
#endif
            SDL_GL_SetAttribute( SDL_GL_CONTEXT_PROFILE_MASK, WantES ? SDL_GL_CONTEXT_PROFILE_ES : SDL_GL_CONTEXT_PROFILE_CORE );
            SDL_GL_SetAttribute( SDL_GL_CONTEXT_MAJOR_VERSION, WantES ? 3 : 4 );
            SDL_GL_SetAttribute( SDL_GL_CONTEXT_MINOR_VERSION, WantES ? 0 : 1 );
            SDL_GL_SetAttribute( SDL_GL_CONTEXT_FLAGS, WantES ? 0 : SDL_GL_CONTEXT_FORWARD_COMPATIBLE_FLAG );
        }
        else if( appStrfind(RenDevStr, TEXT("GL4ESDrv")) )
        {
            // GL4ESDrv: create GLES2 context for GL4ES output.
            SDL_GL_SetAttribute( SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES );
            SDL_GL_SetAttribute( SDL_GL_CONTEXT_MAJOR_VERSION, 2 );
            SDL_GL_SetAttribute( SDL_GL_CONTEXT_MINOR_VERSION, 0 );
        }
        else
        {
#ifdef __EMSCRIPTEN__
            // Emscripten has no desktop/compatibility GL, only GLES2/WebGL. A device with no GL pipeline of
            // its own (Engine.NullRenderDevice) still needs a context for the viewport to size and present, so
            // request GLES2 like GL4ESDrv; the null device draws nothing into it. A compatibility request
            // returns no context on the web, and ResizeViewport would fail.
            SDL_GL_SetAttribute( SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES );
            SDL_GL_SetAttribute( SDL_GL_CONTEXT_MAJOR_VERSION, 2 );
            SDL_GL_SetAttribute( SDL_GL_CONTEXT_MINOR_VERSION, 0 );
#else
            SDL_GL_SetAttribute( SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_COMPATIBILITY );
#endif
        }
        GLContext = SDL_GL_CreateContext( Window );
        if( !GLContext && IsOpenGL4 && !WantES )
        {
            // A GPU without OpenGL 4.1 may still have OpenGL ES 3.0.
            debugf( NAME_Warning, TEXT("No OpenGL 4.1 core context (%s); trying OpenGL ES 3.0"), appFromAnsi(SDL_GetError()) );
            SDL_GL_SetAttribute( SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES );
            SDL_GL_SetAttribute( SDL_GL_CONTEXT_MAJOR_VERSION, 3 );
            SDL_GL_SetAttribute( SDL_GL_CONTEXT_MINOR_VERSION, 0 );
            SDL_GL_SetAttribute( SDL_GL_CONTEXT_FLAGS, 0 );
            GLContext = SDL_GL_CreateContext( Window );
        }
        if( !GLContext )
        {
            debugf( NAME_Warning, TEXT("SDL_GL_CreateContext failed: %s"), appFromAnsi(SDL_GetError()) );
            return 0;
        }
        SDL_GL_MakeCurrent( Window, GLContext );
#endif
    }

#if defined(__ANDROID__)
    // On Android SDL binds the GL window to the fullscreen SurfaceView and IGNORES the requested
    // (ini windowed) size, so the requested NewX/NewY leave glViewport(0,0,SizeX,SizeY) (GL4ES Lock)
    // covering only a corner of the real surface -- the rest is unrendered (black). Size the viewport
    // to the actual drawable now that the EGL surface exists. SDL_GL_GetDrawableSize returns the EGL
    // surface pixel size (== SDL_GetWindowSize on Android); GetWindowSize is the fallback.
    {
        int DrawW = 0, DrawH = 0;
        SDL_GL_GetDrawableSize( Window, &DrawW, &DrawH );
        if( DrawW <= 0 || DrawH <= 0 )
            SDL_GetWindowSize( Window, &DrawW, &DrawH );
        if( DrawW > 0 && DrawH > 0 )
        {
            NewX  = DrawW;
            NewY  = DrawH;
            SizeX = DrawW;
            SizeY = DrawH;
        }
    }
#endif

    // The window's frame; the split-screen viewports are laid out in it again.
    Client->WindowSizeX = SizeX;
    Client->WindowSizeY = SizeY;
    if( Client->Viewports.Num() > 1 || Client->FullscreenViewport != -1 )
        Client->UpdateSplit();

    // Make this viewport current and update its title bar.
    GetOuterUClient()->MakeCurrent( this );

    // Update audio.
    if( SavedViewport && SavedViewport!=Client->Engine->Audio->GetViewport() )
        Client->Engine->Audio->SetViewport( SavedViewport );

    UpdateWindowFrame();

    // Save info.
    //
    // A degenerate size is never persisted: the size read back on the next launch lays out the GUI, and a
    // small enough one leaves the game unable to draw a menu (UGUITabControl::PreDraw divides by the number of
    // tab buttons in a row, zero at a two-pixel width; FCanvasUtil::Vertices grows until REALLOC FAILED).
    // The floor applies to the save only: the live viewport keeps its real size. 320x240 is UT2003's own
    // minimum supported mode.
    if( RenDev && !GIsEditor && bSaveSize )
    {
        const INT MinSaveX = 320, MinSaveY = 240;
        if( NewX >= MinSaveX && NewY >= MinSaveY )
        {
            if( NewBlitFlags & BLIT_Fullscreen )
            {
                Client->FullscreenViewportX  = NewX;
                Client->FullscreenViewportY  = NewY;
            }
            else
            {
                Client->WindowedViewportX  = NewX;
                Client->WindowedViewportY  = NewY;
            }
            Client->SaveConfig();
        }
        else if( NewX || NewY )
        {
            debugf( NAME_Log,
                    TEXT("[SDL2Viewport] NOT saving a %ix%i viewport - below the %ix%i floor. The ini keeps %ix%i so the next launch can still draw a menu."),
                    NewX, NewY, MinSaveX, MinSaveY,
                    Client->WindowedViewportX, Client->WindowedViewportY );
        }
    }

    return 1;
    unguard;
}

/*-----------------------------------------------------------------------------
    Input.
-----------------------------------------------------------------------------*/

//
// Input event router.
//
UBOOL USDL2Viewport::CauseInputEvent( INT iKey, EInputAction Action, FLOAT Delta )
{
    guard(USDL2Viewport::CauseInputEvent);
    return GetOuterUSDL2Client()->Engine->InputEvent( this, (EInputKey)iKey, Action, Delta );
    unguard;
}

//
// The menu this viewport's console shows, NULL in play.
//
static AMenu* ShownMenu( UViewport* Viewport )
{
    UConsole* Console = Cast<UConsole>( Viewport->Console );
    return Console ? Console->CurMenu : NULL;
}

UBOOL USDL2Viewport::MenuShown()
{
    return ShownMenu( this ) != NULL;
}

// [SDL2Drv.MenuPadKeys] <Key>=<JoyN>: keyboard keys that are pad buttons in UC1's menus, for the buttons the
// console's own keyboard handling has no key for. Read once. Enter and Space are A unless the section maps them: the
// console gives them only HandleInputSelect, and a page that answers A in its pad handling alone (the profile
// warning's A: CONTINUE) would not answer them.
static BYTE  GMenuPadKeys[IK_MAX];
static UBOOL GMenuPadKeysRead = 0;

//
// Whether a menu is UC1's on-screen keyboard: MenuVirtualKeyboard or a page made from it (the profile and saved
// game name pages).
//
static UBOOL IsVirtualKeyboard( AMenu* Menu )
{
    for( UClass* Class = Menu->GetClass(); Class; Class = Class->GetSuperClass() )
        if( appStricmp( Class->GetName(), TEXT("MenuVirtualKeyboard") ) == 0 )
            return 1;
    return 0;
}

//
// Whether the team-order panel (HudXboxSpeechOverlay, the HUD's VoiceMenu) takes this viewport's keys: the console's
// KeyMenu in its state KeyMenuing, over the running game.
//
static UBOOL OrderPanelShown( UViewport* Viewport )
{
    static FName NAME_KeyMenuing( TEXT("KeyMenuing"), FNAME_Keep );
    UConsole* Console = Cast<UConsole>( Viewport->Console );
    AHUD* HUD = Viewport->Actor ? Viewport->Actor->myHUD : NULL;
    FStateFrame* State = Console ? Console->GetStateFrame() : NULL;
    return HUD && HUD->VoiceMenu && State && State->StateNode && State->StateNode->GetFName() == NAME_KeyMenuing
        && Console->KeyMenu == HUD->VoiceMenu;
}

//
// The order panel's pad key for a keyboard key: 1 to 4 are A, B, X and Y (the panel's own PC keys), and a key bound to
// the command of one of the panel's buttons is that button (IK_None: the key itself).
//
static BYTE OrderPanelPadKey( UInput* Input, BYTE Key )
{
    static const BYTE Buttons[] = { IK_Joy1, IK_Joy2, IK_Joy3, IK_Joy4, IK_Joy13 };
    if( Key >= IK_1 && Key <= IK_4 )
        return Buttons[Key - IK_1];
    for( INT i = 0; i < ARRAY_COUNT(Buttons); i++ )
        if( Input->Bindings[Key].Len() && Input->Bindings[Key] == Input->Bindings[Buttons[i]] )
            return Buttons[i];
    return IK_None;
}

//
// The pad key a keyboard key is while a menu or the order panel shows (IK_None: the key itself). Not in a menu that
// takes raw keys, the on-screen keyboard or the console's typing line.
//
BYTE USDL2Viewport::MenuPadKey( BYTE Key )
{
    guard(USDL2Viewport::MenuPadKey);
    if( !GetOuterUSDL2Client()->MenuPadKeys || !Input )
        return IK_None;
    if( OrderPanelShown( this ) )
        return OrderPanelPadKey( Input, Key );
    if( !GMenuPadKeysRead )
    {
        GMenuPadKeysRead = 1;
        appMemzero( GMenuPadKeys, sizeof(GMenuPadKeys) );
        GMenuPadKeys[IK_Enter] = IK_Joy1;
        GMenuPadKeys[IK_Space] = IK_Joy1;
        TMultiMap<FString,FString>* Section = GConfig->GetSectionPrivate( TEXT("SDL2Drv.MenuPadKeys"), 0, 1 );
        for( INT Pass = 0; Section && Pass < 1; Pass++ )
        for( TMultiMap<FString,FString>::TIterator It( *Section ); It; ++It )
        {
            EInputKey From, To;
            if( Input->FindKeyName( *It.Key(), From ) && Input->FindKeyName( *It.Value(), To ) && To >= IK_Joy1 && To <= IK_Joy16 )
                GMenuPadKeys[From] = (BYTE)To;
            else
                debugf( NAME_Warning, TEXT("[SDL2Drv.MenuPadKeys] %s=%s: not a key and a pad button, ignored"), *It.Key(), *It.Value() );
        }
    }
    AMenu* Menu = ShownMenu( this );
    UConsole* Console = Cast<UConsole>( this->Console );
    if( !Menu || Menu->bRawKeyboardInput || ConsoleTyping( Console ) || IsVirtualKeyboard( Menu ) )
        return IK_None;
    return GMenuPadKeys[Key];
    unguard;
}

//
// The lost-controller menu waits for its pad to come back; the keyboard's player closes it with Escape or Enter.
//
static UBOOL KeyboardClosesLostController( UViewport* Viewport, BYTE Key )
{
    AMenu* Menu = ShownMenu( Viewport );
    if( !Menu || (Key != IK_Escape && Key != IK_Enter) || appStricmp( Menu->GetClass()->GetName(), TEXT("MenuLostController") ) != 0 )
        return 0;
    UFunction* Close = Menu->FindFunction( FName(TEXT("CloseMenu")) );
    if( !Close )
        return 0;
    debugf( NAME_Log, TEXT("SDL2: the keyboard closes the lost-controller menu") );
    Menu->ProcessEvent( Close, NULL );
    return 1;
}

// The keys a keyboard press gave (a pad key in a menu), so that the release goes to the same key.
static BYTE GKeyDownAs[IK_MAX];

// One UTF-8 code point at P, which moves past it (0xFFFD for a malformed sequence).
static DWORD DecodeUTF8( const char*& P )
{
    BYTE C = (BYTE)*P++;
    if( C < 0x80 )
        return C;
    INT More = (C & 0xE0) == 0xC0 ? 1 : (C & 0xF0) == 0xE0 ? 2 : (C & 0xF8) == 0xF0 ? 3 : -1;
    if( More < 0 )
        return 0xFFFD;
    DWORD Code = C & (0x3F >> More);
    for( ; More > 0; More-- )
    {
        if( ((BYTE)*P & 0xC0) != 0x80 )
            return 0xFFFD;
        Code = (Code << 6) | ((BYTE)*P++ & 0x3F);
    }
    return Code;
}

#if !defined(__EMSCRIPTEN__)
// The keys that paste: Ctrl+V (Ctrl+Shift+V too) and Shift+Insert, with neither Alt nor the system key.
static UBOOL IsPasteKey( const SDL_Keysym& K )
{
    const UBOOL Ctrl = (K.mod & KMOD_CTRL) != 0, Shift = (K.mod & KMOD_SHIFT) != 0;
    if( K.mod & (KMOD_ALT|KMOD_GUI) )
        return 0;
    return (K.sym == SDLK_v && Ctrl) || (K.sym == SDLK_INSERT && Shift && !Ctrl);
}
#endif

//
// A paste of UTF-8 text (NULL: none read): the characters typing gives of it (printable ASCII, as SDL_TEXTINPUT
// types), at most PASTE_MAX_CHARACTERS, typed into the text field that has the keyboard (PasteText). From names the
// paste in the input log; the text itself is never logged.
//
void USDL2Viewport::Paste( const char* Utf8, const TCHAR* From )
{
    guard(USDL2Viewport::Paste);
    FString Text;
    for( const char* P = Utf8 ? Utf8 : ""; *P && Text.Len() < PASTE_MAX_CHARACTERS; )
    {
        const DWORD C = DecodeUTF8( P );
        if( C >= 0x20 && C < 0x7f )
        {
            TCHAR Ch[2] = { (TCHAR)C, 0 };
            Text += Ch;
        }
    }
    const EPasteTarget Target = PasteText( this, *Text );
    if( GetOuterUSDL2Client()->LoggingInput() )
    {
        if( Target == PASTE_None )
            debugf( SDL2INPUT, TEXT("paste: no text field takes typing (%s)"), From );
        else
            debugf( SDL2INPUT, TEXT("paste: %i characters into %s (%s)"), Text.Len(),
                Target == PASTE_Console ? TEXT("the console's line") : TEXT("the menu's text field"), From );
    }
    unguard;
}

//
// One SDL event of the window: the keyboard, the mouse and the window belong to the first viewport's player.
//
void USDL2Viewport::HandleEvent( const SDL_Event& Ev )
{
    guard(USDL2Viewport::HandleEvent);
    USDL2Client* Client = GetOuterUSDL2Client();
    switch( Ev.type )
    {
    case SDL_WINDOWEVENT:
        switch( Ev.window.event )
        {
        case SDL_WINDOWEVENT_RESIZED:
        {
            INT NewX = Ev.window.data1, NewY = Ev.window.data2;
#if defined(__EMSCRIPTEN__) && defined(__EMSCRIPTEN_PTHREADS__)
            // The canvas's device-pixel size, not the CSS size SDL reports.
            ufrontCanvasDevicePixelSize( NewX, NewY );
#endif
#if !defined(__EMSCRIPTEN__) && !defined(__ANDROID__)
            // The event of a size the renderer just set itself: setting it again would only drop every texture.
            if( NewX == SizeX && NewY == SizeY )
                break;
#endif
            SizeX = NewX;
            SizeY = NewY;
            // Resize the GL framebuffer to match the new window size; the split-screen layout follows.
            if( RenDev && SizeX > 0 && SizeY > 0 )
                RenDev->SetRes( this, SizeX, SizeY, BlitFlags & BLIT_Fullscreen );
            break;
        }
        case SDL_WINDOWEVENT_FOCUS_LOST:
            SetMouseCapture( 0, 0, 0 );
            break;
        }
        break;

    case SDL_TEXTINPUT:
        // Printable characters to Engine->Key for console/chat text entry, ASCII only. The character is both the
        // EInputKey and the Unicode argument: the console's KeyType inserts only keys >= 0x20.
        for( const char* p = Ev.text.text; *p && p < Ev.text.text + sizeof(Ev.text.text); ++p )
        {
            if( *p < 0 )
                break;
            Client->Engine->Key( this, (EInputKey)(BYTE)*p, (TCHAR)*p );
        }
        break;

    case SDL_KEYDOWN:
    {
        if( Ev.key.keysym.scancode >= SDL2DRV_MAX_SCANCODES )
            break;
        BYTE Key = KeyMap[Ev.key.keysym.scancode];
        if( Key == 0 )
            break;
        Client->LastKeyboardTime = appSeconds();

        // Alt+Enter toggles fullscreen, once per press: the key's auto-repeat while it is held toggles nothing.
        if( (Ev.key.keysym.mod & KMOD_ALT) && Key == IK_Enter )
        {
            if( !Ev.key.repeat )
            {
                GToggleEnterHeld = 1;
                ToggleFullscreen();
            }
            break;
        }
        if( Key == IK_Enter && GToggleEnterHeld )
        {
            // The toggle's Enter still held (Alt let go first) repeats nothing; a fresh press is a press.
            if( Ev.key.repeat )
                break;
            GToggleEnterHeld = 0;
        }
        // Backspace is also a typed character (8), as on Windows: a menu's edit box erases with it.
        const UBOOL Typed = Key == IK_Backspace && Client->Engine->Key( this, IK_Backspace, 8 );
        if( Ev.key.repeat )
        {
            // The system's key repeat: the console's typing line and the menus' text take it again; the game's
            // bindings see a held key once.
            if( GKeyDownAs[Key] == Key && (MenuShown() || (Cast<UConsole>(Console) && Cast<UConsole>(Console)->bTyping)) )
                CauseInputEvent( Key, IST_Press );
            break;
        }
        if( KeyboardClosesLostController( this, Key ) )
            break;
        // A key an edit box typed with stays itself.
        const BYTE PadKey = Typed ? (BYTE)IK_None : MenuPadKey( Key );
        GKeyDownAs[Key] = PadKey != IK_None ? PadKey : Key;
        if( Client->LoggingInput() && PadKey != IK_None )
            debugf( SDL2INPUT, TEXT("menu key %s -> %s"), Input->GetKeyName( (EInputKey)Key ), Input->GetKeyName( (EInputKey)PadKey ) );
        CauseInputEvent( GKeyDownAs[Key], IST_Press );
#if !defined(__EMSCRIPTEN__)
        // The paste keys type the system clipboard after their press, which goes on as every press does; the
        // clipboard is read only when a text field takes typing. The web's paste is the page's paste event.
        if( IsPasteKey( Ev.key.keysym ) )
        {
            char* Clip = PasteTarget( this ) != PASTE_None ? SDL_GetClipboardText() : NULL;
            Paste( Clip, Ev.key.keysym.sym == SDLK_INSERT ? TEXT("Shift+Insert") : TEXT("Ctrl+V") );
            SDL_free( Clip );
        }
#endif
        break;
    }

    case SDL_KEYUP:
    {
        if( Ev.key.keysym.scancode >= SDL2DRV_MAX_SCANCODES )
            break;
        BYTE Key = KeyMap[Ev.key.keysym.scancode];
        if( Key == 0 )
            break;
        if( Key == IK_Enter && GToggleEnterHeld )
        {
            GToggleEnterHeld = 0;
            break;
        }
        const BYTE DownAs = GKeyDownAs[Key] ? GKeyDownAs[Key] : Key;
        GKeyDownAs[Key] = 0;
        CauseInputEvent( DownAs, IST_Release );
        break;
    }

    case SDL_MOUSEBUTTONDOWN:
    case SDL_MOUSEBUTTONUP:
    {
        if( Ev.button.button >= ARRAY_COUNT(MouseButtonMap) )
            break;
        BYTE Key = MouseButtonMap[Ev.button.button];
        if( Key == IK_None )
            break;
        const UBOOL Down = Ev.type == SDL_MOUSEBUTTONDOWN;
        DWORD Flag = Ev.button.button == SDL_BUTTON_LEFT ? MOUSE_Left : Ev.button.button == SDL_BUTTON_RIGHT ? MOUSE_Right
            : Ev.button.button == SDL_BUTTON_MIDDLE ? MOUSE_Middle : 0;
        if( Down )
        {
            ViewportButtonFlags |= Flag;
            Client->LastKeyboardTime = appSeconds();
        }
        else
            ViewportButtonFlags &= ~Flag;
        CauseInputEvent( Key, Down ? IST_Press : IST_Release );
        break;
    }

    case SDL_MOUSEWHEEL:
        if( Ev.wheel.y != 0 )
        {
            const BYTE Key = Ev.wheel.y > 0 ? IK_MouseWheelUp : IK_MouseWheelDown;
            Client->LastKeyboardTime = appSeconds();
            CauseInputEvent( Key, IST_Press );
            CauseInputEvent( Key, IST_Release );
        }
        break;

    case SDL_MOUSEMOTION:
    {
        // Menus (bShowWindowsMouse): the cursor's absolute position in this viewport's rectangle. In play: relative
        // motion, which the input update turns into the right stick (UpdateMouseStick).
        // The menus' canvas is the viewport's 2D rectangle (UIFit).
        const INT DX = Ev.motion.xrel;
        const INT DY = Ev.motion.yrel;
        INT FitX, FitY, FitW, FitH;
        ufrontUiFitRect( this, FitX, FitY, FitW, FitH );
        if( bShowWindowsMouse )
        {
            WindowsMouseX = Ev.motion.x - OriginX - FitX;
            WindowsMouseY = Ev.motion.y - OriginY - FitY;
        }
        else
        {
            WindowsMouseX += DX;
            WindowsMouseY += DY;
            MouseCounts[0] += DX;
            MouseCounts[1] -= DY;
            if( DX || DY )
            {
                Client->LastKeyboardTime = appSeconds();
                UfrontFrameTraceMouse( DX, DY );
            }
        }
        WindowsMouseX = Clamp( WindowsMouseX, 0.f, (FLOAT)FitW );
        WindowsMouseY = Clamp( WindowsMouseY, 0.f, (FLOAT)FitH );

        // The mouse axes (the menus' cursor; UC1's look ignores them).
        if( DX )
            CauseInputEvent( IK_MouseX, IST_Axis, +DX );
        if( DY )
            CauseInputEvent( IK_MouseY, IST_Axis, -DY );

        // MouseDelta drives click-to-capture only; not while a menu has the cursor.
        if( !bShowWindowsMouse && (DX || DY) )
            Client->Engine->MouseDelta( this, ViewportButtonFlags, DX, -DY );
        break;
    }

    default:
        break;
    }
    unguard;
}

//
// The pending SDL events: the pads' arrivals and departures to the client's ports, the rest to the window's viewport.
//
void USDL2Client::PumpEvents()
{
    guard(USDL2Client::PumpEvents);
    SDL_Event Ev;
    while( SDL_PollEvent( &Ev ) )
    {
        switch( Ev.type )
        {
        case SDL_QUIT:
            GIsRequestingExit = 1;
            continue;
        case SDL_CONTROLLERDEVICEADDED:
            PadAdded( Ev.cdevice.which );       // a device index
            continue;
        case SDL_CONTROLLERDEVICEREMOVED:
            PadRemoved( Ev.cdevice.which );     // an instance id
            continue;
        default:
            break;
        }
        USDL2Viewport* Viewport = KeyboardViewport();
        if( Viewport )
            Viewport->HandleEvent( Ev );
    }
#ifdef __EMSCRIPTEN__
    // The page's pastes, after the key events that came before them (the Ctrl+V of a paste among them).
    for( INT i = 0; i < GWebPastes.Num(); i++ )
    {
        USDL2Viewport* Viewport = KeyboardViewport();
        if( Viewport && Viewport->Actor )
            Viewport->Paste( (const char*)*GWebPastes(i), TEXT("the page's paste") );
    }
    GWebPastes.Empty();
#endif
    unguard;
}

//
// The viewport of the window, which has the keyboard and the mouse: the first one.
//
USDL2Viewport* USDL2Client::KeyboardViewport()
{
    return Viewports.Num() ? (USDL2Viewport*)Viewports(0) : NULL;
}

//
// The viewport that owns the window this one draws into.
//
USDL2Viewport* USDL2Viewport::GetWindowViewport()
{
    USDL2Client* Client = GetOuterUSDL2Client();
    if( !SubViewport || !Client->Viewports.Num() )
        return this;
    for( INT i = 0; i < Client->Viewports.Num(); i++ )
        if( ((USDL2Viewport*)Client->Viewports(i))->Window )
            return (USDL2Viewport*)Client->Viewports(i);
    return this;
}

/*-----------------------------------------------------------------------------
    The mouse as the right stick.
-----------------------------------------------------------------------------*/

static FLOAT FloatProperty( UObject* Object, const TCHAR* Name, FLOAT Default )
{
    UFloatProperty* P = Object ? FindField<UFloatProperty>( Object->GetClass(), Name ) : NULL;
    return P ? *(FLOAT*)((BYTE*)Object + P->Offset) : Default;
}

//
// The right stick's binding as the stick axis gives it: "Axis <name> SpeedBase=<s> DeadZone=<d>" (its first command).
//
static UBOOL StickBinding( UInput* Input, EInputKey Key, FString& AxisName, FLOAT& SpeedBase, FLOAT& DeadZone )
{
    FString Binding = Input->Bindings[Key], Left, Right;
    if( Binding.Split( TEXT("|"), &Left, &Right ) )
        Binding = Left;
    const TCHAR* Str = *Binding;
    TCHAR Token[256];
    if( !ParseCommand( &Str, TEXT("AXIS") ) || !ParseToken( Str, Token, ARRAY_COUNT(Token), 0 ) )
        return 0;
    AxisName  = Token;
    SpeedBase = 0.f;
    DeadZone  = 0.f;
    Parse( Str, TEXT("SPEEDBASE="), SpeedBase );
    Parse( Str, TEXT("DEADZONE="), DeadZone );
    return SpeedBase > 0.f && DeadZone >= 0.f && DeadZone < 1.f;
}

//
// In play the mouse is the first player's right stick: its motion since the last update, as a rate, becomes the
// IK_JoyU / IK_JoyV values the pad's stick would send, through the same bindings. With MouseLinear the value is the
// one XBoxPlayerInput turns into exactly MouseDegreesPerCount degrees a count (at the default field of view) at any
// speed, past the pad's fastest turn too: Remap inverted with the player's own curve (HScale, HExponent, HLookRateMax;
// V for the pitch) and the binding's dead zone. Without it the rate tilts the stick linearly, full at MouseStickCounts
// a second.
//
void USDL2Viewport::UpdateMouseStick( FLOAT DeltaSeconds )
{
    guard(USDL2Viewport::UpdateMouseStick);
    USDL2Client* Client = GetOuterUSDL2Client();
    if( !Client->MouseLook || !Actor || !Input || MenuShown() || DeltaSeconds <= 0.f )
    {
        MouseCounts[0] = MouseCounts[1] = 0.f;
        MouseRate[0] = MouseRate[1] = 0.f;
        MouseStick[0] = MouseStick[1] = 0.f;
        return;
    }
    const FLOAT Blend = Client->MouseSmoothing > 0.f ? 1.f - appExp( -DeltaSeconds / Client->MouseSmoothing ) : 1.f;
    static const EInputKey Keys[2] = { IK_JoyU, IK_JoyV };
    for( INT a = 0; a < 2; a++ )
    {
        MouseRate[a] += (MouseCounts[a] / DeltaSeconds - MouseRate[a]) * Blend;
        MouseCounts[a] = 0.f;
        if( Abs( MouseRate[a] ) < 0.001f )
            MouseRate[a] = 0.f;

        FLOAT Value = 0.f;
        FString AxisName;
        FLOAT SpeedBase, DeadZone;
        const UBOOL Look = StickBinding( Input, Keys[a], AxisName, SpeedBase, DeadZone )
            && (AxisName == TEXT("aBaseX") || AxisName == TEXT("aBaseZ"));
        if( MouseRate[a] != 0.f && Client->MouseLinear && Look )
        {
            // The turn rate asked for, in XBoxPlayerInput's HLook / VLook units (the view turns 32 units a second
            // per unit, times DesiredFOV / 100), as a share of the curve's fastest.
            const UBOOL H = AxisName == TEXT("aBaseX");
            UObject* LookInput = Actor->PlayerInput;
            const FLOAT Scale    = FloatProperty( LookInput, H ? TEXT("HScale")       : TEXT("VScale"),       0.f );
            const FLOAT Exponent = FloatProperty( LookInput, H ? TEXT("HExponent")    : TEXT("VExponent"),    1.f );
            const FLOAT RateMax  = FloatProperty( LookInput, H ? TEXT("HLookRateMax") : TEXT("VLookRateMax"), H ? 1500.f : 750.f );
            const FLOAT DefaultFOV = Actor->DefaultFOV > 0.f ? Actor->DefaultFOV : 85.f;
            const FLOAT UnitsPerCount = Client->MouseDegreesPerCount * 65536.f / 360.f;
            const FLOAT Rate = MouseRate[a] * UnitsPerCount / (0.32f * DefaultFOV);
            Value = UC1MouseStickValue( Rate, Scale, Exponent, RateMax, SpeedBase, DeadZone );
        }
        else if( MouseRate[a] != 0.f )
            Value = Clamp( MouseRate[a] / Max( Client->MouseStickCounts, 1.f ), -1.f, 1.f );

        if( Value != 0.f || MouseStick[a] != 0.f )
        {
            if( !Client->Engine->InputEvent( this, Keys[a], IST_Axis, Value ) )
                Input->DirectAxis( Keys[a], Value, DeltaSeconds );
            if( Client->LoggingInput() )
                debugf( SDL2INPUT, TEXT("mouse vp=%i key=%s rate=%.3f value=%.6f"), SplitIndex,
                    Input->GetKeyName( Keys[a] ), MouseRate[a], Value );
        }
        MouseStick[a] = Value;
    }
    UfrontFrameTraceMouseStick( MouseStick[0], MouseStick[1] );
    unguard;
}

/*-----------------------------------------------------------------------------
    Input update.
-----------------------------------------------------------------------------*/

//
// The input update: the pending events, then from the player's tick (UViewport::ReadInput) this viewport's pad ports
// and, for the window's viewport, the mouse's right stick.
//
void USDL2Viewport::UpdateInput( UBOOL Reset, FLOAT DeltaSeconds )
{
    guard(USDL2Viewport::UpdateInput);

    USDL2Client* Client = GetOuterUSDL2Client();
    // The client does not tick while a movie is up: the input test channel's commands run here meanwhile.
    if( GIsPlayingMovie && Client->InputTest )
        Client->InputTest->Tick( Client );
    Client->PumpEvents();
    if( !Reset && DeltaSeconds > 0.f && Actor )
    {
        Client->UpdateViewportPads( this, DeltaSeconds );
        if( this == Client->KeyboardViewport() )
            UpdateMouseStick( DeltaSeconds );
    }

#if defined(__ANDROID__)
    const UBOOL Menu = MenuShown();
    // --- Android touch overlay: fold UI-thread intent into engine input. ---

    // Publish menu vs gameplay for the Java overlay (menu -> overlay hides ->
    // touches pass through to SDL's tap-to-click). End-of-tick value is what the
    // overlay should see.
    GAndroidMenuVisible = bShowWindowsMouse ? true : false;

    // Button edges (fire/jump/...). Swap the queue out under the lock, then inject
    // unlocked so CauseInputEvent never runs while the UI thread might be enqueuing.
    {
        std::vector<FAndroidButtonEdge> Edges;
        {
            std::lock_guard<std::mutex> Lock( GAndroidBtnMutex );
            Edges.swap( GAndroidBtnQueue );
        }
        for( size_t i = 0; i < Edges.size(); ++i )
            CauseInputEvent( Edges[i].Key, (EInputAction)Edges[i].Action );
    }

    // Drag-look -> mouse axes, exactly like the SDL_MOUSEMOTION handler above
    // (X positive = right, Y negated). Consume-and-reset the accumulator.
    {
        FLOAT LookX = GAndroidLookX.exchange( 0.f, std::memory_order_relaxed ) * GAndroidLookScale;
        FLOAT LookY = GAndroidLookY.exchange( 0.f, std::memory_order_relaxed ) * GAndroidLookScale;
        if( LookX != 0.f )
            CauseInputEvent( IK_MouseX, IST_Axis, +LookX );
        if( LookY != 0.f )
            CauseInputEvent( IK_MouseY, IST_Axis, -LookY );
    }

    // Move stick -> joystick axes. IK_JoyX/Y are held-absolute (SpeedBase scales
    // the value), so feeding the current value every tick while nonzero gives
    // continuous movement regardless of whether the engine latches the axis; one
    // trailing 0 stops it on release.
    {
        FLOAT MoveX = GAndroidMoveX.load( std::memory_order_relaxed );
        FLOAT MoveY = GAndroidMoveY.load( std::memory_order_relaxed );
        if( MoveX != 0.f || GAndroidLastMoveX != 0.f )
            if( !CauseInputEvent( IK_JoyX, IST_Axis, MoveX ) && Input )
                Input->DirectAxis( IK_JoyX, MoveX, DeltaSeconds );
        if( MoveY != 0.f || GAndroidLastMoveY != 0.f )
            if( !CauseInputEvent( IK_JoyY, IST_Axis, MoveY ) && Input )
                Input->DirectAxis( IK_JoyY, MoveY, DeltaSeconds );
        GAndroidLastMoveX = MoveX;
        GAndroidLastMoveY = MoveY;
    }

    // Gyro aiming, in play (no menu, the game ticking): whole rotation units as the turn and look-up axes, which no mouse
    // setting scales, times the zoom the mouse's turn has (DesiredFOV / DefaultFOV), once a tick: from the player's tick
    // (DeltaSeconds > 0), just before ReadInput, so the half unit is added once. The player turns 32 * DeltaTime * aTurn
    // units a tick (PlayerController.UpdateRotation) after ReadInput's 20 / DeltaTime and PlayerInput's FOV scale
    // (DesiredFOV * 0.01111), aLookUp the same: 640 units per unit of the axis at FOV 90.
    {
        GAndroidGyroPending[0] += GAndroidGyroYaw.exchange( 0.f, std::memory_order_relaxed );
        GAndroidGyroPending[1] += GAndroidGyroPitch.exchange( 0.f, std::memory_order_relaxed );
        const DOUBLE Now = appSeconds();
        const UBOOL Ticking = Now - GAndroidGyroTickTime < 0.5;
        GAndroidGyroTickTime = Now;
        const UBOOL InPlay = Ticking && Actor && !Menu && !bShowWindowsMouse && Actor->DesiredFOV > 0.f;
        FLOAT Yaw = 0.f, Pitch = 0.f, Zoom = 1.f;
        INT YawUnits = 0, PitchUnits = 0;
        if( !InPlay )
        {
            GAndroidGyroPending[0] = GAndroidGyroPending[1] = 0.f;
            GAndroidGyroCarry[0] = GAndroidGyroCarry[1] = 0.f;
        }
        else if( DeltaSeconds > 0.f )
        {
            const FLOAT UnitsPerAxis = 32.f * 20.f * Actor->DesiredFOV * 0.01111f;
            if( Actor->DefaultFOV > 0.f )
                Zoom = Actor->DesiredFOV / Actor->DefaultFOV;
            Yaw = GAndroidGyroPending[0];
            Pitch = GAndroidGyroPending[1];
            GAndroidGyroPending[0] = GAndroidGyroPending[1] = 0.f;
            YawUnits = AndroidGyroUnits( Yaw * Zoom, GAndroidGyroCarry[0] );
            PitchUnits = AndroidGyroUnits( Pitch * Zoom, GAndroidGyroCarry[1] );
            Actor->aTurn += AndroidGyroAxis( YawUnits, UnitsPerAxis );
            Actor->aLookUp += AndroidGyroAxis( PitchUnits, UnitsPerAxis );
        }
        AndroidGyroNote( Yaw, Pitch, YawUnits, PitchUnits, Zoom );
    }

#endif
    unguard;
}

//
// The player's input: the engine's, and for the input test channel the input axes it gives the player's tick.
//
void USDL2Viewport::ReadInput( FLOAT DeltaSeconds )
{
    guard(USDL2Viewport::ReadInput);
    UViewport::ReadInput( DeltaSeconds );
    USDL2Client* Client = GetOuterUSDL2Client();
    if( Client->InputTest && DeltaSeconds != -1.f && Actor )
        Client->InputTest->NoteAxes( this, DeltaSeconds );
    unguard;
}

//
// Mouse capture for FPS mode.
// Uses SDL2 relative mouse mode (cursor hidden + pointer locked + raw input).
//
void USDL2Viewport::SetMouseCapture( UBOOL Capture, UBOOL Clip, UBOOL FocusOnly )
{
    guard(USDL2Viewport::SetMouseCapture);

    SDL_SetRelativeMouseMode( Capture ? SDL_TRUE : SDL_FALSE );

    // No system pointer over the game window, captured or not: UC1 draws none (its menus' own pointer is for a
    // console-less build), its menus take the mouse's buttons and wheel for the focused widget, and the pad and the
    // keyboard move the focus (the menus warp the pointer to it).
    SDL_ShowCursor( SDL_DISABLE );

    // On release (entering a menu) seed the cursor to the viewport centre so the GUI
    // has a sane absolute position until the first motion event refreshes it.
    if( !Capture )
    {
        INT FitX, FitY, FitW, FitH;
        ufrontUiFitRect( this, FitX, FitY, FitW, FitH );
        WindowsMouseX = FitW / 2;
        WindowsMouseY = FitH / 2;
    }

    unguard;
}

//
// Get localized key name via SDL2 API.
// Reverse-looks up KeyMap to find the SDL scancode for a given EInputKey,
// then uses SDL_GetKeyName to get the OS-localized name.
//
TCHAR* USDL2Viewport::GetLocalizedKeyName( EInputKey Key )
{
    guard(USDL2Viewport::GetLocalizedKeyName);

    static TCHAR Result[64];
    Result[0] = 0;

    // Reverse lookup: find the SDL scancode that maps to this EInputKey.
    SDL_Scancode FoundScancode = SDL_SCANCODE_UNKNOWN;
    for( INT i = 0; i < SDL2DRV_MAX_SCANCODES; i++ )
    {
        if( KeyMap[i] == (BYTE)Key )
        {
            FoundScancode = (SDL_Scancode)i;
            break;
        }
    }

    if( FoundScancode != SDL_SCANCODE_UNKNOWN )
    {
        // Get the localized key name from SDL2.
        const char* Name = SDL_GetKeyName( SDL_GetKeyFromScancode(FoundScancode) );
        if( Name && Name[0] )
        {
            // Convert from char* to TCHAR*.
            const TCHAR* WName = appFromAnsi(Name);
            appStrncpy( Result, WName, ARRAY_COUNT(Result) );
            return Result;
        }
    }

    // Fallback: return empty string.
    Result[0] = 0;
    return Result;

    unguard;
}

/*-----------------------------------------------------------------------------
    The End.
-----------------------------------------------------------------------------*/
