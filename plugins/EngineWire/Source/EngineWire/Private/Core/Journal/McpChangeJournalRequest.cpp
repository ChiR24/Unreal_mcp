// Copyright (c) 2025 EngineWire Contributors
//
// What a request itself touched (TouchedBy), for the reply funnel's write contracts. Touch (McpChangeJournal.cpp)
// records it under the request's id in every bracket the request opens; its reply forgets it (ForgetTouches).

#include "Core/Journal/McpChangeJournal.h"

#include "Core/Journal/McpChangeJournalState.h"

namespace McpChangeJournal
{
void TouchedBy(const FString& RequestId, TArray<FRequestTouch>& OutTouches)
{
    const FJournalState& State = JournalState();
    const TMap<FString, uint8>* Events = RequestId.IsEmpty() ? nullptr : State.RequestEvents.Find(RequestId);
    if (!Events)
    {
        return;
    }
    for (const FJournalEntry& Entry : State.Entries)
    {
        const uint8* Row = Events->Find(Entry.Path);
        if (!Row)
        {
            continue;
        }
        FRequestTouch& Touch = OutTouches.AddDefaulted_GetRef();
        Touch.Path = Entry.Path;
        Touch.Actor = Entry.Actor;
        Touch.bActor = Entry.bActor;
        Touch.bAdded = (*Row & JournalAdded) != 0;
        Touch.bModified = (*Row & JournalModified) != 0;
        Touch.bDeleted = (*Row & (JournalDeleted | JournalRemoved)) != 0;
        Touch.bSaved = (*Row & JournalSaved) != 0;
        Touch.bRenamed = (*Row & JournalRenamed) != 0;
    }
}

void ForgetTouches(const FString& RequestId)
{
    JournalState().RequestEvents.Remove(RequestId);
}
} // namespace McpChangeJournal
