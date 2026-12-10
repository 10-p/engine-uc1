/*=============================================================================
	UnTitleUpdate.h: the changes UC1's Xbox Live Title Update made to the disc 1.0 game.

	[Engine.GameEngine] TitleUpdate=True (the default) runs the Title Update's behaviour, False the disc's. Every
	function carries the Title Update XBE address it comes from and, where it replaces code, the disc XBE's.
=============================================================================*/

// The switch, read once when the game engine starts.
extern ENGINE_API UBOOL GTitleUpdate;

// Reads [Engine.GameEngine] TitleUpdate into GTitleUpdate.
ENGINE_API void UC1ReadTitleUpdateSwitch();

// Once per loaded level, before its actors get PostLinearize and its players log in: the per-map state and,
// with the Title Update, the map exploit fixes.
ENGINE_API void UC1TitleUpdateLevelLoaded( ULevel* Level );

// Gives a login URL that asks for no team the team with fewer human players.
ENGINE_API void UC1TitleUpdatePickTeam( ULevel* Level, FURL& LoginURL );

// The Title Update's checks in AWeapon::TickAuthoritative, before the fire modes tick.
ENGINE_API void UC1TitleUpdateWeaponTick( AWeapon* Weapon );

// TEAMS UNBALANCED: the centred notice after the HUD, and the one over a full-screen menu with the scoreboard up.
ENGINE_API void UC1DrawTeamsUnbalanced( FPlayerSceneNode* Node, UViewport* Viewport );
ENGINE_API void UC1DrawTeamsUnbalancedOverMenu( FPlayerSceneNode* Node, UViewport* Viewport );

// The multisample count a client renders with, from the ini's.
ENGINE_API INT UC1MultisampleCount( INT Configured );

// Set for the rest of the session by both thumbsticks clicked during a movie: the same as -FSAA on the command line.
ENGINE_API extern UBOOL GMovieFSAA;

// The System Link beacon text of a host with auto-aim off names the host NoAA-<name>.
ENGINE_API FString UC1TitleUpdateBeaconText( AGameInfo* Game, const FString& BeaconText );

// The client's slot reservation before it joins a server (UGameEngine::Tick): TRUE when the travel goes ahead now.
ENGINE_API UBOOL UC1TickJoinReservation( UGameEngine* Engine, FLOAT DeltaSeconds );
// The reservation probe's answers (UNetPendingLevel::NotifyReceivedText).
ENGINE_API void UC1JoinReservationRejected();
ENGINE_API void UC1JoinReservationAccepted();

/*-----------------------------------------------------------------------------
	The End.
-----------------------------------------------------------------------------*/
