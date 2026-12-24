// Copyright (c) 2025 EngineWire Contributors

#include "Domains/ControlActor/Placement/Coplanar/McpCoplanarFaces.h"
#include "Foundation/Diagnostics/McpSlowPhase.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsResponses.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsTransforms.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"

#include "Dom/JsonObject.h"
#include "GameFramework/Actor.h"

namespace McpCoplanar
{
namespace
{
// "Tiles" for a component, "Tiles instance 12" for one instance of an instanced one.
FString PieceName(const FString& Component, int32 Instance)
{
    return Instance == INDEX_NONE ? Component : FString::Printf(TEXT("%s instance %d"), *Component, Instance);
}

// The instance numbers of a pair's pieces of instanced meshes, as the row's own (instance) and the other's.
void AddInstances(const FMcpCoplanarHit& Hit, FJsonObject& Face, bool bSwapped)
{
    const int32 Mine = bSwapped ? Hit.OtherInstance : Hit.Instance;
    const int32 Theirs = bSwapped ? Hit.Instance : Hit.OtherInstance;
    if (Mine != INDEX_NONE)
    {
        Face.SetNumberField(TEXT("instance"), Mine);
    }
    if (Theirs != INDEX_NONE)
    {
        Face.SetNumberField(TEXT("otherInstance"), Theirs);
    }
}
} // namespace

int32 McpCoplanarWorldAxis(const FVector& Normal)
{
    for (int32 Axis = 0; Axis < 3; ++Axis)
    {
        if (FMath::Abs(Normal[Axis]) > 0.99)
        {
            return Axis;
        }
    }
    return INDEX_NONE;
}

FString DescribeDirection(const FVector& Normal)
{
    const TCHAR* Axes[] = {TEXT("X"), TEXT("Y"), TEXT("Z")};
    const int32 Axis = McpCoplanarWorldAxis(Normal);
    return Axis != INDEX_NONE ? FString::Printf(TEXT("%s%s"), Normal[Axis] > 0.0 ? TEXT("+") : TEXT("-"), Axes[Axis])
                              : FString::Printf(TEXT("(%.2f, %.2f, %.2f)"), Normal.X, Normal.Y, Normal.Z);
}

TArray<FMcpCoplanarReport> ReportCoplanarFaces(UWorld* World, const FString& NameFilter, FString* OutNote)
{
    TArray<FMcpCoplanarReport> Reports;
    TMap<const AActor*, int32> ByActor;
    FMcpCoplanarLimit Limit(20.0);
    // Hits come largest overlap first, so an actor's first hit is its worst.
    for (const FMcpCoplanarHit& Hit : FindCoplanarFaces(World, NameFilter, nullptr, OutNote, &Limit))
    {
        const int32* Existing = ByActor.Find(Hit.Actor);
        FMcpCoplanarReport& Report = Existing ? Reports[*Existing] : Reports.AddDefaulted_GetRef();
        const FString Direction = DescribeDirection(Hit.Normal);
        if (!Existing)
        {
            ByActor.Add(Hit.Actor, Reports.Num() - 1);
            const FString Other = Hit.OtherActor == Hit.Actor
                ? FString::Printf(TEXT("its own %s"), *PieceName(Hit.OtherComponent, Hit.OtherInstance))
                : FString::Printf(TEXT("'%s'"), *McpActorRef(Hit.OtherActor));
            Report.Actor = Hit.Actor;
            Report.Severity = FMath::Sqrt(Hit.OverlapArea);
            Report.Issue = FString::Printf(
                TEXT("'%s' (%s) has a face pointing %s in the same plane as %s, both drawing %.0f square units of it within %.0f x %.0f: the "
                     "depth test cannot tell which is in front, so that patch flickers between the two (z-fighting). "
                     "Move the face about 2 units along %s (out, so this piece shows) or against it (in, so the other one "
                     "shows: right for a piece sunk into it), by moving or scaling the actor. coplanarFaces lists "
                     "every such pair."),
                *McpActorRef(Hit.Actor), *PieceName(Hit.Component, Hit.Instance), *Direction, *Other, Hit.OverlapArea, Hit.OverlapU,
                Hit.OverlapV, *Direction);
        }
        TSharedPtr<FJsonObject> Face = MakeShared<FJsonObject>();
        Face->SetStringField(TEXT("direction"), Direction);
        Face->SetStringField(TEXT("component"), Hit.Component);
        Face->SetStringField(TEXT("otherActor"), McpActorRef(Hit.OtherActor));
        Face->SetStringField(TEXT("otherComponent"), Hit.OtherComponent);
        Face->SetNumberField(TEXT("gap"), McpRoundTo(Hit.Gap, 100.0));
        Face->SetNumberField(TEXT("overlapU"), FMath::RoundToDouble(Hit.OverlapU));
        Face->SetNumberField(TEXT("overlapV"), FMath::RoundToDouble(Hit.OverlapV));
        Face->SetNumberField(TEXT("overlapArea"), FMath::RoundToDouble(Hit.OverlapArea));
        AddInstances(Hit, *Face, false);
        Report.Faces.Add(MakeShared<FJsonValueObject>(Face));
    }
    Reports.Sort([](const FMcpCoplanarReport& A, const FMcpCoplanarReport& B) { return A.Severity > B.Severity; });
    if (Limit.bOver && OutNote)
    {
        *OutNote += FString::Printf(TEXT("%sThe search for faces in one plane ended after %.0f s, before it had compared them all: ask for a few actors at a time with nameFilter."),
                                    OutNote->IsEmpty() ? TEXT("") : TEXT(" "), Limit.Seconds);
    }
    return Reports;
}

int32 AddCoplanarToRows(const TMap<AActor*, TSharedPtr<FJsonObject>>& Rows, const TSharedPtr<FJsonObject>& Reply, double Seconds)
{
    int32 Warned = 0;
    // The actors one call placed all stand in one world.
    UWorld* World = Rows.Num() > 0 ? Rows.CreateConstIterator().Key()->GetWorld() : nullptr;
    if (!World || World->IsGameWorld()) // a running game's actors: see McpDescribeActorPlacement
    {
        return 0;
    }
    TArray<AActor*> Placed;
    Rows.GetKeys(Placed);
    const FMcpSlowPhase Timed(FString::Printf(TEXT("comparing the faces of %d actor(s) with those around them"), Placed.Num()));
    FMcpCoplanarLimit Limit(Seconds);
    for (const FMcpCoplanarHit& Hit : FindCoplanarFaces(World, FString(), &Placed, nullptr, &Limit))
    {
        for (int32 Side = 0; Side < 2; ++Side)
        {
            AActor* Self = Side == 0 ? Hit.Actor : Hit.OtherActor;
            AActor* Other = Side == 0 ? Hit.OtherActor : Hit.Actor;
            const TSharedPtr<FJsonObject>* Row = Rows.Find(Self);
            if (!Row || (Side == 1 && Self == Other))
            {
                continue;
            }
            const FString Direction = DescribeDirection(Hit.Normal); // both faces point this way
            TSharedPtr<FJsonObject> Face = MakeShared<FJsonObject>();
            Face->SetStringField(TEXT("direction"), Direction);
            Face->SetStringField(TEXT("component"), Side == 0 ? Hit.Component : Hit.OtherComponent);
            Face->SetStringField(TEXT("otherActor"), McpActorRef(Other));
            Face->SetStringField(TEXT("otherComponent"), Side == 0 ? Hit.OtherComponent : Hit.Component);
            Face->SetNumberField(TEXT("overlapU"), FMath::RoundToDouble(Hit.OverlapU));
            Face->SetNumberField(TEXT("overlapV"), FMath::RoundToDouble(Hit.OverlapV));
            Face->SetNumberField(TEXT("overlapArea"), FMath::RoundToDouble(Hit.OverlapArea));
            AddInstances(Hit, *Face, Side == 1);
            TArray<TSharedPtr<FJsonValue>> Faces;
            const TArray<TSharedPtr<FJsonValue>>* Existing = nullptr;
            if ((*Row)->TryGetArrayField(TEXT("coplanarFaces"), Existing) && Existing)
            {
                Faces = *Existing;
            }
            Faces.Add(MakeShared<FJsonValueObject>(Face));
            (*Row)->SetArrayField(TEXT("coplanarFaces"), Faces);
            if (Faces.Num() > 1)
            {
                continue; // the warning names the largest pair; coplanarFaces lists the rest
            }
            // Two parts of one actor are named by part: its label on both sides told nobody what to move.
            const bool bOwn = Self == Other;
            const FString Note = FString::Printf(
                TEXT("has a face%s pointing %s in the same plane as %s, overlapping %.0f x %.0f units, which flickers "
                     "there (z-fighting): move one about 2 units apart"),
                bOwn ? *FString::Printf(TEXT(" of %s"), *PieceName(Hit.Component, Hit.Instance)) : TEXT(""), *Direction,
                bOwn ? *FString::Printf(TEXT("its own %s"), *PieceName(Hit.OtherComponent, Hit.OtherInstance)) : *FString::Printf(TEXT("'%s'"), *McpActorRef(Other)),
                Hit.OverlapU, Hit.OverlapV);
            FString Warning;
            if ((*Row)->TryGetStringField(TEXT("placementWarning"), Warning) && !Warning.IsEmpty())
            {
                Warning.RemoveFromEnd(TEXT("."));
                Warning += TEXT("; ") + Note + TEXT(".");
            }
            else
            {
                Warning = FString::Printf(TEXT("'%s' %s."), *McpActorRef(Self), *Note);
                ++Warned;
            }
            (*Row)->SetStringField(TEXT("placementWarning"), Warning);
        }
    }
    if (Limit.bOver)
    {
        McpHandlerUtils::AppendWarning(Reply, FString::Printf(TEXT("Faces in one plane (z-fighting) were looked for during %.0f s only, not on all of the %d actor(s) this "
            "call changed: control_actor audit_placement with a nameFilter and kinds [\"coplanar\"] looks longer."), Seconds, Placed.Num()));
    }
    return Warned;
}
} // namespace McpCoplanar
