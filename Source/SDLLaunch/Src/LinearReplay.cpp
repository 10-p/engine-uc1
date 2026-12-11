/*=============================================================================
	LinearReplay.cpp: replays UC1's linear-load streams (.lin) through the engine and rebuilds the archive members
	they hold (LinearReplay.h).
=============================================================================*/

#include "Engine.h"
#include "UnLinker.h"
#include "LinearReplay.h"
#include "zlib.h"
#if __linux__ && !defined(__ANDROID__)
#include <execinfo.h>
#include <unistd.h>
#endif

extern TCHAR GCmdLine[4096];

FFileManagerLinearReplay* GLinearReplay = NULL;

// The trailer and the recording's markers (Core/Inc/FFileManagerArc.h, FFileManagerLinear.h).
enum { REPLAY_ARCHIVE_MAGIC = 0x9fe3c5a3 };
enum { REPLAY_LINEAR_CLOSE = 0xB3 };
enum { REPLAY_BLOCK = 0x4000 };

// Epic's compressed file (Core/Inc/FFileManagerXbox.h): blocks of u32 uncompressed size (at most 0x4000), u32
// compressed size and the zlib data. Returns 0 when Data is not one.
static UBOOL InflateBlocks( const TArray<BYTE>& Data, TArray<BYTE>& Out )
{
	Out.Empty();
	INT o = 0;
	while( o < Data.Num() )
	{
		if( o + 8 > Data.Num() )
			return 0;
		DWORD USize = *(DWORD*)&Data(o), CSize = *(DWORD*)&Data(o+4);
		if( USize == 0 || USize > REPLAY_BLOCK || CSize == 0 || o + 8 + (INT)CSize > Data.Num() || Data(o+8) != 0x78 )
			return 0;
		INT At = Out.Add( USize );
		uLongf DestLen = USize;
		if( uncompress( &Out(At), &DestLen, &Data(o+8), CSize ) != Z_OK || DestLen != USize )
			return 0;
		o += 8 + CSize;
	}
	return 1;
}

// The archive's name of a file the engine opens (FFileManagerArc.h's ToArcFilename): ..\Maps\X.ut2 is Maps\X.ut2,
// a bare name is in System.
static FString ToArcName( const TCHAR* Filename )
{
	if( Filename[0]=='.' && Filename[1]=='.' && (Filename[2]=='\\' || Filename[2]=='/') )
		return FString( Filename + 3 );
	return FString( TEXT("System\\") ) + Filename;
}

static UBOOL SameArcName( const TCHAR* A, const TCHAR* B )
{
	for( ; *A || *B; A++, B++ )
	{
		TCHAR a = *A=='/' ? '\\' : appToUpper(*A);
		TCHAR b = *B=='/' ? '\\' : appToUpper(*B);
		if( a != b )
			return 0;
	}
	return 1;
}

// Wildcard test with FFileManagerArc's normalisation (case and separators).
static UBOOL ArcWildcard( const TCHAR* Pattern, const TCHAR* String )
{
	for( ; *Pattern!='*'; String++, Pattern++ )
	{
		TCHAR p = *Pattern=='/' ? '\\' : appToUpper(*Pattern);
		TCHAR s = *String=='/' ? '\\' : appToUpper(*String);
		if( p != s )
			return 0;
		if( *Pattern==0 )
			return 1;
	}
	do
		if( ArcWildcard( Pattern+1, String ) )
			return 1;
	while( *String++ );
	return 0;
}

FFileManagerLinearReplay::FFileManagerLinearReplay( FFileManager* InFM )
:	FM( InFM ), Active( 0 ), Phase( 0 ), StreamPos( 0 ), StreamEnd( 0 ), ReadsLog( NULL ),
	RunItem( INDEX_NONE ), RunPos( 0 ), RunEnd( 0 ), RunStream( 0 ), LazyLoads( 0 ), LastLazyItem( INDEX_NONE ), LastLazyAt( 0 ),
	ShippedDiffers( 0 ), UncheckedFrom( 0 ), UncheckedTo( 0 )
{}

UBOOL FFileManagerLinearReplay::Setup( const TCHAR* CmdLine )
{
	MapName[0] = SrcDir[0] = UmdDir[0] = OutDir[0] = SavedCmdLine[0] = 0;
	if( !Parse( CmdLine, TEXT("-LINEARREPLAY="), MapName, ARRAY_COUNT(MapName) ) )
		return 0;
	Parse( CmdLine, TEXT("-LINEARSRC="), SrcDir, ARRAY_COUNT(SrcDir) );
	Parse( CmdLine, TEXT("-LINEARUMD="), UmdDir, ARRAY_COUNT(UmdDir) );
	Parse( CmdLine, TEXT("-LINEAROUT="), OutDir, ARRAY_COUNT(OutDir) );
	MapLin[0] = 0;
	Parse( CmdLine, TEXT("-LINEARMAPLIN="), MapLin, ARRAY_COUNT(MapLin) );
	if( !SrcDir[0] || !OutDir[0] )
	{
		printf( "linear replay: -linearsrc= and -linearout= are required\n" );
		return 0;
	}
	Active = 1;
	return 1;
}

FString FFileManagerLinearReplay::ItemPath( INT Item )
{
	FString Path = Items(Item).Name;
	for( INT i=0; i<Path.Len(); i++ )
		if( (*Path)[i]=='\\' )
			((TCHAR*)*Path)[i] = '/';
	return Path;
}

BYTE FFileManagerLinearReplay::GetByte()
{
	if( StreamPos >= StreamEnd )
		appErrorf( TEXT("Linear replay: %s ends inside its envelope"), *StreamName );
	return Stream(StreamPos++);
}

INT FFileManagerLinearReplay::GetInt()
{
	INT V = 0;
	for( INT i=0; i<4; i++ )
		V |= (INT)GetByte() << (8*i);
	return V;
}

INT FFileManagerLinearReplay::GetIndex()
{
	BYTE B0 = GetByte();
	INT V = 0;
	if( B0 & 0x40 )
	{
		BYTE B1 = GetByte();
		if( B1 & 0x80 )
		{
			BYTE B2 = GetByte();
			if( B2 & 0x80 )
			{
				BYTE B3 = GetByte();
				if( B3 & 0x80 )
				{
					BYTE B4 = GetByte();
					V = B4;
				}
				V = (V << 7) + (B3 & 0x7f);
			}
			V = (V << 7) + (B2 & 0x7f);
		}
		V = (V << 7) + (B1 & 0x7f);
	}
	V = (V << 6) + (B0 & 0x3f);
	return (B0 & 0x80) ? -V : V;
}

FString FFileManagerLinearReplay::GetString()
{
	INT Num = GetIndex();
	FString S;
	if( Num > 0 )
	{
		for( INT i=0; i<Num; i++ )
		{
			TCHAR C = GetByte();
			if( C )
				S += FString::Printf( TEXT("%c"), C );
		}
	}
	else if( Num < 0 )
	{
		for( INT i=0; i<-Num; i++ )
		{
			TCHAR C = GetByte();
			C |= (TCHAR)GetByte() << 8;
			if( C )
				S += FString::Printf( TEXT("%c"), C );
		}
	}
	return S;
}

// Opens a recording: the transport removed, then the envelope (the archive's size and the URL being loaded) and
// the archive's trailer and directory, which FFileManagerArc::Init reads first.
void FFileManagerLinearReplay::OpenStream( const TCHAR* LinName )
{
	StreamName = (LinName[0]=='/') ? FString(LinName) : FString(SrcDir) * LinName;
	TArray<BYTE> Raw;
	if( !appLoadFileToArray( Raw, *StreamName, FM ) )
		appErrorf( TEXT("Linear replay: can't read %s"), *StreamName );
	if( !InflateBlocks( Raw, Stream ) )
		Stream = Raw;
	StreamPos = 0;
	StreamEnd = Stream.Num();
	if( StreamEnd && Stream(StreamEnd-1)==REPLAY_LINEAR_CLOSE )
		StreamEnd--;
	ReadEnvelope();
	debugf( TEXT("Linear replay: %s, %i recorded bytes, URL %s, members from %i"), *StreamName, Stream.Num(), *StreamURL, StreamPos );
	new(PhaseReport)FString( FString::Printf( TEXT("phase %i: %s url=%s recorded=%i envelope=%i"), Phase, LinName, *StreamURL, StreamEnd, StreamPos ) );

	// The URL replaces the command line's first word, as the launcher's HandleLinearURL does.
	TCHAR Temp[4096];
	appStrcpy( Temp, *StreamURL );
	if( appStrchr( GCmdLine, ' ' ) )
		appStrcat( Temp, appStrchr( GCmdLine, ' ' ) );
	appStrcpy( GCmdLine, Temp );
}

void FFileManagerLinearReplay::ReadEnvelope()
{
	INT FakeSize = GetInt();
	StreamURL = GetString();
	INT Magic = GetInt(), TableOffset = GetInt(), Size = GetInt(), Ver = GetInt(), Crc = GetInt();
	if( (DWORD)Magic != REPLAY_ARCHIVE_MAGIC || Size != FakeSize )
		appErrorf( TEXT("Linear replay: %s has no archive trailer after its envelope (magic %08x, size %i/%i)"), *StreamName, Magic, Size, FakeSize );
	INT Num = GetIndex();
	UBOOL First = Items.Num()==0;
	if( !First && Num != Items.Num() )
		appErrorf( TEXT("Linear replay: %s lists %i members, the first stream %i"), *StreamName, Num, Items.Num() );
	for( INT i=0; i<Num; i++ )
	{
		FString Name = GetString();
		INT Offset = GetInt(), Size = GetInt(), Flags = GetInt();
		if( First )
		{
			FItem* I = new(Items)FItem;
			I->Name   = Name;
			I->Offset = Offset;
			I->Size   = Size;
			I->Flags  = Flags;
		}
		// Every recording carries the same archive.
		else if( Name != Items(i).Name || Size != Items(i).Size )
			appErrorf( TEXT("Linear replay: %s's member %i is %s, the first stream's %s"), *StreamName, i, *Name, *Items(i).Name );
	}
	if( First )
		Images.AddZeroed( Items.Num() );
	(void)TableOffset; (void)Ver; (void)Crc;
}

void FFileManagerLinearReplay::CloseStream()
{
	FlushRun();
	new(PhaseReport)FString( FString::Printf( TEXT("phase %i: %s consumed %i of %i bytes%s; %i lazy arrays loaded where the recording has them, %i of them with data the shipped member changed"), Phase, *StreamName, StreamPos, StreamEnd,
		StreamPos==StreamEnd ? TEXT("") : TEXT(" (NOT ALL)"), LazyLoads, ShippedDiffers ) );
	ShippedDiffers = 0;
	LazyLoads = 0;
	debugf( TEXT("Linear replay: %s consumed %i of %i bytes"), *StreamName, StreamPos, StreamEnd );
}

INT FFileManagerLinearReplay::Lookup( const TCHAR* Filename )
{
	if( !Active || Phase<1 || Phase>2 )
		return INDEX_NONE;
	OpenEntry();
	if( !Items.Num() )
		return INDEX_NONE;
	FString Find = ToArcName( Filename );
	for( INT i=0; i<Items.Num(); i++ )
		if( SameArcName( *Find, *Items(i).Name ) )
			return i;
	return INDEX_NONE;
}

void FFileManagerLinearReplay::Init( UBOOL Startup )
{
	FM->Init( Startup );
	if( Active && Phase==0 )
	{
		// The entry recording opens at the first question about the archive, once names and the log are up.
		Phase = 1;
		appStrcpy( SavedCmdLine, GCmdLine );
	}
}

void FFileManagerLinearReplay::OpenEntry()
{
	if( Phase==1 && !Stream.Num() && !StreamName.Len() && FName::GetInitialized() && GLog )
	{
		FM->MakeDirectory( OutDir, 1 );
		ReadsLog = FM->CreateFileWriter( *(FString(OutDir) * TEXT("reads.txt")) );
		OpenStream( TEXT("common.lin") );
	}
}

void FFileManagerLinearReplay::BeginMapPhase()
{
	guard(FFileManagerLinearReplay::BeginMapPhase);
	CloseStream();
	Phase = 2;
	appStrcpy( GCmdLine, SavedCmdLine );
	OpenStream( MapLin[0] ? MapLin : *(FString(MapName) + TEXT(".lin")) );
	unguard;
}

// UGameEngine::Init has returned, where UC1's launcher closes the map's recording: what the recording still holds are
// the lazy arrays the Xbox loaded last (texture mips), loaded here before the stream closes.
void FFileManagerLinearReplay::EndInit()
{
	guard(FFileManagerLinearReplay::EndInit);
	while( Phase == 2 && StreamPos < StreamEnd && LoadLazyFromStream() );
	if( Phase == 2 && StreamPos == StreamEnd )
		new(PhaseReport)FString( TEXT("phase 2: the recording is all read when UGameEngine::Init returns; the Xbox read on from the archive") );
	unguard;
}

void FFileManagerLinearReplay::LoadShipped( INT Item )
{
	FImage& Image = Images(Item);
	if( Image.LoadedShipped )
		return;
	Image.LoadedShipped = 1;
	if( UmdDir[0] )
	{
		FString Path = FString(UmdDir) * ItemPath( Item );
		if( FM->FileSize( *Path ) == Items(Item).Size )
			appLoadFileToArray( Image.Shipped, *Path, FM );
	}
}

void FFileManagerLinearReplay::FlushRun()
{
	if( RunItem != INDEX_NONE && ReadsLog )
	{
		FString Line = FString::Printf( TEXT("%i %i %s %i %i\n"), Phase, RunStream, *Items(RunItem).Name, RunPos, RunEnd - RunPos );
		ReadsLog->Serialize( (void*)appToAnsi(*Line), Line.Len() );
	}
	RunItem = INDEX_NONE;
}

void FFileManagerLinearReplay::Fail( INT Item, INT Pos, INT At, BYTE Expected, BYTE Got, const TCHAR* What, FReader* Reader )
{
	FlushRun();
	// The export of the member's package that holds the position, through the linker reading it.
	FString Where = TEXT("outside the package's exports (summary or tables)");
	TArray<UObject*> Loaders = UObject::GetLoaderList();
	for( INT i=0; i<Loaders.Num(); i++ )
	{
		ULinkerLoad* Linker = (ULinkerLoad*)Loaders(i);
		if( Linker->Loader != Reader )
			continue;
		for( INT j=0; j<Linker->ExportMap.Num(); j++ )
		{
			FObjectExport& E = Linker->ExportMap(j);
			if( E.SerialSize && Pos >= E.SerialOffset && Pos < E.SerialOffset + E.SerialSize )
			{
				Where = FString::Printf( TEXT("export %i %s, +%i of %i"), j, *Linker->GetExportFullName(j), Pos - E.SerialOffset, E.SerialSize );
				break;
			}
		}
	}
	FString Message = FString::Printf( TEXT("Linear replay: %s at %s position %i (stream %s offset %i): %s, expected %02x, read %02x; %s"),
		What, *Items(Item).Name, Pos, *StreamName, At, What, Expected, Got, *Where );
	new(PhaseReport)FString( Message );
	Finish();
#if __linux__ && !defined(__ANDROID__)
	// The native call stack of the diverging read.
	void* Frames[64];
	INT Count = backtrace( Frames, ARRAY_COUNT(Frames) );
	fprintf( stderr, "Linear replay: call stack of the diverging read:\n" );
	backtrace_symbols_fd( Frames, Count, STDERR_FILENO );
#endif
	appErrorf( TEXT("%s"), *Message );
}

void FFileManagerLinearReplay::Abort( const TCHAR* Message )
{
	FlushRun();
	new(PhaseReport)FString( FString::Printf( TEXT("%s (stream offset %i)"), Message, StreamPos ) );
	Finish();
#if __linux__ && !defined(__ANDROID__)
	void* Frames[64];
	INT Count = backtrace( Frames, ARRAY_COUNT(Frames) );
	fprintf( stderr, "Linear replay: call stack:\n" );
	backtrace_symbols_fd( Frames, Count, STDERR_FILENO );
#endif
	appErrorf( TEXT("%s"), Message );
}

void FFileManagerLinearReplay::Read( INT Item, INT Pos, BYTE* Dest, INT Length, FReader* Reader )
{
	// Where the recording holds something else than this read: a lazy array the Xbox loaded here (a texture's mips
	// when it drew or precached it). Load those the recording shows first.
	LoadShipped( Item );
	while( StreamPos < StreamEnd && !(StreamPos >= UncheckedFrom && StreamPos < UncheckedTo) && Images(Item).Shipped.Num()
		&& Images(Item).Shipped(Pos) != Stream(StreamPos) && LoadLazyFromStream() );

	if( StreamPos == StreamEnd && Phase == 2 )
	{
		// The map's recording is all read: what the engine reads on, the Xbox read after linear loading, from
		// the archive itself.
		FlushRun();
		new(PhaseReport)FString( FString::Printf( TEXT("phase 2: the recording is all read; the engine reads on (%s at %i), as the Xbox did from the archive"), *Items(Item).Name, Pos ) );
		Finish();
		GLog->Flush();
		exit( 0 );
	}
	if( StreamPos + Length > StreamEnd )
	{
		FlushRun();
		FString Message = FString::Printf( TEXT("Linear replay: %s ended: the engine reads %i bytes of %s at %i beyond it"), *StreamName, Length, *Items(Item).Name, Pos );
		new(PhaseReport)FString( Message );
		Finish();
		appErrorf( TEXT("%s"), *Message );
	}
	FImage& Image = Images(Item);
	if( !Image.Touched )
	{
		Image.Touched = 1;
		Image.Data.AddZeroed( Items(Item).Size );
		Image.Written.AddZeroed( Items(Item).Size );
	}
	const BYTE* Src = &Stream(StreamPos);
	for( INT i=0; i<Length; i++ )
	{
		INT P = Pos + i;
		if( Image.Shipped.Num() && Image.Shipped(P) != Src[i] && !(StreamPos + i >= UncheckedFrom && StreamPos + i < UncheckedTo) )
			Fail( Item, P, StreamPos + i, Image.Shipped(P), Src[i], TEXT("the recording differs from the shipped member"), Reader );
		if( Image.Written(P) && Image.Data(P) != Src[i] )
			Fail( Item, P, StreamPos + i, Image.Data(P), Src[i], TEXT("a re-read differs from the first read"), Reader );
		if( !Image.Written(P) )
		{
			Image.Written(P) = 1;
			Image.BytesRead++;
		}
		Image.Data(P) = Src[i];
	}
	appMemcpy( Dest, Src, Length );

	// Coalesce with the previous read when it continues it.
	if( RunItem == Item && RunEnd == Pos && RunStream + (RunEnd - RunPos) == StreamPos )
		RunEnd += Length;
	else
	{
		FlushRun();
		RunItem = Item;
		RunPos = Pos;
		RunEnd = Pos + Length;
		RunStream = StreamPos;
	}
	StreamPos += Length;
}

void FFileManagerLinearReplay::Finish()
{
	if( Phase == 3 )
		return;
	if( Phase >= 1 )
		CloseStream();
	Phase = 3;

	// The images of the members the archive did not ship (the shipped ones the replay checked), and the holes report.
	FString Holes;
	for( INT i=0; i<Items.Num(); i++ )
	{
		FImage& Image = Images(i);
		if( !Image.Touched )
			continue;
		if( !Image.Shipped.Num() )
		{
			FString Path = FString(OutDir) * ItemPath( i );
			FString Dir = Path.Left( Path.InStr( TEXT("/"), 1 ) );
			FM->MakeDirectory( *Dir, 1 );
			appSaveArrayToFile( Image.Data, *Path, FM );
		}
		Holes += FString::Printf( TEXT("%s size=%i read=%i shipped=%s"), *Items(i).Name, Items(i).Size, Image.BytesRead, Image.Shipped.Num() ? TEXT("yes") : TEXT("no") );
		INT Start = INDEX_NONE, Count = 0;
		for( INT p=0; p<=Items(i).Size; p++ )
		{
			UBOOL Hole = p < Items(i).Size && !Image.Written(p);
			if( Hole && Start == INDEX_NONE )
				Start = p;
			else if( !Hole && Start != INDEX_NONE )
			{
				if( Count++ < 64 )
					Holes += FString::Printf( TEXT(" [%i,%i)"), Start, p );
				Start = INDEX_NONE;
			}
		}
		if( Count > 64 )
			Holes += FString::Printf( TEXT(" ... %i holes"), Count );
		Holes += TEXT("\n");
	}
	appSaveStringToFile( Holes, *(FString(OutDir) * TEXT("holes.txt")), FM );
	FString Summary;
	for( INT i=0; i<PhaseReport.Num(); i++ )
		Summary += PhaseReport(i) + TEXT("\n");
	appSaveStringToFile( Summary, *(FString(OutDir) * TEXT("summary.txt")), FM );
	if( ReadsLog )
	{
		ReadsLog->Close();
		delete ReadsLog;
		ReadsLog = NULL;
	}
	debugf( TEXT("Linear replay: written to %s"), OutDir );
}

FArchive* FFileManagerLinearReplay::CreateFileReader( const TCHAR* Filename, DWORD ReadFlags, FOutputDevice* Error )
{
	INT Item = Lookup( Filename );
	if( Item != INDEX_NONE )
		return new FReader( this, Item );
	return FM->CreateFileReader( Filename, ReadFlags, Error );
}

INT FFileManagerLinearReplay::FileSize( const TCHAR* Filename )
{
	INT Item = Lookup( Filename );
	return Item != INDEX_NONE ? Items(Item).Size : FM->FileSize( Filename );
}

// The files on disk and the archive's members the pattern matches (by name, as FindFiles answers).
TArray<FString> FFileManagerLinearReplay::FindFiles( const TCHAR* Filename, UBOOL Files, UBOOL Directories )
{
	TArray<FString> Result = FM->FindFiles( Filename, Files, Directories );
	if( Active && Phase>=1 && Phase<=2 && Files )
	{
		OpenEntry();
		FString Find = ToArcName( Filename );
		for( INT i=0; i<Items.Num(); i++ )
			if( ArcWildcard( *Find, *Items(i).Name ) )
			{
				FString Name = Items(i).Name;
				INT Slash = Name.InStr( TEXT("\\"), 1 );
				if( Slash >= 0 )
					Name = Name.Mid( Slash + 1 );
				UBOOL Found = 0;
				for( INT j=0; j<Result.Num() && !Found; j++ )
					Found = Result(j) == Name;
				if( !Found )
					new(Result)FString( Name );
			}
	}
	return Result;
}

FFileManagerLinearReplay::FReader::FReader( FFileManagerLinearReplay* InMgr, INT InItem )
:	Mgr( InMgr ), Item( InItem ), Pos( 0 )
{
	ArIsLoading = ArIsPersistent = 1;
	Mgr->Readers.AddItem( this );
}

FFileManagerLinearReplay::FReader::~FReader()
{
	Mgr->Readers.RemoveItem( this );
}

INT FFileManagerLinearReplay::FReader::TotalSize()
{
	return Mgr->Items(Item).Size;
}

void FFileManagerLinearReplay::FReader::Seek( INT InPos )
{
	if( InPos<0 || InPos>Mgr->Items(Item).Size )
		Mgr->Abort( *FString::Printf( TEXT("Linear replay: seek to %i in %s (%i bytes): what the engine read of it from the recording is not its data"),
			InPos, *Mgr->Items(Item).Name, Mgr->Items(Item).Size ) );
	Pos = InPos;
}

void FFileManagerLinearReplay::FReader::Serialize( void* V, INT Length )
{
	if( Length <= 0 )
		return;
	if( Pos + Length > Mgr->Items(Item).Size )
		Mgr->Abort( *FString::Printf( TEXT("Linear replay: read of %i bytes at %i beyond %s (%i bytes)"), Length, Pos, *Mgr->Items(Item).Name, Mgr->Items(Item).Size ) );
	if( Mgr->Phase < 1 || Mgr->Phase > 2 )
		appErrorf( TEXT("Linear replay: %s read at %i after the replay ended"), *Mgr->Items(Item).Name, Pos );
	Mgr->Read( Item, Pos, (BYTE*)V, Length, this );
	Pos += Length;
}

/*-----------------------------------------------------------------------------
	Lazy arrays the recording loads.
-----------------------------------------------------------------------------*/

// FLazyLoader keeps its archive and position to itself (ULinkerLoad is its friend).
struct FLazyPeek : public FLazyLoader
{
	static FArchive* Ar( FLazyLoader* L ) { return ((FLazyPeek*)L)->SavedAr; }
	static INT Pos( FLazyLoader* L ) { return ((FLazyPeek*)L)->SavedPos; }
};

// The length of a byte array serialised at Data(At): its compact count and the bytes; 0 when it does not fit.
static INT ByteArrayLength( const TArray<BYTE>& Data, INT At )
{
	INT p = At, V = 0, Shift = 6;
	if( p >= Data.Num() )
		return 0;
	BYTE B = Data(p++);
	V = B & 0x3f;
	UBOOL More = (B & 0x40) != 0;
	while( More && p < Data.Num() && Shift < 32 )
	{
		B = Data(p++);
		V |= (B & 0x7f) << Shift;
		Shift += 7;
		More = (B & 0x80) != 0;
	}
	if( V < 0 || p + V > Data.Num() )
		return 0;
	return p - At + V;
}

// The unloaded lazy array the recording reads next, loaded; 0 when none matches. Every lazy array of UC1's
// packages that the recordings hold is a byte array (texture mips), so a candidate matches when its whole count and
// data are the recording's next bytes. The longest match wins; at one length, a shipped member's array whose bytes
// are the recording's wins over one whose count only ends at its SeekPos (mips of one size look alike that way), then
// the one in the member and nearest after the last lazy array loaded, as a texture's mips are loaded together.
UBOOL FFileManagerLinearReplay::LoadLazyFromStream()
{
	guard(FFileManagerLinearReplay::LoadLazyFromStream);
	// By content first; then by structure alone, for a shipped member whose data differs from the recording's.
	for( INT ByStructure=0; ByStructure<2; ByStructure++ )
	{
	FLazyLoader* Best = NULL;
	INT BestLength = 0, BestItem = INDEX_NONE, BestAt = 0, BestDistance = MAXINT;
	UBOOL BestByContent = 0;
	TArray<UObject*> Loaders = UObject::GetLoaderList();
	for( INT i=0; i<Loaders.Num(); i++ )
	{
		ULinkerLoad* Linker = (ULinkerLoad*)Loaders(i);
		for( INT j=0; j<Linker->LazyLoaders.Num(); j++ )
		{
			FLazyLoader* Lazy = Linker->LazyLoaders(j);
			INT At = FLazyPeek::Pos( Lazy );
			if( At <= 0 )
				continue;
			// The lazy array reads through the linker, which reads through its loader.
			FArchive* Ar = FLazyPeek::Ar( Lazy );
			if( Ar == Linker )
				Ar = Linker->Loader;
			INT Item = INDEX_NONE;
			for( INT k=0; k<Readers.Num(); k++ )
				if( Readers(k) == Ar )
					Item = Readers(k)->Item;
			if( Item == INDEX_NONE )
				continue;
			LoadShipped( Item );
			const TArray<BYTE>& Shipped = Images(Item).Shipped;
			INT Length = 0;
			UBOOL ByContent = Shipped.Num() && !ByStructure;
			if( ByContent )
			{
				Length = ByteArrayLength( Shipped, At );
				if( !Length || StreamPos + Length > StreamEnd || appMemcmp( &Shipped(At), &Stream(StreamPos), Length ) )
					continue;
			}
			else
			{
				// The array's end is the SeekPos read just before it: the recording's next bytes must be a count that
				// ends there (a member the archive did not ship, or one whose recorded data the shipped one changed).
				FImage& Image = Images(Item);
				if( At < 4 || !Image.Touched || !Image.Written(At-4) || !Image.Written(At-1) )
					continue;
				INT SeekPos = *(INT*)&Image.Data(At-4);
				Length = ByteArrayLength( Stream, StreamPos );
				if( !Length || Length != SeekPos - At || StreamPos + Length > StreamEnd )
					continue;
			}
			INT Distance = (Item == LastLazyItem && At >= LastLazyAt) ? At - LastLazyAt : MAXINT - 1;
			if( Length > BestLength || (Length == BestLength && (ByContent > BestByContent
				|| (ByContent == BestByContent && Distance < BestDistance))) )
			{
				Best = Lazy;
				BestLength = Length;
				BestItem = Item;
				BestAt = At;
				BestDistance = Distance;
				BestByContent = ByContent;
			}
		}
	}
	if( !Best )
		continue;
	LazyLoads++;
	LastLazyItem = BestItem;
	LastLazyAt = BestAt;
	if( ByStructure && Images(BestItem).Shipped.Num() )
	{
		// The recording's data stands: it is what the archive the Xbox read held.
		ShippedDiffers++;
		debugf( TEXT("Linear replay: %s's lazy array at %i (%i bytes) differs from the shipped member; the recording's is kept"), *Items(BestItem).Name, BestAt, BestLength );
		UncheckedFrom = StreamPos;
		UncheckedTo = StreamPos + BestLength;
	}
	Best->Load();
	return 1;
	}
	return 0;
	unguard;
}

/*-----------------------------------------------------------------------------
	The order of UEngine::Init's native class loads.
-----------------------------------------------------------------------------*/

static ULinkerLoad* LinkerOf( UObject* Package )
{
	TArray<UObject*> Loaders = UObject::GetLoaderList();
	for( INT i=0; i<Loaders.Num(); i++ )
		if( ((ULinkerLoad*)Loaders(i))->LinkerRoot == Package )
			return (ULinkerLoad*)Loaders(i);
	return NULL;
}

static INT ClassExport( ULinkerLoad* Linker, UClass* Class )
{
	for( INT i=0; i<Linker->ExportMap.Num(); i++ )
	{
		FObjectExport& E = Linker->ExportMap(i);
		if( E.ObjectName==Class->GetFName() && E.ClassIndex==0 && E.PackageIndex==0 )
			return i;
	}
	return INDEX_NONE;
}

UBOOL FFileManagerLinearReplay::StreamMatches( INT Item, INT Offset, INT Length )
{
	LoadShipped( Item );
	const TArray<BYTE>& Shipped = Images(Item).Shipped;
	if( !Shipped.Num() || Offset + Length > Shipped.Num() || StreamPos + Length > StreamEnd )
		return 0;
	return appMemcmp( &Shipped(Offset), &Stream(StreamPos), Length )==0;
}

// The Xbox loaded its native classes in its own registration order; the recording shows which comes next: the one
// whose export (or whose package's header, for a package not opened yet) it reads next. Classes that read nothing
// (no package in the archive, or no export there) go first.
INT FFileManagerLinearReplay::PickNativeClass( const TArray<UClass*>& Pending )
{
	guard(FFileManagerLinearReplay::PickNativeClass);
	for( INT i=0; i<Pending.Num(); i++ )
	{
		UObject* Package = Pending(i)->GetOuter();
		INT Item = Lookup( *(FString(Package->GetName()) + TEXT(".u")) );
		if( Item==INDEX_NONE )
			return i;
		ULinkerLoad* Linker = LinkerOf( Package );
		if( Linker && ClassExport( Linker, Pending(i) )==INDEX_NONE )
			return i;
	}
	// A script package whose header comes next and that has no linker yet: open it, as a class lookup in it does
	// (the Xbox's own native classes include some with no export in their package).
	for( UBOOL Opened=1; Opened; )
	{
		Opened = 0;
		for( INT Item=0; Item<Items.Num(); Item++ )
		{
			FString Name = Items(Item).Name;
			if( Name.Left(7)!=TEXT("System\\") || Name.Right(2)!=TEXT(".u") )
				continue;
			FString PackageName = Name.Mid( 7, Name.Len() - 9 );
			UObject* Package = UObject::StaticFindObject( UPackage::StaticClass(), NULL, *PackageName );
			if( (!Package || !LinkerOf( Package )) && StreamMatches( Item, 0, 64 ) )
			{
				UObject::LoadPackage( NULL, *PackageName, LOAD_Verify|LOAD_NoWarn|LOAD_Quiet );
				Opened = 1;
				break;
			}
		}
	}
	if( !Pending.Num() )
		return INDEX_NONE;
	INT Best = INDEX_NONE, BestLength = 0;
	for( INT i=0; i<Pending.Num(); i++ )
	{
		UObject* Package = Pending(i)->GetOuter();
		ULinkerLoad* Linker = LinkerOf( Package );
		if( !Linker )
			continue;
		INT Export = ClassExport( Linker, Pending(i) );
		if( Export==INDEX_NONE )
			return i;
		// The export's bytes as far as the recording follows them (a load reads a dependency mid-way).
		FObjectExport& E = Linker->ExportMap(Export);
		INT Item = Lookup( *(FString(Package->GetName()) + TEXT(".u")) );
		LoadShipped( Item );
		const TArray<BYTE>& Shipped = Images(Item).Shipped;
		INT Length = 0;
		while( Length < E.SerialSize && StreamPos + Length < StreamEnd && E.SerialOffset + Length < Shipped.Num()
			&& Shipped(E.SerialOffset + Length)==Stream(StreamPos + Length) )
			Length++;
		if( Length > BestLength )
		{
			Best = i;
			BestLength = Length;
		}
	}
	if( Best != INDEX_NONE )
		return Best;
	debugf( NAME_Warning, TEXT("Linear replay: no pending native class matches the recording at %i; %i pending"), StreamPos, Pending.Num() );
	return 0;
	unguard;
}

INT LinearReplayPickNativeClass( const TArray<UClass*>& Pending )
{
	return GLinearReplay ? GLinearReplay->PickNativeClass( Pending ) : 0;
}

/*-----------------------------------------------------------------------------
	The End.
-----------------------------------------------------------------------------*/
