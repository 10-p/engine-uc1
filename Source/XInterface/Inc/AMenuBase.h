/*=============================================================================
	AMenuBase.h: the C++ part of MenuBase, UC1's native menu system, included in the class declaration.
	The natives walk the menu class's reflection data to find widgets; script keeps their pointers in ints.
=============================================================================*/

	AMenuBase() {}

	// UObject interface.
	virtual void CallFunction( FFrame& Stack, RESULT_DECL, UFunction* Function );
	virtual void PostEditChange();

	// AActor interface.
	virtual UBOOL Tick( FLOAT DeltaTime, enum ELevelTick TickType );
	virtual void Spawned();
	virtual void PostScriptDestroyed();

	// The pointers MenuBase keeps in script ints.
	FMenuActiveWidget* FocusWidget() const { return (FMenuActiveWidget*)(PTRINT)WidgetInFocus; }
	UStructProperty* FocusStruct() const { return (UStructProperty*)(PTRINT)StructInFocus; }
	FMenuActiveWidget* AutoFocusWidget() const { return (FMenuActiveWidget*)(PTRINT)WidgetInAutoFocus; }
	UStructProperty* AutoFocusStruct() const { return (UStructProperty*)(PTRINT)StructInAutoFocus; }
	FMenuActiveWidget* DefaultWidget() const { return (FMenuActiveWidget*)(PTRINT)DefaultFocusWidget; }
	UStructProperty* DefaultStruct() const { return (UStructProperty*)(PTRINT)DefaultFocusStruct; }
	FMenuActiveWidget* LastClickWidget() const { return (FMenuActiveWidget*)(PTRINT)ClickWidget; }
	AMenuBase* GetMenuDefaults() { return (AMenuBase*)GetClass()->GetDefaultObject(); }

	// Reflection (AMenuBase.cpp).
	static UBOOL IsMenuClass( UStructProperty* Prop, FName StructName );
	UBOOL IsMenuClass( void* Widget, FName StructName );
	UStructProperty* FindStructProperty( void* Widget );
	BYTE* FindTopLevelWidget( void* Widget );
	BYTE* FindWidgetByName( FName PropertyName );
	UFunction* ResolveHandler( FName Explicit, FName Event, FName StructName );
	UBOOL DispatchCallback( FName Explicit, FName Event, FName StructName, INT ContextID );
	UBOOL DispatchCallback( FName Explicit, FName Event, FName StructName, const FString& Param );
	void PlayMenuSound( USound* Sound, FLOAT Volume=1.f, FLOAT Pitch=1.f );
	void SetMouse( INT X, INT Y );
	void FixServerList( AMenuBase* Menu );

	// Widget defaults at spawn (AMenuDefaults.cpp).
	void HideLockedWidgets();
	void HidePlatformWidgets();
	void TakeInitialFocus();
	void InterpolateArrayPositions( UStruct* Struct, BYTE* Base );
	void CopyDownArrays( UStruct* Struct, BYTE* Base );
	void CopySubWidgetDefaults( UStruct* Struct, BYTE* Base );
	void ApplyStylesAndDefaults( UStruct* Struct, BYTE* Base );
	void FillDefaults( UStruct* Struct, BYTE* Base );
	void FindBindingBoxKey( struct FMenuBindingBox* Box );
	void ApplyTitleUpdateFixes();

	// Drawing (AMenuDraw.cpp).
	void DrawMenu( UCanvas* C, UBOOL HasFocus );
	UBOOL DrawPass( UCanvas* C, UStruct* Struct, BYTE* Base, INT Pass );
	UBOOL DrawWidgetByName( UCanvas* C, FMenuWidgetBase* W, FName StructName );
	void DrawWidgetByType( UCanvas* C, FMenuWidgetBase* W, UStructProperty* Prop );
	void FinishActiveArea( UCanvas* C, FMenuActiveWidget* W, FRenderBounds& B, UBOOL bResScale );
	void DrawDebugBox( UCanvas* C, FLOAT X1, FLOAT Y1, FLOAT X2, FLOAT Y2, UBOOL bResScale );
	UBOOL ShowAsFocused( FMenuActiveWidget* W );
	void DrawMenuSprite( UCanvas* C, FMenuSprite* S, FRenderBounds& B );
	void RemapFont( UFont*& Font, FLOAT& ScaleX, FLOAT& ScaleY );
	void MenuTextFont( FMenuText* T, UFont*& Font, FLOAT& ScaleX, FLOAT& ScaleY );
	void DrawTextSegments( UCanvas* C, FMenuText* T, const FString& Str, FRenderBounds& B, UBOOL bDraw );
	void DrawMenuText( UCanvas* C, FMenuText* T, FRenderBounds& B );
	INT GetWrappedTextHeight( UCanvas* C, FMenuText* T );
	void DrawMenuDecoText( UCanvas* C, FMenuDecoText* D );
	void DrawButtonBackground( UCanvas* C, FMenuButton* Button, FRenderBounds& B, FLOAT DX, FLOAT DY );
	void DrawBindingBackground( UCanvas* C, FMenuBindingBox* Box, FRenderBounds& B );
	void DrawButtonSprite( UCanvas* C, FMenuButtonSprite* W, FRenderBounds& B );
	void DrawButtonText( UCanvas* C, FMenuButtonText* W, FRenderBounds& B );
	void DrawButtonEnum( UCanvas* C, FMenuButtonEnum* W, FRenderBounds& B );
	void DrawCheckBoxSprite( UCanvas* C, FMenuCheckBoxSprite* W, FRenderBounds& B );
	void DrawCheckBoxText( UCanvas* C, FMenuCheckBoxText* W, FRenderBounds& B );
	void DrawEditBox( UCanvas* C, FMenuEditBox* W, FRenderBounds& B );
	void DrawBindingBox( UCanvas* C, FMenuBindingBox* W, FRenderBounds& B );
	void DrawStringList( UCanvas* C, FMenuStringList* L );
	void DrawMenuLayer( UCanvas* C, FMenuLayer* L );
	void DrawMenuActor( UCanvas* C, FMenuActor* A );
	void LayoutMenuStringList( FMenuStringList* L );
	void LayoutMenuDecoText( FMenuDecoText* D );
	void ScrollBarLayout( FMenuScrollBar* SB, FLOAT T );
	void LayoutPageAreas( FMenuScrollBar* SB );

	// Input and focus (AMenuInput.cpp).
	void FocusOnWidget( FMenuActiveWidget* W, UStructProperty* Prop, UBOOL bMoveMouse );
	void FocusOnSomething();
	void Navigate( INT Dir );
	void ScanCandidates( UStruct* Struct, BYTE* Base, INT Dir, FMenuActiveWidget* Cur, FMenuActiveWidget*& Best, UStructProperty*& BestProp, FMenuActiveWidget*& BestCheckBox );
	void StringListStep( FMenuActiveWidget* W, INT Delta );
	void Select( FMenuActiveWidget* W, UStructProperty* Prop );
	void ToggleCheckBox( struct FMenuCheckBox* CB, FName PropName );
	void DeselectGroup( UStruct* Struct, BYTE* Base, struct FMenuCheckBox* CB );
	void EditBoxSelect( struct FMenuEditBox* W, FName PropName );
	void EditBoxBeginEdit( struct FMenuEditBox* W );
	void EditBoxEndEdit( struct FMenuEditBox* W );
	UBOOL EditBoxChar( struct FMenuEditBox* W, BYTE Key );
	UBOOL EditBoxRawKey( struct FMenuEditBox* W, FName PropName, BYTE Key );
	struct FMenuEditBox* TypingEditBox();

	// A paste (Engine's UnPaste.h; AMenuVirtualKeyboard.cpp): whether this menu has a text field that takes typing;
	// with Text, types it there.
	UBOOL PasteText( const TCHAR* Text );
	void MoveFocusAfterEdit();
	void BindingBoxSelect( struct FMenuBindingBox* W );
	void BindingBoxCancel( struct FMenuBindingBox* W );
	UBOOL BindingBoxKey( struct FMenuBindingBox* W, FName PropName, BYTE Key );
	void BindingBoxOnAnim( struct FMenuBindingBox* W, FName PropName );
	FString ViewportCommand( const FString& Cmd );
	FString KeyName( INT Key );
	FString KeyBinding( const FString& Name );
	void Rebind( const FString& Name, const FString& Alias );
	void ClearDuplicateKeys( struct FMenuBindingBox* W );
	UBOOL TryBindingKey( struct FMenuBindingBox* W, INT Key );
	UBOOL ScrollAreaAt( FLOAT X, FLOAT Y, struct FMenuScrollArea*& Area, FName& AreaName );
	UBOOL ScrollAreaKey( struct FMenuScrollArea* Area, FName AreaName, BYTE Key );

	// Per frame (AMenuTick.cpp).
	void UpdateHelpText( FLOAT DeltaTime );
	void DecoTextTick( FMenuDecoText* D, FLOAT DeltaTime );

	// Travel (AMenuTravel.cpp).
	void PrepareNewMenu( AMenu* NewMenu, const FString& InArgs );
	void OverlayMenu( AMenu* NewMenu, const FString& InArgs );
	void GotoMenu( AMenu* NewMenu, const FString& InArgs );
	void CallMenu( AMenu* NewMenu, const FString& InArgs );
	void CloseMenu();
