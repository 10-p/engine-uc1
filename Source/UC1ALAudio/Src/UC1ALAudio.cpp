/*=============================================================================
	UC1ALAudio.cpp: package, and the cooked-data check commandlet.

	ucc-bin UC1ALAudio.UC1AudioCheck   (from System/, with the cooked Sounds/ and Music/
	beside it) loads Sounds/Everything.uc2cues and every wave bank index, decodes every
	wave with the code the device uses and checks it against the index (frames,
	channels, rate), resolves every cue to its waves and opens every music file.
	Parameters (optional):
	  PACKAGES=1   also load every .uax package of ../Sounds and look each Sound object's cue up
	               as RegisterSound does (upper-cased path name, then the language's
	               suffix first): a line per sound with no cue
=============================================================================*/

#include "UC1ALAudioPrivate.h"

IMPLEMENT_PACKAGE(UC1ALAudio);
IMPLEMENT_CLASS(UUC1AudioCheckCommandlet);

void UUC1AudioCheckCommandlet::StaticConstructor()
{
	guard(UUC1AudioCheckCommandlet::StaticConstructor);
	LogToStdout		= 1;
	IsClient		= 1;		// sounds are not for a server: a client loads them
	IsEditor		= 0;
	IsServer		= 0;
	LazyLoad		= 1;
	ShowErrorCount	= 0;
	unguard;
}

INT UUC1AudioCheckCommandlet::Main( const TCHAR* Parms )
{
	guard(UUC1AudioCheckCommandlet::Main);
	FString Dir = TEXT("../Sounds/");
	INT Failures = 0;
	FString Error;

	FUC2SoundBank Bank;
	if( !UC2LoadSoundBank( *(Dir + TEXT("Everything.uc2cues")), Bank, Error ) )
	{
		GWarn->Logf( TEXT("FAIL cue table: %s"), *Error );
		return 1;
	}
	GWarn->Logf( TEXT("cue table: %d cues, %d sounds"), Bank.Cues.Num(), Bank.Sounds.Num() );

	// Every wave bank: the index, the pack, every wave decoded.
	TArray<FString> Files = GFileManager->FindFiles( *(Dir + TEXT("*.uc2wb")), 1, 0 );
	TArray<FUC2WaveBank*> Banks;
	INT Waves = 0, WavesOk = 0, Music = 0, MusicOk = 0;
	DOUBLE Seconds = 0.0;
	for( INT f=0; f<Files.Num(); f++ )
	{
		FUC2WaveBank* WB = new FUC2WaveBank;
		if( !UC2LoadWaveBank( *(Dir + Files(f)), *WB, Error ) )
		{
			GWarn->Logf( TEXT("FAIL %s: %s"), *Files(f), *Error );
			Failures++;
			delete WB;
			continue;
		}
		WB->File = Files(f);
		Banks.AddItem( WB );
		if( !WB->bStream && !appLoadFileToArray( WB->Data, *(Dir + WB->DataFile) ) )
		{
			GWarn->Logf( TEXT("FAIL %s: cannot read %s"), *Files(f), *WB->DataFile );
			Failures++;
			continue;
		}
		for( INT i=0; i<WB->Waves.Num(); i++ )
		{
			FUC2Wave& W = WB->Waves(i);
			if( W.bMissing )
			{
				GWarn->Logf( TEXT("FAIL %s wave %d %s: missing"), *Files(f), i, *W.Name );
				Failures++;
				continue;
			}
			TArray<SWORD> Pcm;
			INT Channels = 0, Rate = 0;
			if( WB->bStream )
			{
				// A music wave: its own file, streamed to the end.
				Music++;
				TArray<BYTE> Data;
				FUC2VorbisStream Stream;
				if( !appLoadFileToArray( Data, *(Dir + W.DataFile) ) || !Stream.Open( Data, Error ) )
				{
					GWarn->Logf( TEXT("FAIL %s wave %d %s: %s does not open"), *Files(f), i, *W.Name, *W.DataFile );
					Failures++;
					continue;
				}
				Stream.Frames = W.Frames;
				SWORD Tmp[8192*2];
				INT Frames = 0, Got;
				while( (Got = Stream.Read( Tmp, 8192 )) > 0 )
					Frames += Got;
				if( Frames!=W.Frames || Stream.Channels!=W.Channels || Stream.Rate!=W.Rate )
				{
					GWarn->Logf( TEXT("FAIL %s wave %d %s: streams %d frames %d ch %d Hz, the index says %d frames %d ch %d Hz"), *Files(f), i,
						*W.Name, Frames, Stream.Channels, Stream.Rate, W.Frames, W.Channels, W.Rate );
					Failures++;
					continue;
				}
				Seconds += (DOUBLE)Frames / W.Rate;
				MusicOk++;
				continue;
			}
			Waves++;
			if( W.Offset<0 || W.Size<=0 || W.Offset+W.Size>WB->Data.Num()
			 || !UC2DecodeVorbis( &WB->Data(W.Offset), W.Size, Pcm, Channels, Rate, Error, W.Frames ) )
			{
				GWarn->Logf( TEXT("FAIL %s wave %d %s: does not decode (%s)"), *Files(f), i, *W.Name, *Error );
				Failures++;
				continue;
			}
			INT Frames = Channels ? Pcm.Num()/Channels : 0;
			if( Frames!=W.Frames || Channels!=W.Channels || Rate!=W.Rate )
			{
				GWarn->Logf( TEXT("FAIL %s wave %d %s: decodes to %d frames %d ch %d Hz, the index says %d frames %d ch %d Hz"), *Files(f), i,
					*W.Name, Frames, Channels, Rate, W.Frames, W.Channels, W.Rate );
				Failures++;
				continue;
			}
			Seconds += (DOUBLE)Frames / W.Rate;
			WavesOk++;
		}
		WB->Data.Empty();
	}
	GWarn->Logf( TEXT("wave banks: %d; waves: %d of %d decode to their index's length; music: %d of %d stream to their end; %.0f s of sound"),
		Banks.Num(), WavesOk, Waves, MusicOk, Music, Seconds );

	// Every cue to its waves.
	INT CuesOk = 0;
	for( INT c=0; c<Bank.Cues.Num(); c++ )
	{
		FUC2Cue& Cue = Bank.Cues(c);
		UBOOL bOk = Cue.Sounds.Num()>0;
		for( INT s=0; s<Cue.Sounds.Num() && bOk; s++ )
		{
			FUC2Sound& Snd = Bank.Sounds(Cue.Sounds(s));
			for( INT t=0; t<Snd.Tracks.Num() && bOk; t++ )
				for( INT v=0; v<Snd.Tracks(t).Variations.Num() && bOk; v++ )
				{
					FUC2Variation& V = Snd.Tracks(t).Variations(v);
					UBOOL bFound = 0;
					for( INT b=0; b<Banks.Num() && !bFound; b++ )
						bFound = Banks(b)->Name==V.BankName && V.Entry>=0 && V.Entry<Banks(b)->Waves.Num() && !Banks(b)->Waves(V.Entry).bMissing;
					bOk = bFound;
				}
		}
		if( bOk )
			CuesOk++;
		else
		{
			GWarn->Logf( TEXT("FAIL cue %s: a wave it plays is not in the cooked banks"), *Cue.Name );
			Failures++;
		}
	}
	GWarn->Logf( TEXT("cues: %d of %d resolve to cooked waves"), CuesOk, Bank.Cues.Num() );

	// Every Sound object of the sound packages, looked up as RegisterSound does.
	if( ParseParam( Parms, TEXT("PACKAGES") ) || appStrfind( Parms, TEXT("PACKAGES=1") ) )
	{
		FString Lang = UObject::GetLanguage();
		FString Suffix = Lang.Locs()==TEXT("int") ? FString() : FString(TEXT("_")) + Lang.Caps();
		TArray<FString> Packages = GFileManager->FindFiles( *(Dir + TEXT("*.uax")), 1, 0 );
		INT Sounds = 0, WithCue = 0;
		for( INT p=0; p<Packages.Num(); p++ )
		{
			FString Name = Packages(p).Left( Packages(p).Len()-4 );
			UObject* Pkg = LoadPackage( NULL, *Name, LOAD_NoWarn );
			if( !Pkg )
				continue;
			for( TObjectIterator<USound> It; It; ++It )
			{
				if( !It->IsIn( Pkg ) || It->GetClass()!=USound::StaticClass() )
					continue;
				Sounds++;
				FString Path = FString(It->GetPathName()).Caps();
				const INT* Cue = Suffix.Len() ? Bank.CueIndex.Find( Path + Suffix ) : NULL;
				if( !Cue )
					Cue = Bank.CueIndex.Find( Path );
				if( Cue )
					WithCue++;
				else
					GWarn->Logf( TEXT("no cue: %s"), *Path );
			}
		}
		GWarn->Logf( TEXT("sound objects of ../Sounds/*.uax: %d, %d with a cue in language %s"), Sounds, WithCue, *Lang );
	}

	for( INT b=0; b<Banks.Num(); b++ )
		delete Banks(b);
	GWarn->Logf( TEXT("%s: %d failures"), Failures ? TEXT("FAIL") : TEXT("PASS"), Failures );
	return Failures ? 1 : 0;
	unguard;
}

/*-----------------------------------------------------------------------------
	The End.
-----------------------------------------------------------------------------*/
