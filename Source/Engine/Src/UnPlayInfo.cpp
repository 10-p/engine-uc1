/*=============================================================================
	UnPlayInfo.cpp: PlayInfo native functions.
	Copyright 2002 Epic Games, Inc. All Rights Reserved.

	Revision history:
		* Created by Michel Comeau

	PlayInfo is a class that can handle modifying other classes properties
	defined as Config/GlobalConfig as a batch. It validates any new values
	sent its way with the property itself, except for strings. It can only
	handle simple types of values, like string, int, bool, byte, enum(?)
	and float. New Values are not modifying the handled classes defaults
	directly but in a batch when SaveSettings() is issued.

=============================================================================*/

#include "EnginePrivate.h"

IMPLEMENT_CLASS(UPlayInfo);

// native final function bool Clear()
void UPlayInfo::execClear( FFrame& Stack, RESULT_DECL )
{
	guardSlow(UPlayInfo::execClear);

	P_FINISH;

	Settings.Empty();
	Groups.Empty();
	InfoClasses.Empty();

	unguardexecSlow;
}

// native final function bool ReadSettings(class Class, optional bool bForceGlobal)
void UPlayInfo::execReadSettings( FFrame& Stack, RESULT_DECL )
{
	guardSlow(UPlayInfo::execReadSettings);
	P_GET_OBJECT(UClass,Class);
	P_GET_UBOOL_OPTX(bForceGlobal,0);
	P_FINISH;

	UC1_NOT_PORTED( 0x00144a60, TEXT("UPlayInfo::execReadSettings") );
	*(DWORD*)Result = 0;

	unguardexecSlow;
}

void UPlayInfo::execSaveSettings( FFrame& Stack, RESULT_DECL )
{
	guardSlow(UPlayInfo::execSaveSettings);
	P_FINISH;

	*(DWORD *)Result = 0;
	INT i;
	// For each item in the list
	for (i=0; i<Settings.Num(); i++)
	{
		// Copy the Value over
		UProperty *Prop = Settings(i).ThisProp;
		Prop->ImportText(*Settings(i).Value, (BYTE *) &Settings(i).OwnerClass->Defaults(Prop->Offset), PPF_Localized);
	}
	// Static Save our base classes
	for (i=0; i<InfoClasses.Num(); i++)
	{
		UClass *Cls = InfoClasses(i);
		UObject *Obj = (UObject *) &Cls->Defaults(0);
		Obj->SaveConfig();
	}
	unguardexecSlow;
}

void UPlayInfo::execStoreSetting( FFrame& Stack, RESULT_DECL )
{
	guardSlow(UPlayInfo::execStoreSetting);
	P_GET_INT(Index);
	P_GET_STR(NewVal);
	P_FINISH;
	FString DataRange;

	*(DWORD *)Result = 0;
	if (Index >= 0 && Index < Settings.Num())
	{
	INT i = Index;

		UProperty *Prop = Settings(i).ThisProp;
		// Checkboxes return "" when unchecked
		if (appStricmp(TEXT("check"), *Settings(i).RenderType) == 0 && appStricmp(*NewVal, TEXT("True")) != 0)
			NewVal = TEXT("False");

		if (Prop->IsA(UStrProperty::StaticClass()))	// Special Case for Strings
		{
			Settings(i).Value = NewVal;
			*(DWORD *)Result = 1;
		}
		else
		{
		TCHAR NewData[1024];
		FString Left, Temp, Right;

			if (appStricmp(TEXT("Text"), *Settings(i).RenderType) == 0)
			{
				// Check for Range Validation for Integers
				if (Prop->IsA(UIntProperty::StaticClass()))
				{
					// Do a numerical range validation
					if (DataRange.Split(TEXT(";"), &Left, &Temp))
					{
						if (Temp.Split(TEXT(":"), &Left, &Right))
						{
						int RngMin, RngMax, IntVal;

							IntVal = appAtoi(*NewVal);
							RngMin = appAtoi(*Left);
							RngMax = appAtoi(*Right);

							if (IntVal < RngMin)	IntVal = RngMin;
							if (IntVal > RngMax)	IntVal = RngMax;

							NewVal = NewVal.Printf(TEXT("%i"), IntVal);
						}
					}
				}

				// Check for Range Validation for Floats
				if (Prop->IsA(UFloatProperty::StaticClass()))
				{
					// Do a numerical range validation
					if (DataRange.Split(TEXT(";"), &Left, &Temp))
					{
						if (Temp.Split(TEXT(":"), &Left, &Right))
						{
						FLOAT RngMin, RngMax, FltVal;

							FltVal = appAtof(*NewVal);
							RngMin = appAtof(*Left);
							RngMax = appAtof(*Right);

							if (FltVal < RngMin)	FltVal = RngMin;
							if (FltVal > RngMax)	FltVal = RngMax;

							NewVal = NewVal.Printf(TEXT("%f"), FltVal);
						}
					}
				}
			}

			if (Prop->ImportText(*NewVal, (BYTE *) NewData, PPF_Localized) != NULL)
			{
				// Re-export value to Settings(i).Value
				TCHAR	TempStr[1024]=TEXT("");

				// HACK: I dont want to change defaults unless the PlayInfo is fully accepted with SaveSettings()
				BYTE *HackOffset = (BYTE *)NewData - Prop->Offset;
				if (Prop->ExportText(0, TempStr, HackOffset, HackOffset, PPF_Localized))
				{
					Settings(i).Value = TempStr;
					*(DWORD *)Result = 1;
				}
			}
			else
				debugf(NAME_Log, TEXT("Invalid value for '%s': %s"), Prop->GetName(), *Settings(i).Value);
		}
	}
	else
		debugf(NAME_Log, TEXT("Invalid Setting Index : %d"), Index);

	unguardexecSlow;
}

// TODO : Allow for Setting name to contain or not contain class name.
void UPlayInfo::execFindIndex( FFrame& Stack, RESULT_DECL )
{
	guardSlow(UPlayInfo::execFindIndex);

	P_GET_STR(SettingName);
	P_FINISH;

	INT i;
	for (i = 0; i<Settings.Num(); i++)
		if (appStrcmp(*Settings(i).SettingName, *SettingName) == 0)
			break;

	*(INT *)Result = (i < Settings.Num()) ? i : INDEX_NONE;
	unguardexecSlow;
}

void UPlayInfo::execSplitStringToArray( FFrame& Stack, RESULT_DECL )
{
	guardSlow(UPlayInfo::execSplitStringToArray);

	P_GET_TARRAY_REF(AStr, FString);
	P_GET_STR(Src);
	P_GET_STR(Div);
	P_FINISH;

	AStr->Empty();
	Split(*AStr, Src, *Div);

	unguardexecSlow;
}

void UPlayInfo::Split(TArray<FString>& OutA, const FString& Src, const TCHAR *SplitText)
{
FString Txt = Src;
INT l = appStrlen(SplitText);

	OutA.Empty();
	while (Txt.Len() > 0 && l>0)
	{
	INT pos;

		pos = Txt.InStr(SplitText);
		if (pos >= 0)
		{
			new(OutA) FString(Txt.Left(pos));
			Txt = Txt.Mid(pos+l);
		}
		else
		{
			new(OutA) FString(Txt);
			Txt.Empty();
		}
	}
}

