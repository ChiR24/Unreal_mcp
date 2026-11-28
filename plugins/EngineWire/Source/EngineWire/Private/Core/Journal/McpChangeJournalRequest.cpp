// Copyright (c) 2025 EngineWire Contributors
//
// The journal's request window: the request being served (BeginRequest/EndRequest, nested calls counted), and what
// that request itself touched (TouchedBy), for the reply funnel's write contracts.

#include "Core/Journal/McpChangeJournal.h"

#include "Core/Journal/McpChangeJournalState.h"

namespace McpChangeJournal
{
void BeginRequest(const FString& RequestId, const FString& Action)
{
    FJournalState& State = JournalState();
    if (State.RequestDepth++ == 0)
    {
        State.RequestId = RequestId;
        State.Action = Action;
        State.WarnUntil = State.Seq;
        State.RequestEvents.Reset();
    }
}

void EndRequest()
{
    FJournalState& State = JournalState();
    if (State.RequestDepth > 0 && --State.RequestDepth == 0)
    {
        State.RequestId.Reset();
        State.Action.Reset();
    }
}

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
