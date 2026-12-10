//=============================================================================
// UManifest: UC1's save-game manifest, one FManifestEntry per saved game.
//=============================================================================

#include "EnginePrivate.h"

void UManifest::AddEntry(const FString& gameName)
{
    check(FindEntry(gameName) < 0);

    INT i;
    for (i=0; i<ManifestEntries.Num(); i++)
        if (ManifestEntries(i).GameName == TEXT(""))
            break;

    if (i == ManifestEntries.Num())
        i = ManifestEntries.AddZeroed();

    ManifestEntries(i).GameName = gameName;

    check(FindEntry(gameName) >= 0);
}

INT UManifest::FindEntry(const FString& gameName)
{
    for (INT i=0; i<ManifestEntries.Num(); i++)
        if (ManifestEntries(i).GameName == gameName)
            return i;
    return INDEX_NONE;
}

void UManifest::RemoveEntry(INT index)
{
    check(ManifestEntries(index).GameName != TEXT(""));
    ManifestEntries(index).GameName = TEXT("");
}
