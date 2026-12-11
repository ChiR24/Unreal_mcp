// Copyright (c) 2025 EngineWire Contributors
//
// What a request itself touched (TouchedBy), for the reply funnel's write contracts. Touch (McpChangeJournal.cpp)
// records it under the request's id in every bracket the request opens, apart from the bounded entries, so a request
// that touches more rows than the journal keeps still counts each; its reply forgets it (ForgetTouches).

#include "Core/Journal/McpChangeJournal.h"

#include "Core/Journal/McpChangeJournalState.h"

namespace McpChangeJournal
{
void TouchedBy(const FString& RequestId, TArray<FRequestTouch>& OutTouches)
{
    const FJournalState& State = JournalState();
    const TMap<FString, FRequestRow>* Rows = RequestId.IsEmpty() ? nullptr : State.RequestEvents.Find(RequestId);
    if (!Rows)
    {
        return;
    }
    for (const TPair<FString, FRequestRow>& Pair : *Rows)
    {
        const uint8 Events = Pair.Value.Events;
        FRequestTouch& Touch = OutTouches.AddDefaulted_GetRef();
        Touch.Path = Pair.Key;
        Touch.Actor = Pair.Value.Actor;
        Touch.bActor = Pair.Value.bActor;
        Touch.bAdded = (Events & JournalAdded) != 0;
        Touch.bModified = (Events & JournalModified) != 0;
        Touch.bDeleted = (Events & (JournalDeleted | JournalRemoved)) != 0;
        Touch.bSaved = (Events & JournalSaved) != 0;
        Touch.bRenamed = (Events & JournalRenamed) != 0;
    }
}

void ForgetTouches(const FString& RequestId)
{
    JournalState().RequestEvents.Remove(RequestId);
}
} // namespace McpChangeJournal
