/*=============================================================================
	AMenuVirtualKeyboard.cpp: the native of the on-screen keyboard that edits a MenuEditBox. Selecting an edit box
	spawns the keyboard and hands it the box (AMenuBase::EditBoxSelect).
=============================================================================*/

#include "AMenuPrivate.h"

// native function UpdateEditBox(): copies the keyboard's text to the edit box it was opened for (TU 0x0020b630).
void AMenuVirtualKeyboard::execUpdateEditBox( FFrame& Stack, RESULT_DECL )
{
	guard(AMenuVirtualKeyboard::execUpdateEditBox);
	P_FINISH;
	FMenuEditBox* EditBox = (FMenuEditBox*)pEditBox;
	if( EditBox )
	{
		EditBox->Blurred.Text = InputText.Text;
		EditBox->Focused.Text = InputText.Text;
	}
	unguardexec;
}
