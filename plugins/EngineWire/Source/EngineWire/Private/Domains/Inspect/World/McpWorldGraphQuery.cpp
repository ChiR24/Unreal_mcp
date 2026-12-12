// Copyright (c) 2025 EngineWire Contributors
//
// inspect query_world (McpWorldGraph.h): the questions the graph answers, each timed. near, within and locate need
// only the object layer; room, route, rooms and areas build the nav layers first.

#include "Domains/Inspect/World/McpWorldGraphRows.h"
#include "Foundation/McpCapabilityPrincipal.h"

#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "GameFramework/Actor.h"
#include "HAL/PlatformTime.h"

namespace McpWorldGraph
{
bool Handle(UEngineWireSubsystem& Subsystem, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
            TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    UWorld* World = McpHandlerUtils::GetPlayOrEditorWorld();
    if (!World)
    {
        Subsystem.SendAutomationError(Socket, RequestId, TEXT("No level is open."), TEXT("NO_WORLD"));
        return true;
    }
    const double Start = FPlatformTime::Seconds();
    FGraph& Graph = FGraph::For(World);
    FQuery Q{Graph, Payload};
    Payload->TryGetStringField(TEXT("className"), Q.ClassName);
    Payload->TryGetStringField(TEXT("tag"), Q.Tag);
    Payload->TryGetStringField(TEXT("filter"), Q.Filter);
    Payload->TryGetBoolField(TEXT("withRooms"), Q.bRooms);
    FString Kind = TEXT("summary");
    Payload->TryGetStringField(TEXT("query"), Kind);
    const int32 Limit = FMath::Clamp(static_cast<int32>(GetJsonNumberField(Payload, TEXT("limit"), 25.0)), 1, 500);
    TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    FString Message, Code;
    auto Refuse = [&](const FString& Text, const TCHAR* InCode)
    {
        Subsystem.SendAutomationError(Socket, RequestId, Text, InCode);
        return true;
    };
    // Where a question starts: a named actor, else a point.
    auto Origin = [&](const TCHAR* NameField, const TCHAR* PointField, FVector& OutPoint, int32& OutIndex, FString& OutError)
    {
        FString Name;
        OutIndex = INDEX_NONE;
        if (Payload->TryGetStringField(NameField, Name) && !Name.IsEmpty())
        {
            const AActor* Actor = FindActorByNameInWorldForMcp(World, Name, true);
            OutIndex = Actor ? Graph.FindActor(Actor) : INDEX_NONE;
            if (OutIndex == INDEX_NONE)
            {
                OutError = FString::Printf(TEXT("No actor named '%s' in the level."), *Name);
                return false;
            }
            OutPoint = Graph.Objects[OutIndex].Box.GetCenter();
            return true;
        }
        if (!Payload->HasField(PointField))
        {
            OutError = FString::Printf(TEXT("Name an actor (%s) or give a point (%s)."), NameField, PointField);
            return false;
        }
        OutPoint = ExtractVectorField(Payload, PointField, FVector::ZeroVector);
        return true;
    };
    const bool bNeedsRooms = Q.bRooms || Kind == TEXT("room") || Kind == TEXT("route") || Kind == TEXT("rooms") || Kind == TEXT("areas");
    if (bNeedsRooms && !Graph.EnsureSpaces(Code, Message))
    {
        return Refuse(Message, *Code);
    }
    FVector Point;
    int32 Self = INDEX_NONE;
    FString Error;
    if (Kind == TEXT("near"))
    {
        if (!Origin(TEXT("actorName"), TEXT("point"), Point, Self, Error))
        {
            return Refuse(Error, TEXT("INVALID_ARGUMENT"));
        }
        const double Radius = GetJsonNumberField(Payload, TEXT("radius"), -1.0);
        TArray<TSharedPtr<FJsonValue>> Rows;
        int32 Found = 0;
        bool bSelfFound = false;
        for (const TPair<int32, double>& Hit : Graph.Near(Point, Radius, Limit + (Self != INDEX_NONE ? 1 : 0),
                                                          [&Q](const FObject& O) { return Q.Keep(O); }, &Found))
        {
            bSelfFound |= Hit.Key == Self;
            if (Hit.Key != Self && Rows.Num() < Limit)
            {
                Rows.Add(MakeShared<FJsonValueObject>(Q.Row(Hit.Key, Hit.Value)));
            }
        }
        Out->SetArrayField(TEXT("objects"), Rows);
        if (Radius >= 0.0)
        {
            // Within a radius every object is an answer: say how many there are when limit lists fewer.
            const int32 Matched = Found - (bSelfFound ? 1 : 0);
            Out->SetNumberField(TEXT("matched"), Matched);
            Out->SetBoolField(TEXT("truncated"), Rows.Num() < Matched);
        }
        Message = FString::Printf(TEXT("%d nearest object(s)%s."), Rows.Num(), Radius >= 0.0 ? *FString::Printf(TEXT(" within %.0f cm"), Radius) : TEXT(""));
    }
    else if (Kind == TEXT("within"))
    {
        const FVector Extent = ExtractVectorField(Payload, TEXT("extent"), FVector(-1.0)).GetAbs();
        if (!Payload->HasField(TEXT("point")) || !Payload->HasField(TEXT("extent")))
        {
            return Refuse(TEXT("within takes a box: point (its centre) and extent (half its size)."), TEXT("INVALID_ARGUMENT"));
        }
        TArray<int32> Hits = Graph.Within(FBox::BuildAABB(ExtractVectorField(Payload, TEXT("point"), FVector::ZeroVector), Extent),
                                          [&Q](const FObject& O) { return Q.Keep(O); });
        Out->SetNumberField(TEXT("matched"), Hits.Num());
        Out->SetBoolField(TEXT("truncated"), Hits.Num() > Limit);
        Hits.SetNum(FMath::Min(Hits.Num(), Limit));
        Out->SetArrayField(TEXT("objects"), Q.Rows(Hits));
        Message = FString::Printf(TEXT("%d object(s) overlap the box."), static_cast<int32>(Out->GetNumberField(TEXT("matched"))));
    }
    else if (Kind == TEXT("locate"))
    {
        if (!Origin(TEXT("actorName"), TEXT("point"), Point, Self, Error) || Self == INDEX_NONE)
        {
            return Refuse(Error.IsEmpty() ? TEXT("locate names an actor (actorName).") : Error, TEXT("INVALID_ARGUMENT"));
        }
        TArray<int32> OnTop, Inside;
        int32 Support = INDEX_NONE;
        Graph.Contacts(Self, OnTop, Support, Inside);
        if (Support != INDEX_NONE && !McpCapabilityPrincipal::ActiveRequestPermitsObject(Graph.Objects[Support].Actor.Get()))
        {
            Support = INDEX_NONE;
        }
        Out->SetObjectField(TEXT("object"), Q.Row(Self));
        if (Support != INDEX_NONE)
        {
            Out->SetObjectField(TEXT("restsOn"), Q.Row(Support));
        }
        const TArray<TSharedPtr<FJsonValue>> OnTopRows = Q.Rows(OnTop), HoldsRows = Q.Rows(Inside);
        Out->SetArrayField(TEXT("onTop"), OnTopRows);
        Out->SetArrayField(TEXT("holds"), HoldsRows);
        Message = FString::Printf(TEXT("%s: rests on %s, %d on top, holds %d."), *Graph.Objects[Self].Actor->GetActorLabel(),
                                  Support != INDEX_NONE ? *Graph.Objects[Support].Actor->GetActorLabel() : TEXT("nothing"), OnTopRows.Num(), HoldsRows.Num());
    }
    else if (Kind == TEXT("room"))
    {
        int32 Space = static_cast<int32>(GetJsonNumberField(Payload, TEXT("room"), -1.0));
        if (Space < 0)
        {
            if (!Origin(TEXT("actorName"), TEXT("point"), Point, Self, Error))
            {
                return Refuse(Error, TEXT("INVALID_ARGUMENT"));
            }
            Space = Self != INDEX_NONE ? Graph.SpaceOf(Self) : Graph.SpaceAt(Point);
        }
        if (!Graph.Layout.Spaces.IsValidIndex(Space))
        {
            return Refuse(TEXT("That is off the walkable map: no room holds it."), TEXT("NOT_IN_A_ROOM"));
        }
        TArray<int32> Members;
        for (int32 I = 0; I < Graph.Objects.Num(); ++I)
        {
            if (Graph.Objects[I].bLive && Q.Keep(Graph.Objects[I]) && Graph.SpaceOf(I) == Space)
            {
                Members.Add(I);
            }
        }
        Out->SetObjectField(TEXT("room"), SpaceRow(Graph, Space, Members.Num()));
        Members.SetNum(FMath::Min(Members.Num(), Limit));
        Out->SetArrayField(TEXT("objects"), Q.Rows(Members));
        Message = FString::Printf(TEXT("Room %d (%s) holds %d object(s)."), Space, Graph.Layout.Spaces[Space].bRoom ? TEXT("room") : TEXT("corridor"),
                                  static_cast<int32>(Out->GetObjectField(TEXT("room"))->GetNumberField(TEXT("objects"))));
    }
    else if (Kind == TEXT("route"))
    {
        FVector To;
        int32 ToIndex = INDEX_NONE;
        if (!Origin(TEXT("actorName"), TEXT("point"), Point, Self, Error) || !Origin(TEXT("toActor"), TEXT("toPoint"), To, ToIndex, Error))
        {
            return Refuse(Error, TEXT("INVALID_ARGUMENT"));
        }
        const int32 From = Self != INDEX_NONE ? Graph.SpaceOf(Self) : Graph.SpaceAt(Point);
        const int32 Goal = ToIndex != INDEX_NONE ? Graph.SpaceOf(ToIndex) : Graph.SpaceAt(To);
        TArray<int32> Spaces, Doors;
        double Cm = 0.0;
        if (!Graph.Route(From, Goal, Spaces, Doors, Cm))
        {
            return Refuse(From < 0 || Goal < 0 ? TEXT("One end is off the walkable map.") : TEXT("No walk joins the two rooms."), TEXT("NO_ROUTE"));
        }
        TArray<TSharedPtr<FJsonValue>> SpaceRows, DoorRows;
        for (const int32 S : Spaces)
        {
            SpaceRows.Add(MakeShared<FJsonValueObject>(SpaceRow(Graph, S, -1)));
        }
        for (const int32 D : Doors)
        {
            DoorRows.Add(MakeShared<FJsonValueArray>(Vec(Graph.Layout.Doors[D].Location)));
        }
        Out->SetArrayField(TEXT("rooms"), SpaceRows);
        Out->SetArrayField(TEXT("doors"), DoorRows);
        Out->SetNumberField(TEXT("metres"), FMath::RoundToDouble(Cm) / 100.0);
        Message = FString::Printf(TEXT("Through %d room(s) and %d door(s), about %.0f m."), Spaces.Num(), Doors.Num(), Cm / 100.0);
    }
    else if (Kind == TEXT("rooms") || Kind == TEXT("areas"))
    {
        Message = ListSpaces(Q, Kind, Limit, Out);
    }
    else if (Kind != TEXT("summary"))
    {
        return Refuse(FString::Printf(TEXT("Unknown query '%s'."), *Kind), TEXT("INVALID_ARGUMENT"));
    }
    const FString Summary = AddLayersAndTiming(Graph, Start, Out);
    if (Kind == TEXT("summary"))
    {
        Message = Summary;
    }
    Subsystem.SendAutomationResponse(Socket, RequestId, true, Message, Out);
    return true;
}
}
