// Copyright (c) 2025 EngineWire Contributors
//
// build_environment audit_building: a kit building judged as it stands in the level, writing nothing (McpBuilding.h).
// Pieces off the grid or sharing a cell; every face that meets a neighbour it does not match (a socket mismatch) or an
// empty cell or the closed outside (a gap); faces of two pieces drawn on one plane (Z-fighting, audit_placement's
// coplanar check); and, when asked, whether a pawn walks, falls and jumps from an entrance to each place
// (prove_reachable's surface graph over the building's bounds).

#include "Domains/Environment/Buildings/McpBuilding.h"

#include "Domains/AI/Reach/McpReach.h"
#include "Domains/AI/Reach/McpReachGraph.h"
#include "Domains/ControlActor/Placement/Coplanar/McpCoplanarFaces.h"
#include "Dom/JsonObject.h"
#include "Engine/World.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Character.h"
#include "HAL/PlatformTime.h"

namespace McpBuilding
{
namespace
{
TSharedPtr<FJsonObject> Rule(int32 Failed, int32 Checked)
{
    const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    Out->SetNumberField(TEXT("checked"), Checked);
    Out->SetNumberField(TEXT("failed"), Failed);
    return Out;
}

// Whether a pawn gets from From to each of Goals; per goal true, false, or unset (no surface found near it).
TArray<TSharedPtr<FJsonValue>> Reach(UWorld* World, AActor* Actor, const TSharedPtr<FJsonObject>& Payload, const FVector& From, const TArray<FVector>& Goals,
                                     int32& OutFailed, int32& OutUnjudged)
{
    using namespace McpReach;
    FString PawnName;
    const ACharacter* Pawn = McpReachDetail::PawnDefaults(World, Payload, PawnName);
    const FMover Mover = Pawn ? McpReachDetail::MoverOf(*Pawn, *World) : FMover();
    FVector Origin, Extent;
    Actor->GetActorBounds(false, Origin, Extent);
    FBox Bounds(Origin - Extent, Origin + Extent);
    Bounds += From;
    for (const FVector& Goal : Goals)
    {
        Bounds += Goal;
    }
    const FGraph Graph = Build(World, Mover, Widen(Bounds.ExpandBy(FVector(0.0, 0.0, Mover.HalfHeight * 2.0)), 300.0), 20000, FPlatformTime::Seconds() + 8.0, {});
    const int32 Start = NearestNode(Graph, From, Mover.HalfHeight);
    TArray<bool> Seen;
    Seen.Init(false, Graph.GroupCount);
    TArray<int32> Open;
    if (Start != INDEX_NONE)
    {
        Open.Add(Graph.Group[Start]);
        Seen[Graph.Group[Start]] = true;
    }
    for (int32 Head = 0; Head < Open.Num(); ++Head)
    {
        for (const TPair<int32, FJump>& Edge : Graph.Out[Open[Head]])
        {
            if (!Seen[Edge.Key])
            {
                Seen[Edge.Key] = true;
                Open.Add(Edge.Key);
            }
        }
    }
    TArray<TSharedPtr<FJsonValue>> Rows;
    for (const FVector& Goal : Goals)
    {
        const int32 Node = NearestNode(Graph, Goal, Mover.HalfHeight);
        const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetArrayField(TEXT("to"), McpReachDetail::Vec(Goal));
        const bool bJudged = Start != INDEX_NONE && Node != INDEX_NONE;
        Row->SetStringField(TEXT("status"), !bJudged ? TEXT("no_surface") : Seen[Graph.Group[Node]] ? TEXT("reachable") : TEXT("unreachable"));
        OutFailed += bJudged && !Seen[Graph.Group[Node]] ? 1 : 0;
        OutUnjudged += bJudged ? 0 : 1;
        Rows.Add(MakeShared<FJsonValueObject>(Row));
    }
    return Rows;
}
} // namespace

TSharedPtr<FJsonObject> Audit(UWorld* World, AActor* Actor, const FBuiltLayout& Layout, const TSharedPtr<FJsonObject>& Payload)
{
    const McpModuleAssembly::FModuleRequest& Request = Layout.Request;
    const TSharedPtr<FJsonObject> Rules = MakeShared<FJsonObject>();
    TArray<TSharedPtr<FJsonValue>> Violations;
    const auto Violation = [&](const TCHAR* Kind, const FString& What)
    {
        if (Violations.Num() < 50)
        {
            const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
            Row->SetStringField(TEXT("rule"), Kind);
            Row->SetStringField(TEXT("where"), What);
            Violations.Add(MakeShared<FJsonValueObject>(Row));
        }
    };
    for (const FString& Name : Layout.OffGrid)
    {
        Violation(TEXT("on_grid"), Name);
    }
    for (const FIntVector& Cell : Layout.Shared)
    {
        Violation(TEXT("one_per_cell"), FString::Printf(TEXT("cell %s"), *Cell.ToString()));
    }
    int32 Gaps = 0, Mismatches = 0;
    for (const McpModuleKit::FFaceIssue& Issue : McpModuleKit::FaceIssues(Request.In, Layout.Placed))
    {
        (Issue.bGap ? Gaps : Mismatches) += 1;
        Violation(Issue.bGap ? TEXT("gap") : TEXT("socket"), FString::Printf(TEXT("cell %s, %s face"), *(Issue.Cell + Layout.Origin).ToString(), McpModuleKit::SideName(Issue.Side)));
    }
    int32 Faces = 0;
    for (const int32 Placed : Layout.Placed)
    {
        Faces += Request.In.Variants[Placed].Module != INDEX_NONE ? 6 : 0;
    }
    Rules->SetObjectField(TEXT("on_grid"), Rule(Layout.OffGrid.Num(), Layout.Instances));
    Rules->SetObjectField(TEXT("one_per_cell"), Rule(Layout.Shared.Num(), Layout.Instances));
    Rules->SetObjectField(TEXT("socket"), Rule(Mismatches, Faces));
    Rules->SetObjectField(TEXT("gap"), Rule(Gaps, Faces));
    int32 Failed = Layout.OffGrid.Num() + Layout.Shared.Num() + Gaps + Mismatches, Unjudged = 0;
    if (GetJsonBoolField(Payload, TEXT("coplanar"), true))
    {
        TArray<AActor*> Focus{Actor};
        McpCoplanar::FMcpCoplanarLimit Limit(20.0);
        const TArray<McpCoplanar::FMcpCoplanarHit> Hits = McpCoplanar::FindCoplanarFaces(World, FString(), &Focus, nullptr, &Limit);
        for (const McpCoplanar::FMcpCoplanarHit& Hit : Hits)
        {
            Violation(TEXT("coplanar"), FString::Printf(TEXT("%s and %s, %.0f cm2 on one plane"), *Hit.Component, *Hit.OtherComponent, Hit.OverlapArea));
        }
        Rules->SetObjectField(TEXT("coplanar"), Rule(Hits.Num(), Layout.Instances));
        Rules->GetObjectField(TEXT("coplanar"))->SetBoolField(TEXT("complete"), !Limit.bOver);
        Failed += Hits.Num();
        Unjudged += Limit.bOver ? 1 : 0; // its faces were compared for 20 s, not all of them
    }
    const TSharedPtr<FJsonObject>* Asked = nullptr;
    if (Payload->TryGetObjectField(TEXT("reach"), Asked) && Asked)
    {
        FVector From = ExtractVectorField(*Asked, TEXT("from"), FVector::ZeroVector);
        TArray<FVector> Goals;
        const TArray<TSharedPtr<FJsonValue>>* To = nullptr;
        if ((*Asked)->TryGetArrayField(TEXT("to"), To))
        {
            for (const TSharedPtr<FJsonValue>& Value : *To)
            {
                const TSharedPtr<FJsonObject> Point = Value->AsObject();
                Goals.Add(Point.IsValid() ? FVector(Point->GetNumberField(TEXT("x")), Point->GetNumberField(TEXT("y")), Point->GetNumberField(TEXT("z"))) : From);
            }
        }
        int32 Unreached = 0;
        Rules->SetArrayField(TEXT("reach"), Reach(World, Actor, Payload, From, Goals, Unreached, Unjudged));
        Failed += Unreached;
    }
    const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    Out->SetStringField(TEXT("verdict"), Failed > 0 ? TEXT("fail") : Unjudged > 0 ? TEXT("inconclusive") : TEXT("pass"));
    Out->SetNumberField(TEXT("instances"), Layout.Instances);
    Out->SetNumberField(TEXT("pieces"), Request.Pieces.Num());
    const TSharedPtr<FJsonObject> Grid = MakeShared<FJsonObject>();
    Grid->SetNumberField(TEXT("x"), Request.In.Size.X);
    Grid->SetNumberField(TEXT("y"), Request.In.Size.Y);
    Grid->SetNumberField(TEXT("z"), Request.In.Size.Z);
    Out->SetObjectField(TEXT("grid"), Grid);
    Out->SetObjectField(TEXT("rules"), Rules);
    Out->SetArrayField(TEXT("violations"), Violations);
    return Out;
}

bool HandleAuditBuilding(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    const double Start = FPlatformTime::Seconds();
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    const FString Name = GetJsonStringField(Payload, TEXT("actorName"));
    AActor* Actor = World && !Name.IsEmpty() ? FindActorByNameInWorldForMcp(World, Name, true) : nullptr;
    if (!Actor)
    {
        Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("No actor '%s' in the level."), *Name), TEXT("ACTOR_NOT_FOUND"));
        return true;
    }
    FBuiltLayout Layout;
    FString Why, Code;
    if (!ReadLayout(Actor, Payload, Start + 10.0, Layout, Why, Code))
    {
        Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("'%s' cannot be read as a kit building: %s."), *Name, *Why), Code);
        return true;
    }
    TSharedPtr<FJsonObject> Result = Audit(World, Actor, Layout, Payload);
    Result->SetStringField(TEXT("actorName"), Actor->GetActorLabel());
    Result->SetNumberField(TEXT("seconds"), McpRoundTo(FPlatformTime::Seconds() - Start, 100.0));
    const FString Verdict = Result->GetStringField(TEXT("verdict"));
    Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("'%s': %d instance(s) of %d piece(s) on a %dx%dx%d grid; verdict %s (%d violation(s) listed)."),
        *Actor->GetActorLabel(), Layout.Instances, Layout.Request.Pieces.Num(), Layout.Request.In.Size.X, Layout.Request.In.Size.Y, Layout.Request.In.Size.Z, *Verdict,
        Result->GetArrayField(TEXT("violations")).Num()), Result);
    return true;
}
} // namespace McpBuilding
