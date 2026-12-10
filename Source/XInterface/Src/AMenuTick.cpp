/*=============================================================================
	AMenuTick.cpp: the per-frame update of a menu: fades, mouse repeat, help text, key queue, deco text typing and
	edit-box cursors.
=============================================================================*/

#include "AMenuPrivate.h"

// Shows the focused widget's help text: hidden, fading up, shown, fading down, hidden again, in a loop restarted
// by every focus change (TU 0x0020a610).
void AMenuBase::UpdateHelpText( FLOAT DeltaTime )
{
	APlayerController* PC = Cast<APlayerController>(Owner);
	if( !PC || !PC->Player )
		return;
	UConsole* Console = Cast<UConsole>(PC->Player->Console);
	if( !Console || Console->CurMenu != this )
		return;
	AMenuBase* D = GetMenuDefaults();
	FMenuActiveWidget* W = FocusWidget();
	if( HelpTextState == HTS_InitialHidden && W )
		HelpText.Text = W->HelpText;
	if( HelpTextState == HTS_Show && (!W || !W->HelpText.Len()) )
	{
		HelpTextStateDelays[HTS_Show] = D->HelpTextStateDelays[HTS_Show];
		HelpTextState = HTS_FadeDown;
	}
	HelpTextStateDelays[HelpTextState] -= DeltaTime;
	if( HelpTextStateDelays[HelpTextState] <= 0.f )
	{
		HelpTextStateDelays[HelpTextState] = D->HelpTextStateDelays[HelpTextState];
		HelpTextState = (HelpTextState + 1) % 5;
	}
	FLOAT Opacity;
	switch( HelpTextState )
	{
		case HTS_FadeUp:	Opacity = 1.f - HelpTextStateDelays[HTS_FadeUp] / D->HelpTextStateDelays[HTS_FadeUp];	break;
		case HTS_Show:		Opacity = 1.f;																			break;
		case HTS_FadeDown:	Opacity = HelpTextStateDelays[HTS_FadeDown] / D->HelpTextStateDelays[HTS_FadeDown];	break;
		default:			Opacity = 0.f;																			break;
	}
	if( Opacity >= 1e-8f )
	{
		HelpText.DrawColor.A = (BYTE)appFloor( D->HelpText.DrawColor.A * Opacity );
		HelpText.bHidden = 0;
	}
	else
		HelpText.bHidden = 1;
	if( !HelpText.Text.Len() )
		Opacity = 0.f;
	HelpTextOpacity = Opacity;
}

// Types a deco text one character per tick, feeds lines, loops at the end and blinks the cursor (TU 0x0020a4b0).
void AMenuBase::DecoTextTick( FMenuDecoText* D, FLOAT DeltaTime )
{
	if( D->bPaused || !D->TextName.Len() )
		return;
	if( !D->Text || D->Text->TextName != D->TextName )
		LayoutMenuDecoText( D );
	if( !D->Text || !D->Text->Rows.Num() )
		return;
	D->TickAccumulator += DeltaTime;
	const FString& Row = D->Text->Rows(D->CurrentRow);
	UBOOL AtEnd = Row.Len() <= D->CurrentColumn;
	UBOOL Typing = 1;
	if( D->CurrentRow < D->Text->Rows.Num() - 1 )
	{
		if( AtEnd )
		{
			if( D->TickAccumulator > D->TimePerLineFeed )
			{
				D->TickAccumulator = 0.f;
				D->CurrentColumn = 0;
				D->CurrentRow++;
			}
			Typing = 0;
		}
	}
	else if( AtEnd )
	{
		if( D->RowCount <= D->CurrentRow && D->TickAccumulator > D->TimePerLoopEnd )
		{
			D->TickAccumulator = 0.f;
			D->CurrentRow = 0;
			D->CurrentColumn = 0;
		}
		Typing = 0;
	}
	if( Typing )
	{
		if( D->TimePerCharacter == 0.f )
			D->CurrentColumn = Row.Len();
		else if( D->TickAccumulator > D->TimePerCharacter )
		{
			D->TickAccumulator = 0.f;
			D->CurrentColumn++;
		}
	}
	D->BlinkAccumulator += DeltaTime;
	if( AtEnd )
	{
		if( D->TimePerCursorBlink > 0.f && D->BlinkAccumulator > D->TimePerCursorBlink )
		{
			D->BlinkAccumulator = 0.f;
			D->bShowCursor = !D->bShowCursor;
		}
	}
	else
		D->bShowCursor = 1;
}

// TU 0x0020a7e0
UBOOL AMenuBase::Tick( FLOAT DeltaTime, enum ELevelTick TickType )
{
	guard(AMenuBase::Tick);
	const FMenuNames& N = MenuNames();
	ClickTime += DeltaTime;
	if( CrossFadeDir == MENU_TD_Out )
	{
		CrossFadeLevel -= DeltaTime * CrossFadeRate;
		if( CrossFadeLevel < 0.f )
		{
			CrossFadeLevel = 0.f;
			CrossFadeDir = MENU_TD_None;
		}
	}
	else if( CrossFadeDir == MENU_TD_In )
	{
		CrossFadeLevel += DeltaTime * CrossFadeRate;
		if( CrossFadeLevel > 1.f )
		{
			CrossFadeLevel = 1.f;
			CrossFadeDir = MENU_TD_None;
		}
	}
	if( ModulateDir == MENU_TD_Out )
	{
		ModulateLevel -= DeltaTime * ModulateRate;
		if( ModulateLevel < ModulateMin )
		{
			ModulateLevel = ModulateMin;
			ModulateDir = MENU_TD_None;
		}
	}
	else if( ModulateDir == MENU_TD_In )
	{
		ModulateLevel += DeltaTime * ModulateRate;
		if( ModulateLevel > 1.f )
		{
			ModulateLevel = 1.f;
			ModulateDir = MENU_TD_None;
		}
	}
	// A held mouse button repeats the click.
	if( MouseRepeatDelayCurrent > 0.f )
	{
		MouseRepeatDelayCurrent -= DeltaTime;
		if( !bAcceptInput || !bHasFocus )
			MouseRepeatDelayCurrent = 0.f;
		else if( MouseRepeatDelayCurrent < 0.f )
		{
			MouseRepeatDelayCurrent = MouseRepeatDelaySubsequent;
			if( FocusWidget() )
				Select( FocusWidget(), FocusStruct() );
		}
	}
	if( bHasFocus )
		UpdateHelpText( DeltaTime );
	if( KeyQueueTimeout > 0.f )
	{
		KeyQueueTimeout -= DeltaTime;
		if( KeyQueueTimeout < 0.f )
		{
			KeyQueueTimeout = 0.f;
			KeyQueue.Empty();
		}
	}
	for( TFieldIterator<UStructProperty> It(GetClass()); It; ++It )
	{
		if( It->Category == N.MenuDefault )
			continue;
		if( IsMenuClass( *It, N.MenuDecoText ) )
		{
			for( INT i=0; i<It->ArrayDim; i++ )
				DecoTextTick( (FMenuDecoText*)PropElement( (BYTE*)this, *It, i ), DeltaTime );
		}
		else if( IsMenuClass( *It, N.MenuEditBox ) )
		{
			// Every edit box blinks; only the focused one draws its cursor.
			for( INT i=0; i<It->ArrayDim; i++ )
			{
				FMenuEditBox* E = (FMenuEditBox*)PropElement( (BYTE*)this, *It, i );
				if( E->TimePerCursorBlink != 0.f )
				{
					E->BlinkAccumulator += DeltaTime;
					if( E->TimePerCursorBlink <= E->BlinkAccumulator )
					{
						E->BlinkAccumulator = 0.f;
						E->bShowCursor = !E->bShowCursor;
					}
				}
			}
		}
	}
	return Super::Tick( DeltaTime, TickType );
	unguard;
}
