/*=============================================================================
	LinearReplay.h: replays UC1's linear-load streams (.lin) through the engine and rebuilds the archive members
	they hold.

	The Xbox launcher read the module archive xboxgame.umd through a recording: every byte the engine read, in
	reading order, with seeks only moving a fake position (Core/Inc/FFileManagerLinear.h over FFileManagerArc.h).
	This file manager serves the archive's members the same way, from common.lin during the entry phase (engine
	class load and construction) and from <Map>.lin during the map phase (UGameEngine::Init), so the engine's own
	reads tell where each recorded byte belongs. It records (member, position, length) for every read, writes each
	member's image with the bytes never read left zero, and stops at the first read whose bytes differ from the
	shipped archive's member (or from an earlier read of the same position).

	uc1-bin -linearreplay=<Map> -linearsrc=<dir of the .lin files> -linearumd=<dir of the shipped members>
	        -linearout=<output dir> [-linearmaplin=<the map's .lin, when not in -linearsrc>] [engine args]
=============================================================================*/

class FFileManagerLinearReplay : public FFileManager
{
public:
	// One directory entry of the archive.
	struct FItem
	{
		FString Name;		// As stored: System\Core.u, Maps\MenuLevel.ut2.
		INT     Offset, Size, Flags;
	};
	// What the replay knows of a member it read.
	struct FImage
	{
		TArray<BYTE> Data;			// Item size; bytes never read stay zero.
		TArray<BYTE> Written;		// One flag per byte.
		TArray<BYTE> Shipped;		// The shipped member's bytes, empty when the archive did not ship it.
		UBOOL        Touched;
		UBOOL        LoadedShipped;
		INT          BytesRead;
	};

	FFileManagerLinearReplay( FFileManager* InFM );

	// Reads the -linear* options; 0 when the command line asks for no replay.
	UBOOL Setup( const TCHAR* CmdLine );

	// Phases: the entry stream opens with the file manager (appInit), the map stream before UGameEngine::Init, and
	// EndInit ends it when Init returns.
	void BeginMapPhase();
	void EndInit();
	void Finish();
	void Abort( const TCHAR* Message );

	// Which of UEngine::Init's pending native classes the recording loads next (GPickNativeClassLoad).
	INT PickNativeClass( const TArray<UClass*>& Pending );
	UBOOL StreamMatches( INT Item, INT Offset, INT Length );

	// The reader of one member.
	class FReader : public FArchive
	{
	public:
		FReader( FFileManagerLinearReplay* InMgr, INT InItem );
		~FReader();
		INT Tell() { return Pos; }
		INT TotalSize();
		void Seek( INT InPos );
		void Serialize( void* V, INT Length );
		FFileManagerLinearReplay* Mgr;
		INT Item, Pos;
	};

	// FFileManager interface.
	void Init( UBOOL Startup );
	FArchive* CreateFileReader( const TCHAR* Filename, DWORD ReadFlags=0, FOutputDevice* Error=GNull );
	FArchive* CreateFileWriter( const TCHAR* Filename, DWORD WriteFlags=0, FOutputDevice* Error=GNull ) { return FM->CreateFileWriter( Filename, WriteFlags, Error ); }
	INT FileSize( const TCHAR* Filename );
	UBOOL Delete( const TCHAR* Filename, UBOOL RequireExists=0, UBOOL EvenReadOnly=0 ) { return FM->Delete( Filename, RequireExists, EvenReadOnly ); }
	UBOOL IsReadOnly( const TCHAR* Filename ) { return FM->IsReadOnly( Filename ); }
	DWORD Copy( const TCHAR* Dest, const TCHAR* Src, UBOOL Replace=1, UBOOL EvenIfReadOnly=0, UBOOL Attributes=0, DWORD Compress=FILECOPY_Normal, FCopyProgress* Progress=NULL ) { return FM->Copy( Dest, Src, Replace, EvenIfReadOnly, Attributes, Compress, Progress ); }
	UBOOL Move( const TCHAR* Dest, const TCHAR* Src, UBOOL Replace=1, UBOOL EvenIfReadOnly=0, UBOOL Attributes=0 ) { return FM->Move( Dest, Src, Replace, EvenIfReadOnly, Attributes ); }
	SQWORD GetGlobalTime( const TCHAR* Filename ) { return FM->GetGlobalTime( Filename ); }
	UBOOL SetGlobalTime( const TCHAR* Filename ) { return FM->SetGlobalTime( Filename ); }
	UBOOL MakeDirectory( const TCHAR* Path, UBOOL Tree=0 ) { return FM->MakeDirectory( Path, Tree ); }
	UBOOL DeleteDirectory( const TCHAR* Path, UBOOL RequireExists=0, UBOOL Tree=0 ) { return FM->DeleteDirectory( Path, RequireExists, Tree ); }
	TArray<FString> FindFiles( const TCHAR* Filename, UBOOL Files, UBOOL Directories );
	UBOOL SetDefaultDirectory( const TCHAR* Filename ) { return FM->SetDefaultDirectory( Filename ); }
	FString GetDefaultDirectory() { return FM->GetDefaultDirectory(); }
	FString ExpandPath( const TCHAR* Path ) { return FM->ExpandPath( Path ); }
	INT CompareFileTimes( const TCHAR* FileA, const TCHAR* FileB ) { return FM->CompareFileTimes( FileA, FileB ); }
	const TCHAR* CalcHomeDir() { return FM->CalcHomeDir(); }
	UBOOL IsCaseSensitive() const { return FM->IsCaseSensitive(); }
	const TCHAR* GetUserDir() { return FM->GetUserDir(); }

	FFileManager*  FM;
	UBOOL          Active;
	// Set before appInit, when no FString can be made yet.
	TCHAR          MapName[256], SrcDir[1024], UmdDir[1024], OutDir[1024], MapLin[1024];
	TCHAR          SavedCmdLine[4096];
	INT            Phase;			// 1 entry, 2 map, 3 finished.

	// The current stream (transport removed).
	FString        StreamName;
	TArray<BYTE>   Stream;
	INT            StreamPos, StreamEnd;
	FString        StreamURL;

	TArray<FItem>  Items;
	TArray<FImage> Images;

	// The reads, coalesced into runs: one line per run in reads.txt.
	FArchive*      ReadsLog;
	INT            RunItem, RunPos, RunEnd, RunStream;
	TArray<FString> PhaseReport;
	TArray<FReader*> Readers;		// The live member readers (a linker's loader, a lazy array's archive).
	INT            LazyLoads;
	INT            LastLazyItem, LastLazyAt;	// The last lazy array loaded from the recording.
	INT            ShippedDiffers;				// Lazy arrays whose recorded data the shipped member changed.
	INT            UncheckedFrom, UncheckedTo;	// The recording's range such an array occupies.

private:
	void OpenEntry();
	UBOOL LoadLazyFromStream();
	void OpenStream( const TCHAR* LinName );
	void CloseStream();
	void ReadEnvelope();
	BYTE   GetByte();
	INT    GetInt();
	INT    GetIndex();
	FString GetString();
	INT    Lookup( const TCHAR* Filename );
	void   Read( INT Item, INT Pos, BYTE* Dest, INT Length, FReader* Reader );
	void   FlushRun();
	void   Fail( INT Item, INT Pos, INT At, BYTE Expected, BYTE Got, const TCHAR* What, FReader* Reader );
	void   LoadShipped( INT Item );
	FString ItemPath( INT Item );
};

extern FFileManagerLinearReplay* GLinearReplay;
INT LinearReplayPickNativeClass( const TArray<UClass*>& Pending );

/*-----------------------------------------------------------------------------
	The End.
-----------------------------------------------------------------------------*/
