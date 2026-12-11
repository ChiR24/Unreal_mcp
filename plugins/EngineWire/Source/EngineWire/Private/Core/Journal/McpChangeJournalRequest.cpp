// Copyright (c) 2025 EngineWire Contributors
//
// What the request being served itself touched (TouchedBy), for the reply funnel's write contracts. BeginRequest
// (McpChangeJournalClients.cpp) starts its record.

#include "Core/Journal/McpChangeJournal.h"

#include "Core/Journal/McpChangeJournalState.h"

namespace McpChangeJournal
{
void TouchedBy(const FString& RequestId, TArray<FRequestTouch>& OutTouches)
{
    const FJournalState& State = JournalState();
    if (RequestId.IsEmpty() || RequestId != State.RequestId || State.RequestEvents.Num() == 0)
    {
        return;
    }
    for (const FJournalEntry& Entry : State.Entries)
    {
        const uint8* Events = State.RequestEvents.Find(Entry.Path);
        if (!Events)
        {
            continue;
        }
        FRequestTouch& Touch = OutTouches.AddDefaulted_GetRef();
        Touch.Path = Entry.Path;
        Touch.Actor = Entry.Actor;
        Touch.bActor = Entry.bActor;
        Touch.bAdded = (*Events & JournalAdded) != 0;
        Touch.bModified = (*Events & JournalModified) != 0;
        Touch.bDeleted = (*Events & (JournalDeleted | JournalRemoved)) != 0;
        Touch.bSaved = (*Events & JournalSaved) != 0;
        Touch.bRenamed = (*Events & JournalRenamed) != 0;
    }
}
} // namespace McpChangeJournal
