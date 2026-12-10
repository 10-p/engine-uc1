/*=============================================================================
    SDL2Split.cpp: UC1's split screen on one window.

    UC1 has no split-screen manager: its client does it all (analysis: splitscreen.md). A player joins by pressing
    Start on a pad no viewport reads, during a game (SDL2Pads.cpp, TryJoinSplit); ADDSPLIT opens a viewport for that
    pad and spawns its player, UpdateSplit lays the viewports out (two players one above the other, four in the
    corners), a leaving player's viewport is removed by the client's tick, and the tick draws the viewports in UC1's
    order. A split-screen viewport has no window of its own: it is a rectangle of the first viewport's window and
    shares its render device.
=============================================================================*/

#include "SDL2Drv.h"
#include "UnNet.h"

/*-----------------------------------------------------------------------------
    Helpers.
-----------------------------------------------------------------------------*/

static UGameEngine* GameEngineOf( UEngine* Engine )
{
    return Cast<UGameEngine>( Engine );
}

//
// The split-screen player cannot be added (TU 0x00028f10): the level's MaxViewports or four players reached, a level
// loading, or, unless this is a network client, the game at its capacity for an invited player.
//
UBOOL USDL2Client::CannotAddSplit( ALevelInfo* Info )
{
    guard(USDL2Client::CannotAddSplit);
    UGameEngine* GE = GameEngineOf( Engine );
    if( !Info || Viewports.Num() >= Info->MaxViewports || Viewports.Num() >= 4 || (GE && GE->GPendingLevel) )
        return 1;
    if( Info->NetMode == NM_Client )
        return 0;
    return Info->Game ? Info->Game->eventAtCapacity( 0, 1 ) : 1;
    unguard;
}

//
// A message for a player's HUD overlay (TU 0x00029c30): HUD.UtilityOverlay.ParseWarning(Msg), on the first viewport
// when none is given.
//
void USDL2Client::ShowSplitMessage( UViewport* Viewport, const TCHAR* Msg )
{
    guard(USDL2Client::ShowSplitMessage);
    if( !Viewport && Viewports.Num() )
        Viewport = Viewports(0);
    APlayerController* PC = Viewport ? Viewport->Actor : NULL;
    if( !PC || !PC->Player || !PC->myHUD || !PC->myHUD->UtilityOverlay )
        return;
    AMenu* Overlay = PC->myHUD->UtilityOverlay;
    UFunction* Function = Overlay->FindFunction( FName(TEXT("ParseWarning")) );
    if( Function )
    {
        struct { FString Cmd; } Parms;
        Parms.Cmd = Msg;
        Overlay->ProcessEvent( Function, &Parms );
    }
    unguard;
}

//
// A menu on a player's console (TU 0x00029d10): over the menu it shows (MenuBase.CallMenuClass), not again when that
// one is of the class already, or opened by the player when it shows none (PlayerController.MenuOpen).
//
void USDL2Client::OpenMenuOnViewport( const TCHAR* MenuClass, const TCHAR* Args, UViewport* Viewport )
{
    guard(USDL2Client::OpenMenuOnViewport);
    if( !Viewport && Viewports.Num() )
        Viewport = Viewports(0);
    APlayerController* PC = Viewport ? Viewport->Actor : NULL;
    if( !PC )
        return;
    if( LoggingInput() )
        debugf( SDL2INPUT, TEXT("menu vp=%i open %s (%s)"), Viewport->SplitIndex, MenuClass, Args );
    UConsole* Console = PC->Player ? Cast<UConsole>( PC->Player->Console ) : NULL;
    if( Console && Console->CurMenu )
    {
        AMenu* Menu = Console->CurMenu;
        if( appStricmp( Menu->GetClass()->GetPathName(), MenuClass ) == 0 )
            return;
        UFunction* Function = Menu->FindFunction( FName(TEXT("CallMenuClass")) );
        if( Function )
        {
            struct { FString MenuClassName; FString Args; } Parms;
            Parms.MenuClassName = MenuClass;
            Parms.Args = Args;
            Menu->ProcessEvent( Function, &Parms );
        }
        return;
    }
    UClass* Class = UObject::StaticLoadClass( AMenu::StaticClass(), NULL, MenuClass, NULL, 0, NULL );
    if( Class )
        PC->eventMenuOpen( Class, Args );
    unguard;
}

/*-----------------------------------------------------------------------------
    Joining and leaving.
-----------------------------------------------------------------------------*/

//
// Start on a pad no viewport reads (TU 0x000296f0): a split-screen player for it, unless some player's menu hides or
// covers the level.
//
void USDL2Client::TryJoinSplit( INT Port )
{
    guard(USDL2Client::TryJoinSplit);
    for( INT i = 0; i < Viewports.Num(); i++ )
        if( MenuBlocksLevel( Viewports(i) ) )
            return;
    Exec( *FString::Printf( TEXT("ADDSPLIT INDEX=%d"), Port ), *GLog );
    unguard;
}

//
// A new viewport, a rectangle of the first viewport's window (TU 0x0002a720). Outside a network client it gets its
// player (spawned with the URL's options), its input and its own console.
//
UViewport* USDL2Client::OpenNewViewport( FURL& URL )
{
    guard(USDL2Client::OpenNewViewport);
    UGameEngine* GE = GameEngineOf( Engine );
    USDL2Viewport* Main = (USDL2Viewport*)Viewports(0);
    USDL2Viewport* V = (USDL2Viewport*)NewViewport( NAME_None );
    V->SubViewport = 1;
    V->RenDev = Main->RenDev;
    // UViewport's constructor gives it the interaction master's console, the first player's: its own comes below.
    V->Console = NULL;
    if( !GE || !GE->GLevel || GE->GLevel->GetLevelInfo()->NetMode == NM_Client )
        return V;

    FString Error;
    GE->GLevel->SpawnPlayActor( V, ROLE_SimulatedProxy, URL, Error );
    if( !V->Actor )
    {
        // No player: the viewport leaves on the next tick.
        debugf( NAME_Log, TEXT("Split screen: no player for the new viewport: %s"), *Error );
        V->SplitState = 1;
        return V;
    }
    V->OpenWindow( 1, 0, INDEX_NONE, INDEX_NONE, INDEX_NONE, INDEX_NONE );
    V->Input->Init( V );
    if( InteractionMaster )
    {
        UInteraction* Console = InteractionMaster->eventAddInteraction( TEXT("ini:Engine.Engine.Console"), V );
        if( Console )
        {
            V->Console = Console;
            Console->ViewportOwner = V;
        }
    }
    return V;
    unguard;
}

//
// The viewports that leave go (TU 0x0002a1df): one asked for here (state 1) once its player is the server's or gone,
// one the server removed (state 2) once its player is replicated. Its menu and console go with it, the first
// viewport's console becomes the interaction master's when the first viewport went, and the layout follows.
//
void USDL2Client::RemoveLeavingViewports()
{
    guard(USDL2Client::RemoveLeavingViewports);
    if( Viewports.Num() <= 1 )
        return;
    for( INT i = 0; i < Viewports.Num() && Viewports.Num() > 1; i++ )
    {
        USDL2Viewport* V = (USDL2Viewport*)Viewports(i);
        const UBOOL Remove =
            (V->SplitState == 1 && (!V->Actor || V->Actor->Role == ROLE_Authority))
        ||  (V->SplitState == 2 && V->Actor && V->Actor->Role == ROLE_AutonomousProxy);
        if( !Remove )
            continue;
        debugf( NAME_Log, TEXT("Split screen: player %i (pad %i) leaves"), V->SplitIndex, V->GamePadIndex );
        if( i == 0 )
        {
            // The first viewport owns the window: the next one takes it over.
            USDL2Viewport* Next = (USDL2Viewport*)Viewports(1);
            Exchange( V->Window, Next->Window );
            Exchange( V->GLContext, Next->GLContext );
            Exchange( V->BlitFlags, Next->BlitFlags );
            Next->SubViewport = 0;
            V->SubViewport = 1;
        }
        V->RenDev = NULL;
        if( V->Console )
        {
            UConsole* Console = Cast<UConsole>( V->Console );
            if( Console && Console->CurMenu && Console->CurMenu->XLevel )
                Console->CurMenu->XLevel->DestroyActor( Console->CurMenu );
            if( InteractionMaster )
                InteractionMaster->eventRemoveInteraction( V->Console );
        }
        if( LastCurrent == V )
            LastCurrent = NULL;
        delete V;
        if( i == 0 && Viewports.Num() )
        {
            if( InteractionMaster )
                InteractionMaster->Console = Viewports(0)->Console;
            if( Engine->Audio )
                Engine->Audio->SetViewport( Viewports(0) );
        }
        i--;
        UpdateSplit();
    }
    unguard;
}

/*-----------------------------------------------------------------------------
    Layout.
-----------------------------------------------------------------------------*/

//
// Lays the viewports out in the window (TU 0x00028960). FULLSCREENVIEWPORT's viewport alone, or the players in the
// order of their pads (the lowest port first): one fills the window, two are one above the other, three are one on
// top and two below, four are top-left, bottom-left, bottom-right, top-right. A menu that is not fullscreen-only is
// drawn moved toward the window's centre by 5% of the viewport's width and 7.5% of its height. Leaving viewports
// keep their rectangle. The detail and the xEmitters' particles drop for split screen as on the Xbox (TU 0x000288c0,
// 0x00028910).
//
void USDL2Client::UpdateSplit()
{
    guard(USDL2Client::UpdateSplit);
    if( !Viewports.Num() )
        return;
    USDL2Viewport* Main = (USDL2Viewport*)Viewports(0);
    const INT W = WindowSizeX > 0 ? WindowSizeX : Main->SizeX;
    const INT H = WindowSizeY > 0 ? WindowSizeY : Main->SizeY;

    // Detail: the split-screen settings while there is more than one viewport, the player's own with one.
    if( GIsRunning && Main->Actor && Main->Actor->XLevel )
    {
        const UBOOL Split = Viewports.Num() > 1;
        if( Split != SplitDetail )
        {
            SplitDetail = Split;
            if( Split )
            {
                SavedDetail[0] = Coronas;
                SavedDetail[1] = Decals;
                SavedDetail[2] = NoDynamicLights;
                SavedDetail[3] = DecoLayers;
                SavedDetail[4] = Main->RenDev ? Main->RenDev->DetailTextures : 1;
                if( !SplitScreenFullDetail )
                {
                    Main->Actor->XLevel->DetailChange( 0 );
                    Coronas = 0;
                    Decals = 0;
                    NoDynamicLights = 1;
                    DecoLayers = 0;
                    if( Main->RenDev )
                        Main->RenDev->DetailTextures = 0;
                    GParticleAtten = 0.5f;
                }
            }
            else if( !SplitScreenFullDetail )
            {
                Main->Actor->XLevel->DetailChange( Main->RenDev ? Main->RenDev->HighDetailActors : 1 );
                Coronas = SavedDetail[0];
                Decals = SavedDetail[1];
                NoDynamicLights = SavedDetail[2];
                DecoLayers = SavedDetail[3];
                if( Main->RenDev )
                    Main->RenDev->DetailTextures = SavedDetail[4];
                GParticleAtten = 1.f;
            }
        }
    }

    if( FullscreenViewport != -1 )
    {
        for( INT i = 0; i < Viewports.Num(); i++ )
        {
            UViewport* V = Viewports(i);
            V->OriginX = V->OriginY = 0;
            V->MenuOffsetX = V->MenuOffsetY = 0.f;
            V->SizeX = i == FullscreenViewport ? W : 0;
            V->SizeY = i == FullscreenViewport ? H : 0;
        }
        return;
    }

    // The players by pad: a pad index below 0 counts as port 0, one above 3 is never laid out.
    UViewport* Slots[4];
    INT N = 0;
    for( INT Pad = 0; Pad < 4; Pad++ )
        for( INT i = 0; i < Viewports.Num() && N < 4; i++ )
        {
            UViewport* V = Viewports(i);
            const INT P = V->GamePadIndex < 0 ? 0 : V->GamePadIndex > 3 ? 4 : V->GamePadIndex;
            if( V->SplitState == 0 && P == Pad )
                Slots[N++] = V;
        }
    if( N < 1 )
        return;

    const INT HalfW = W / 2, HalfH = H / 2;
    for( INT s = 0; s < N; s++ )
    {
        UViewport* V = Slots[s];
        INT X = 0, Y = 0, SX = W, SY = H, DX = 0, DY = 0;  // DX, DY: the menu's direction toward the centre
        if( N == 2 )
        {
            Y  = s == 0 ? 0 : HalfH;
            SY = s == 0 ? HalfH : H - HalfH;
            DY = s == 0 ? 1 : -1;
        }
        else if( N == 3 )
        {
            if( s == 0 )
            {
                SY = HalfH;
                DY = 1;
            }
            else
            {
                X  = s == 1 ? 0 : HalfW;
                Y  = HalfH;
                SX = s == 1 ? HalfW : W - HalfW;
                SY = H - HalfH;
                DX = s == 1 ? 1 : -1;
                DY = -1;
            }
        }
        else if( N == 4 )
        {
            const UBOOL Right  = s == 2 || s == 3;
            const UBOOL Bottom = s == 1 || s == 2;
            X  = Right ? HalfW : 0;
            Y  = Bottom ? HalfH : 0;
            SX = Right ? W - HalfW : HalfW;
            SY = Bottom ? H - HalfH : HalfH;
            DX = Right ? -1 : 1;
            DY = Bottom ? -1 : 1;
        }
        V->OriginX     = X;
        V->OriginY     = Y;
        V->SizeX       = SX;
        V->SizeY       = SY;
        V->MenuOffsetX = DX * SX * 0.05f;
        V->MenuOffsetY = DY * SY * 0.075f;
    }
    if( LoggingInput() )
        for( INT i = 0; i < Viewports.Num(); i++ )
        {
            UViewport* V = Viewports(i);
            debugf( SDL2INPUT, TEXT("split vp=%i pad=%i state=%i rect=%i,%i,%i,%i menu=%.1f,%.1f"), i, V->GamePadIndex,
                V->SplitState, V->OriginX, V->OriginY, V->SizeX, V->SizeY, V->MenuOffsetX, V->MenuOffsetY );
        }
    unguard;
}

/*-----------------------------------------------------------------------------
    Drawing.
-----------------------------------------------------------------------------*/

static AMenu* FullscreenOnlyMenu( UViewport* V )
{
    UConsole* Console = V->Actor && V->Actor->Player ? Cast<UConsole>( V->Actor->Player->Console ) : NULL;
    return Console && Console->CurMenu && Console->CurMenu->bFullscreenOnly ? Console->CurMenu : NULL;
}

//
// Draws the viewports (TU 0x0002a3e7): those with a player and a size that are not leaving here; the ones whose menu
// is not fullscreen-only first, in reverse order, then those with a fullscreen-only menu by its priority (of two with
// the same negative priority the older menu goes back). The frame is presented once: by the first viewport drawn,
// which presents the finished frame when it starts the next one.
//
void USDL2Client::RenderViewports()
{
    guard(USDL2Client::RenderViewports);
    TArray<UViewport*> Order;
    for( INT i = 0; i < Viewports.Num(); i++ )
    {
        UViewport* V = Viewports(i);
        if( !V->Actor || !V->SizeX || !V->SizeY || V->SplitState == 1 )
            continue;
        if( !(V->IsRealtime() || V->DirtyViewport != 0) )
            continue;
        AMenu* Menu = FullscreenOnlyMenu( V );
        if( !Menu )
        {
            Order.Insert( 0 );
            Order(0) = V;
            continue;
        }
        INT j;
        for( j = 0; j < Order.Num(); j++ )
        {
            AMenu* Other = FullscreenOnlyMenu( Order(j) );
            if( !Other )
                continue;
            if( Other->FullscreenPriority == Menu->FullscreenPriority && Menu->FullscreenPriority < 0 )
            {
                if( Other->FullScreenOnlyTime <= Menu->FullScreenOnlyTime )
                {
                    Other->eventHandleInputBack();
                    Order.AddItem( V );
                }
                else
                {
                    Menu->eventHandleInputBack();
                    Order.Insert( 0 );
                    Order(0) = V;
                }
                break;
            }
            if( Menu->FullscreenPriority < Other->FullscreenPriority )
            {
                Order.Insert( j );
                Order(j) = V;
                break;
            }
        }
        if( j == Order.Num() )
            Order.AddItem( V );
    }
    if( !Order.Num() )
        return;

    // The frame waiting to be presented belongs to the first viewport drawn.
    UBOOL Pending = 0;
    for( INT i = 0; i < Viewports.Num(); i++ )
        if( Viewports(i)->PendingFrame )
        {
            Pending = 1;
            Viewports(i)->PendingFrame = 0;
        }
    Order(0)->PendingFrame = Pending;
    for( INT i = 0; i < Order.Num(); i++ )
        Order(i)->Repaint( i == 0 && Order(i)->DirtyViewport != -1 );
    unguard;
}

/*-----------------------------------------------------------------------------
    A new level.
-----------------------------------------------------------------------------*/

//
// The Xbox changed levels by relaunching the game (UGameEngine::Browse's RELAUNCH, analysis/tu/fixes.md), so after
// every level change its client started afresh: one viewport drawn alone (FULLSCREENVIEWPORT 0, from the client's
// SetClientTravel) became the split layout again, as the client's init sets FullscreenViewport to -1 (TU
// 0x00028836); each port answers SPLIT_PROF_GET twice again; no viewport was the last current one; the pads were
// opened afresh. The split-screen players themselves came back from the relaunch's VP<i>= options (TU 0x000fa3e5),
// which keeping their viewports here reproduces.
//
void USDL2Client::NotifyLevelLoaded()
{
    guard(USDL2Client::NotifyLevelLoaded);
    FullscreenViewport = -1;
    for( INT i = 0; i < 4; i++ )
        SplitProfGetCount[i] = 0;
    LastCurrent = NULL;
    ResetPads();
    UpdateSplit();
    if( LoggingInput() )
        debugf( SDL2INPUT, TEXT("level loaded: %i viewport(s), split layout"), Viewports.Num() );
    unguard;
}

//
// The relaunch's PROF<port>= (TU 0x000d6040 and 0x0002b8c8 read it from the command line): the profile the port's
// player had at the last level change, else the real command line's.
//
FString USDL2Client::GetRelaunchProfile( INT Port )
{
    guard(USDL2Client::GetRelaunchProfile);
    if( Port >= 0 && Port < 4 && RelaunchProfile[Port].Len() )
        return RelaunchProfile[Port];
    return UClient::GetRelaunchProfile( Port );
    unguard;
}

/*-----------------------------------------------------------------------------
    Console commands.
-----------------------------------------------------------------------------*/

//
// The split-screen verbs of UC1's client (TU 0x0002a9a5).
//
UBOOL USDL2Client::SplitExec( const TCHAR* Cmd, FOutputDevice& Ar )
{
    guard(USDL2Client::SplitExec);
    const TCHAR* Str = Cmd;
    UGameEngine* GE = GameEngineOf( Engine );
    ULevel* Level = GE ? GE->GLevel : NULL;
    ALevelInfo* Info = Level ? Level->GetLevelInfo() : NULL;

    if( ParseCommand( &Str, TEXT("ADDSPLIT_MP") ) )
    {
        // A network client's viewport for a split-screen player the server made (TU 0x0002b0b5).
        INT Pad = 0;
        if( !Parse( Str, TEXT("INDEX="), Pad ) || !Info || CannotAddSplit( Info ) )
            return 1;
        FURL Default;
        Default.LoadURLConfig( TEXT("DefaultPlayer"), TEXT("User") );
        FURL URL( &Default, Str, TRAVEL_Relative );
        URL.AddOption( TEXT("WasInvited=true") );
        UViewport* V = OpenNewViewport( URL );
        V->GamePadIndex = Pad;
        UpdateSplit();
        return 1;
    }
    else if( ParseCommand( &Str, TEXT("DISABLESPLIT") ) )
    {
        // The last current player leaves (TU 0x0002b235); the tick removes its viewport.
        if( LastCurrent && Viewports.FindItemIndex( LastCurrent ) != INDEX_NONE && LastCurrent->SplitState == 0 )
        {
            LastCurrent->SplitState = 1;
            UpdateSplit();
        }
        return 1;
    }
    else if( ParseCommand( &Str, TEXT("ADDSPLIT") ) )
    {
        // A split-screen player for a pad (TU 0x0002b279).
        INT Pad = 0;
        if( !Parse( Str, TEXT("INDEX="), Pad ) || !Info || (GIsServer && !GIsClient) || !Viewports.Num() )
            return 1;
        if( CannotAddSplit( Info ) )
        {
            if( LoggingInput() )
                debugf( SDL2INPUT, TEXT("split ADDSPLIT INDEX=%i refused"), Pad );
            ShowSplitMessage( Viewports(0), TEXT("ADD_SPLIT_FAILED") );
            return 1;
        }
        if( Info->NetMode == NM_Client )
        {
            // A network client asks the server for the player (ULevel's NETSPLIT, JOINSPLIT on the server).
            Level->Exec( *FString::Printf( TEXT("NETSPLIT GAMEPAD=%d"), Pad ), *GLog );
            UC1_NOT_PORTED( 0x0010e2ae, TEXT("network split screen: ULevel NETSPLIT/JOINSPLIT and the child connections") );
            return 1;
        }
        FURL Default;
        Default.LoadURLConfig( TEXT("DefaultPlayer"), TEXT("User") );
        FURL URL( &Default, Str, TRAVEL_Relative );
        URL.AddOption( TEXT("WasInvited=true") );
        UViewport* V = OpenNewViewport( URL );
        V->GamePadIndex = Pad;
        debugf( NAME_Log, TEXT("Split screen: pad %i joins as player %i"), Pad, V->SplitIndex );
        UpdateSplit();
        Exec( TEXT("XLIVE WARN_GUEST_JOINED"), *GLog );
        return 1;
    }
    else if( ParseCommand( &Str, TEXT("CLEARSPLIT") ) )
    {
        // The guest players leave (TU 0x0002b4ad); offline players are never guests.
        FullscreenViewport = -1;
        if( Viewports.Num() <= 1 )
            return 1;
        INT Active = 0;
        for( INT i = 0; i < Viewports.Num(); i++ )
            if( Viewports(i)->SplitState == 0 )
                Active++;
        if( Active <= 1 )
            return 1;
        for( INT i = 0; i < Viewports.Num(); i++ )
        {
            UViewport* V = Viewports(i);
            LastCurrent = V;
            if( V->SplitState != 0 || !V->Actor || !V->Actor->bIsGuest )
                continue;
            UNetConnection* Server = Level && Level->NetDriver ? Level->NetDriver->ServerConnection : NULL;
            if( Server && Server->Channels[0] )
            {
                Server->Logf( TEXT("DISABLESPLIT GAMEPAD=%d"), V->Actor->NetSplitID );
                Server->FlushNet();
            }
            V->SplitState = 1;
            LastCurrent = NULL;
            if( --Active <= 1 )
                return 1;
        }
        return 1;
    }
    else if( ParseCommand( &Str, TEXT("FULLSCREENVIEWPORT") ) )
    {
        // One viewport drawn alone (n, a Viewports index), or the split layout again (-1) (TU 0x0002b5c8).
        FullscreenViewport = appAtoi( Str );
        UpdateSplit();
        return 1;
    }
    else if( ParseCommand( &Str, TEXT("NUMVIEWPORTS") ) )
    {
        Ar.Logf( TEXT("%u"), Viewports.Num() );
        return 1;
    }
    else if( ParseCommand( &Str, TEXT("SPLIT_PROF_GET") ) )
    {
        // The profile the command line names for a port (PROF<port>=), answered twice at most per port (TU 0x0002b8c8).
        INT Port = appAtoi( Str );
        if( Port == -1 )
            return 1;
        Port = Clamp( Port, 0, 3 );
        if( SplitProfGetCount[Port] == 2 )
            return 1;
        SplitProfGetCount[Port]++;
        FString Name = GetRelaunchProfile( Port );
        if( Name.Len() )
            Ar.Logf( TEXT("%s"), *Name );
        return 1;
    }
    return 0;
    unguard;
}

/*-----------------------------------------------------------------------------
    The End.
-----------------------------------------------------------------------------*/
