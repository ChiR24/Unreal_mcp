// Copyright (c) 2025 EngineWire Contributors
//
// Which journal rows a request may be told of: changes_since and the reply's "user changed" warning leave out what lies
// outside a path-restricted caller's prefixes.

#include "Core/Journal/McpChangeJournalState.h"

#include "Foundation/McpCapabilityPrincipal.h"
#include "GameFramework/Actor.h"
#include "Misc/PackageName.h"

namespace McpChangeJournal
{
// A live actor by its level, a deleted one by the level its path names, an asset by its package, and a rename by both
// of its names: changes_since listed every row to every caller, so a caller held to /Game/TeamA read what TeamB changed.
bool CallerMaySee(const FJournalEntry& Entry)
{
    if (!McpCapabilityPrincipal::ActiveRequestIsPathRestricted())
    {
        return true;
    }
    if (!Entry.OldPath.IsEmpty() && !McpCapabilityPrincipal::ActiveRequestPermitsPath(FPackageName::ObjectPathToPackageName(Entry.OldPath)))
    {
        return false;
    }
    if (const AActor* Actor = Entry.Actor.Get())
    {
        return McpCapabilityPrincipal::ActiveRequestPermitsObject(Actor);
    }
    return McpCapabilityPrincipal::ActiveRequestPermitsPath(FPackageName::ObjectPathToPackageName(Entry.Path));
}
} // namespace McpChangeJournal
