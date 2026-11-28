// Copyright (c) 2025 EngineWire Contributors
//
// audit_interior (McpInterior.h): the room read, the pieces read as they stand, judged by McpInteriorJudge.cpp and reach on a
// nav mesh (McpInteriorLoop.cpp), and the relations asked judged as expect judges them. Read only.

#include "Domains/Environment/Interiors/McpInterior.h"

#include "Domains/ControlActor/Placement/McpPlacementMount.h"
#include "Domains/ControlActor/Relations/McpRelations.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "GameFramework/Actor.h"

namespace McpInterior
{
namespace
{
// [x, y] or [x, y, z] (z unread); false when it is neither.
bool ReadPoint(const TSharedPtr<FJsonObject>& Entry, const TCHAR* Field, FVector2D& Out)
{
    const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
    if (!Entry || !Entry->TryGetArrayField(Field, Values) || !Values || Values->Num() < 2 || Values->Num() > 3) return false;
    Out = FVector2D((*Values)[0]->AsNumber(), (*Values)[1]->AsNumber());
    return true;
}
// A floor's room is inside the walls standing on it: each side of the floor is moved in to the inner face of the walls
// along it. A wall here is a solid standing on the floor at least 150 cm tall, thin (60 cm at most) and at least three
// times as long as it is thin, lying along a side with at most 100 cm of floor between it and that side's edge. A
// wardrobe or shelf set against a wall is not that thin and long, and a pillar is not thin; neither moves a side.
void InsideWalls(UWorld* World, const AActor& Floor, FRoom& Out)
{
    const FVector2D Min = Out.Min, Max = Out.Max;
    for (TActorIterator<AActor> It(World); It; ++It)
    {
        const AActor* Wall = *It;
        const FBox B = Wall != &Floor && !McpPlacement::IsBoundsOnlyActor(Wall) ? McpPlacement::DrawnBounds(*Wall) : FBox(ForceInit);
        if (!B.IsValid || FMath::Abs(B.Min.Z - Out.FloorZ) > 5.0 || B.GetSize().Z < 150.0) continue;
        const bool bAlongX = B.GetSize().X >= B.GetSize().Y; // its long side runs along x: it bounds a y side
        const double Thin = bAlongX ? B.GetSize().Y : B.GetSize().X, Long = bAlongX ? B.GetSize().X : B.GetSize().Y;
        if (Thin > 60.0 || Long < 3.0 * Thin || B.Max.X < Min.X || B.Min.X > Max.X || B.Max.Y < Min.Y || B.Min.Y > Max.Y) continue;
        const double Lo = bAlongX ? Min.Y : Min.X, Hi = bAlongX ? Max.Y : Max.X, From = bAlongX ? B.Min.Y : B.Min.X, To = bAlongX ? B.Max.Y : B.Max.X;
        const bool bLow = From - Lo <= Hi - To; // nearer the low side than the high one
        if ((bLow ? From - Lo : Hi - To) > 100.0) continue;
        double& Edge = bAlongX ? (bLow ? Out.Min.Y : Out.Max.Y) : (bLow ? Out.Min.X : Out.Max.X);
        Edge = bLow ? FMath::Max(Edge, To) : FMath::Min(Edge, From);
        Out.Walls.Add(Wall->GetActorLabel());
    }
}
} // namespace

bool ReadRoom(UWorld* World, const TSharedPtr<FJsonObject>& Payload, FRoom& Out, FString& OutWhy)
{
    const TSharedPtr<FJsonObject>* Box = nullptr;
    const FString RoomActor = GetJsonStringField(Payload, TEXT("roomActor"), TEXT(""));
    Out.Height = FMath::Clamp(GetJsonNumberField(Payload, TEXT("heightCm"), 300.0), 50.0, 10000.0);
    if (Payload->TryGetObjectField(TEXT("room"), Box) && Box)
    {
        const FVector Min = ExtractVectorField(*Box, TEXT("min"), FVector::ZeroVector), Max = ExtractVectorField(*Box, TEXT("max"), FVector::ZeroVector);
        Out.Min = FVector2D(FMath::Min(Min.X, Max.X), FMath::Min(Min.Y, Max.Y));
        Out.Max = FVector2D(FMath::Max(Min.X, Max.X), FMath::Max(Min.Y, Max.Y));
        Out.FloorZ = FMath::Min(Min.Z, Max.Z);
        if (FMath::Abs(Max.Z - Min.Z) > 1.0) Out.Height = FMath::Abs(Max.Z - Min.Z);
    }
    else if (!RoomActor.IsEmpty())
    {
        // The floor: the room stands on its top, over its extent.
        const AActor* Floor = FindActorByNameInWorldForMcp(World, RoomActor, true);
        const FBox Drawn = Floor ? McpPlacement::DrawnBounds(*Floor) : FBox(ForceInit);
        if (!Drawn.IsValid)
        {
            OutWhy = FString::Printf(TEXT("roomActor '%s' is no actor that draws a floor."), *RoomActor);
            return false;
        }
        Out.Min = FVector2D(Drawn.Min);
        Out.Max = FVector2D(Drawn.Max);
        Out.FloorZ = Drawn.Max.Z;
        InsideWalls(World, *Floor, Out);
    }
    else
    {
        OutWhy = TEXT("Give room {min, max} (its floor at min's z) or roomActor (the floor it stands on).");
        return false;
    }
    if (Out.Max.X - Out.Min.X < 50.0 || Out.Max.Y - Out.Min.Y < 50.0)
    {
        OutWhy = TEXT("The room is under 50 cm across.");
        return false;
    }
    // A walkway is walked by the level's own nav agent (no thinner than it), and is as wide as its nav mesh needs.
    Out.WalkwayCm = FMath::Clamp(GetJsonNumberField(Payload, TEXT("walkwayCm"), 60.0), 20.0, 300.0);
    Out.Agent = McpNavProbe::LevelAgent(World);
    Out.Agent.Radius = FMath::Max(Out.Agent.Radius, 0.5 * Out.WalkwayCm);
    Out.Agent.Height = FMath::Min(Out.Agent.Height, Out.Height - 5.0);
    Out.WalkwayCm = FMath::Max(Out.WalkwayCm, McpNavProbe::PassableGap(Out.Agent));
    Out.DoorClearCm = FMath::Clamp(GetJsonNumberField(Payload, TEXT("doorClearanceCm"), 90.0), 0.0, 500.0);
    const TArray<TSharedPtr<FJsonValue>>* Doors = nullptr;
    if (Payload->TryGetArrayField(TEXT("doors"), Doors) && Doors)
    {
        for (int32 Index = 0; Index < Doors->Num(); ++Index)
        {
            const TSharedPtr<FJsonObject> Entry = (*Doors)[Index].IsValid() ? (*Doors)[Index]->AsObject() : nullptr;
            FVector2D At;
            if (!ReadPoint(Entry, TEXT("at"), At))
            {
                OutWhy = FString::Printf(TEXT("doors[%d] needs at [x, y]: a point on the wall it opens in."), Index);
                return false;
            }
            Out.Doors.Add(Out.DoorAt(At, FMath::Clamp(GetJsonNumberField(Entry, TEXT("widthCm"), 90.0), 30.0, 1000.0)));
        }
    }
    return true;
}

FPiece PieceOf(const AActor& Actor)
{
    FPiece Out;
    Out.Name = Actor.GetActorLabel();
    const FVector Location = Actor.GetActorLocation();
    const double Yaw = Actor.GetActorRotation().Yaw;
    FBox Local = McpPlacement::DrawnBoundsIn(Actor, FTransform(FRotator(0.0, Yaw, 0.0), Location));
    Out.Foot.Yaw = FMath::DegreesToRadians(Yaw);
    if (!Local.IsValid)
    {
        Local = Actor.GetComponentsBoundingBox(true).ShiftBy(-Location);
        Out.Foot.Yaw = 0.0;
    }
    const FVector2D Mid(Local.GetCenter());
    const double C = FMath::Cos(Out.Foot.Yaw), S = FMath::Sin(Out.Foot.Yaw);
    Out.Foot.Center = FVector2D(Location) + FVector2D(Mid.X * C - Mid.Y * S, Mid.X * S + Mid.Y * C);
    Out.Foot.Half = FVector2D(Local.GetExtent());
    Out.Bottom = Location.Z + Local.Min.Z;
    Out.Top = Location.Z + Local.Max.Z;
    return Out;
}

TSharedPtr<FJsonObject> Audit(UWorld* World, const FRoom& Room, const TArray<AActor*>& Actors, const TArray<AActor*>& Obstacles,
                              const TArray<FString>& Relations, const TSet<AActor*>& FrontAccess)
{
    TArray<FPiece> Pieces;
    for (AActor* Actor : Actors)
    {
        FPiece& Piece = Pieces.Add_GetRef(PieceOf(*Actor));
        Piece.bFront = FrontAccess.Contains(Actor);
    }
    for (AActor* Actor : Obstacles) Pieces.Add_GetRef(PieceOf(*Actor)).bObstacle = true;
    FVerdict Verdict = Judge(Room, Pieces);
    // Reach is the engine's own word: Recast's nav mesh for the level's nav agent, built in a world of its own.
    const FNavCheck Nav = NavReach(Room, Actors, Obstacles, FrontAccess);
    Verdict.Tally.Add(TEXT("reach"));
    Verdict.WalkableShare = Nav.WalkableShare;
    for (int32 Index = 0; Nav.Why.IsEmpty() && Index < Nav.Reached.Num(); ++Index)
    {
        if (FMath::Abs(Pieces[Index].Bottom - Room.FloorZ) > 5.0) continue;
        Verdict.Note(TEXT("reach"), Nav.Reached[Index], FString::Printf(TEXT("on the nav mesh no path from a door reaches '%s'%s (%s)"), *Pieces[Index].Name,
                                                                           Pieces[Index].bFront ? TEXT("'s front") : TEXT(""), *Nav.Reasons[Index]));
    }
    Verdict.Tally.Add(TEXT("relations"), FIntPoint(0, 0));
    for (const FString& Text : Relations)
    {
        // A kind B, or A near B within N.
        TArray<FString> Words;
        Text.ParseIntoArrayWS(Words);
        AActor* A = Words.Num() >= 3 ? FindActorByNameInWorldForMcp(World, Words[0], true) : nullptr;
        AActor* B = Words.Num() >= 3 ? FindActorByNameInWorldForMcp(World, Words[2], true) : nullptr;
        const double Within = Words.Num() >= 5 && Words[3] == TEXT("within") ? FCString::Atod(*Words[4]) : -1.0;
        FString Actual = TEXT("names no two actors: write A on B, A facing B or A near B within 80");
        TSharedPtr<FJsonObject> NextCall;
        const bool bHolds = A && B && McpRelations::JudgePair(World, A, Words[1], B, Within, Actual, NextCall);
        Verdict.Note(TEXT("relations"), bHolds, Text + TEXT(": ") + Actual);
    }
    int32 Failed = 0;
    const TSharedPtr<FJsonObject> Rules = MakeShared<FJsonObject>();
    for (const TPair<FString, FIntPoint>& Rule : Verdict.Tally)
    {
        const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetNumberField(TEXT("checked"), Rule.Value.X);
        Row->SetNumberField(TEXT("failed"), Rule.Value.Y);
        Rules->SetObjectField(Rule.Key, Row);
        Failed += Rule.Value.Y;
    }
    TArray<TSharedPtr<FJsonValue>> Violations;
    for (const TPair<FString, FString>& One : Verdict.Violations)
    {
        const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("rule"), One.Key);
        Row->SetStringField(TEXT("where"), One.Value);
        Violations.Add(MakeShared<FJsonValueObject>(Row));
    }
    const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    Out->SetStringField(TEXT("verdict"), Failed > 0 ? TEXT("fail") : Actors.Num() == 0 || !Nav.Why.IsEmpty() ? TEXT("inconclusive") : TEXT("pass"));
    Out->SetNumberField(TEXT("pieces"), Actors.Num());
    Out->SetNumberField(TEXT("failed"), Failed);
    Out->SetNumberField(TEXT("walkableShare"), FMath::RoundToDouble(Verdict.WalkableShare * 1000.0) / 1000.0);
    Out->SetObjectField(TEXT("rules"), Rules);
    const TSharedPtr<FJsonObject> NavOut = MakeShared<FJsonObject>();
    NavOut->SetNumberField(TEXT("agentRadius"), Nav.AgentRadius);
    NavOut->SetNumberField(TEXT("cellCm"), Room.Agent.CellSize);
    NavOut->SetNumberField(TEXT("walkwayCm"), FMath::RoundToDouble(Room.WalkwayCm));
    TArray<TSharedPtr<FJsonValue>> Narrow;
    for (const int32 Door : Nav.NarrowDoors) Narrow.Add(MakeShared<FJsonValueNumber>(Door));
    NavOut->SetArrayField(TEXT("narrowDoors"), Narrow);
    NavOut->SetNumberField(TEXT("buildMs"), FMath::RoundToDouble(Nav.BuildSeconds * 1000.0));
    if (!Nav.Why.IsEmpty()) NavOut->SetStringField(TEXT("why"), Nav.Why);
    Out->SetObjectField(TEXT("navmesh"), NavOut);
    Out->SetArrayField(TEXT("violations"), Violations);
    return Out;
}

bool HandleAuditInterior(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    FRoom Room;
    FString Why;
    if (!World) Why = TEXT("No level is open to audit.");
    if (!World || !ReadRoom(World, Payload, Room, Why))
    {
        Bridge.SendAutomationError(Socket, RequestId, Why, World ? TEXT("INVALID_ARGUMENT") : TEXT("NO_WORLD"));
        return true;
    }
    // The pieces named, else those compile_interior laid in the room.
    TArray<AActor*> Actors, Obstacles;
    TSet<AActor*> Front;
    for (const TPair<const TCHAR*, TArray<AActor*>*>& List : {TPair<const TCHAR*, TArray<AActor*>*>(TEXT("actors"), &Actors), TPair<const TCHAR*, TArray<AActor*>*>(TEXT("obstacles"), &Obstacles),
                                                              TPair<const TCHAR*, TArray<AActor*>*>(TEXT("frontAccess"), nullptr)})
    {
        for (const FString& Name : McpGetStringListField(Payload, List.Key, TEXT("")))
        {
            AActor* Actor = FindActorByNameInWorldForMcp(World, Name, true);
            if (!Actor)
            {
                Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("%s names no actor '%s'."), List.Key, *Name), TEXT("ACTOR_NOT_FOUND"));
                return true;
            }
            if (List.Value) List.Value->AddUnique(Actor);
            else Front.Add(Actor);
        }
    }
    for (TActorIterator<AActor> It(World); It && !Payload->HasField(TEXT("actors")); ++It)
    {
        const FVector2D At(It->GetActorLocation());
        if (It->Tags.Contains(FName(TEXT("mcp.interior"))) && At.X >= Room.Min.X && At.Y >= Room.Min.Y && At.X <= Room.Max.X && At.Y <= Room.Max.Y)
        {
            Actors.Add(*It);
        }
    }
    const TSharedPtr<FJsonObject> Result = Audit(World, Room, Actors, Obstacles, McpGetStringListField(Payload, TEXT("relations"), TEXT("")), Front);
    Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Audited %d piece(s): %s (%d rule(s) broken)."), Actors.Num(),
                                  *Result->GetStringField(TEXT("verdict")), static_cast<int32>(Result->GetNumberField(TEXT("failed")))), Result);
    return true;
}
} // namespace McpInterior
