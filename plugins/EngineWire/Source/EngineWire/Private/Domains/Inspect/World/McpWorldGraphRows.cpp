// Copyright (c) 2025 EngineWire Contributors
//
// The rows inspect query_world answers with (McpWorldGraphRows.h).

#include "Domains/Inspect/World/McpWorldGraphRows.h"

#include "Foundation/McpCapabilityPrincipal.h"
#include "GameFramework/Actor.h"
#include "HAL/PlatformTime.h"

namespace McpWorldGraph
{
TArray<TSharedPtr<FJsonValue>> Vec(const FVector& V)
{
    return {MakeShared<FJsonValueNumber>(FMath::RoundToDouble(V.X)), MakeShared<FJsonValueNumber>(FMath::RoundToDouble(V.Y)),
            MakeShared<FJsonValueNumber>(FMath::RoundToDouble(V.Z))};
}

bool FQuery::Keep(const FObject& Object) const
{
    const AActor* Actor = Object.Actor.Get();
    // A path-restricted caller is shown only actors in levels inside its prefixes, here as in every listing.
    if (!Actor || !McpCapabilityPrincipal::ActiveRequestPermitsObject(Actor))
    {
        return false;
    }
    if (!ClassName.IsEmpty() && !Actor->GetClass()->GetName().Contains(ClassName))
    {
        return false;
    }
    if (!Tag.IsEmpty() && !Actor->Tags.Contains(FName(*Tag)))
    {
        return false;
    }
    return Filter.IsEmpty() || Actor->GetActorLabel().Contains(Filter) || Actor->GetName().Contains(Filter);
}

TSharedPtr<FJsonObject> FQuery::Row(int32 Index, double Distance) const
{
    const FObject& Object = Graph.Objects[Index];
    TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    const AActor* Actor = Object.Actor.Get();
    Out->SetStringField(TEXT("name"), Actor ? Actor->GetActorLabel() : FString());
    Out->SetStringField(TEXT("class"), Actor ? Actor->GetClass()->GetName() : FString());
    Out->SetArrayField(TEXT("center"), Vec(Object.Box.GetCenter()));
    Out->SetArrayField(TEXT("extent"), Vec(Object.Box.GetExtent()));
    if (Distance >= 0.0)
    {
        Out->SetNumberField(TEXT("distance"), FMath::RoundToDouble(Distance));
    }
    if (bRooms)
    {
        const int32 Space = Graph.SpaceOf(Index);
        Out->SetNumberField(TEXT("room"), Space);
        Out->SetNumberField(TEXT("area"), Graph.AreaOfSpace(Space));
    }
    return Out;
}

TArray<TSharedPtr<FJsonValue>> FQuery::Rows(const TArray<int32>& Indices) const
{
    TArray<TSharedPtr<FJsonValue>> Out;
    for (const int32 Index : Indices)
    {
        // What touches or holds an object is listed only where the caller may see it.
        if (McpCapabilityPrincipal::ActiveRequestPermitsObject(Graph.Objects[Index].Actor.Get()))
        {
            Out.Add(MakeShared<FJsonValueObject>(Row(Index)));
        }
    }
    return Out;
}

TSharedPtr<FJsonObject> SpaceRow(const FGraph& Graph, int32 Space, int32 Objects)
{
    const McpLevelLayout::FSpace& S = Graph.Layout.Spaces[Space];
    TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    Out->SetNumberField(TEXT("room"), Space);
    Out->SetStringField(TEXT("kind"), S.bRoom ? TEXT("room") : TEXT("corridor"));
    Out->SetArrayField(TEXT("center"), Vec(S.Center));
    Out->SetNumberField(TEXT("floorM2"), FMath::RoundToDouble(S.Floor * Graph.Places.CellCm * Graph.Places.CellCm / 1.0e4));
    Out->SetNumberField(TEXT("area"), Graph.AreaOfSpace(Space));
    TArray<TSharedPtr<FJsonValue>> Next;
    for (const int32 N : S.Neighbours)
    {
        Next.Add(MakeShared<FJsonValueNumber>(N));
    }
    Out->SetArrayField(TEXT("joins"), Next);
    if (Objects >= 0)
    {
        Out->SetNumberField(TEXT("objects"), Objects);
    }
    return Out;
}

FString ListSpaces(FQuery& Q, const FString& Kind, int32 Limit, const TSharedPtr<FJsonObject>& Out)
{
    TArray<int32> PerSpace;
    PerSpace.Init(0, Q.Graph.Layout.Spaces.Num());
    for (int32 I = 0; I < Q.Graph.Objects.Num(); ++I)
    {
        const int32 S = Q.Graph.Objects[I].bLive && Q.Keep(Q.Graph.Objects[I]) ? Q.Graph.SpaceOf(I) : INDEX_NONE;
        PerSpace.IsValidIndex(S) ? ++PerSpace[S] : 0;
    }
    TArray<TSharedPtr<FJsonValue>> Rows;
    if (Kind == TEXT("rooms"))
    {
        for (int32 S = 0; S < Q.Graph.Layout.Spaces.Num() && Rows.Num() < Limit; ++S)
        {
            Rows.Add(MakeShared<FJsonValueObject>(SpaceRow(Q.Graph, S, PerSpace[S])));
        }
    }
    for (int32 A = 0; Kind == TEXT("areas") && A < Q.Graph.Areas.Num() && Rows.Num() < Limit; ++A)
    {
        TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        int32 Count = 0;
        TArray<TSharedPtr<FJsonValue>> Members;
        for (const int32 S : Q.Graph.Areas[A].Spaces)
        {
            Count += PerSpace[S];
            Members.Add(MakeShared<FJsonValueNumber>(S));
        }
        Row->SetNumberField(TEXT("area"), A);
        Row->SetStringField(TEXT("kind"), Q.Graph.Areas[A].bCovered ? TEXT("building") : TEXT("outdoors"));
        Row->SetArrayField(TEXT("rooms"), Members);
        Row->SetArrayField(TEXT("min"), Vec(Q.Graph.Areas[A].Bounds.Min));
        Row->SetArrayField(TEXT("max"), Vec(Q.Graph.Areas[A].Bounds.Max));
        Row->SetNumberField(TEXT("objects"), Count);
        Rows.Add(MakeShared<FJsonValueObject>(Row));
    }
    Out->SetArrayField(Kind, Rows);
    return Kind == TEXT("rooms") ? FString::Printf(TEXT("%d room(s) and corridor(s), %d door(s)."), Q.Graph.Layout.Spaces.Num(), Q.Graph.Layout.Doors.Num())
                                    : FString::Printf(TEXT("%d area(s): buildings and outdoor areas."), Q.Graph.Areas.Num());
}

FString AddLayersAndTiming(const FGraph& Graph, double StartSeconds, const TSharedPtr<FJsonObject>& Out)
{
    TSharedPtr<FJsonObject> Layers = MakeShared<FJsonObject>();
    int32 Live = 0;
    for (const FObject& O : Graph.Objects)
    {
        Live += O.bLive ? 1 : 0;
    }
    Layers->SetNumberField(TEXT("objects"), Live);
    Layers->SetNumberField(TEXT("places"), Graph.Places.Points.Num());
    Layers->SetNumberField(TEXT("rooms"), Graph.Layout.Spaces.Num());
    Layers->SetNumberField(TEXT("doors"), Graph.Layout.Doors.Num());
    Layers->SetNumberField(TEXT("areas"), Graph.Areas.Num());
    Layers->SetNumberField(TEXT("roomsAgeSeconds"), FMath::RoundToDouble(Graph.Stats.SpacesAgeSeconds));
    Out->SetObjectField(TEXT("layers"), Layers);
    TSharedPtr<FJsonObject> Timing = MakeShared<FJsonObject>();
    Timing->SetNumberField(TEXT("sweepMs"), Graph.Stats.SweepMs);
    Timing->SetNumberField(TEXT("totalMs"), (FPlatformTime::Seconds() - StartSeconds) * 1000.0);
    Timing->SetNumberField(TEXT("added"), Graph.Stats.Added);
    Timing->SetNumberField(TEXT("moved"), Graph.Stats.Moved);
    Timing->SetNumberField(TEXT("removed"), Graph.Stats.Removed);
    Out->SetObjectField(TEXT("timing"), Timing);
    return FString::Printf(TEXT("%d object(s), %d place(s), %d room(s), %d door(s), %d area(s)."), Live, Graph.Places.Points.Num(),
                           Graph.Layout.Spaces.Num(), Graph.Layout.Doors.Num(), Graph.Areas.Num());
}
}
