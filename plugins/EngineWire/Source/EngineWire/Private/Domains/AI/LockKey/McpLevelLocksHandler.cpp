// Copyright (c) 2025 EngineWire Contributors
//
// verify_lock_and_key's handler (McpLevelLocks.h): the pawn, the level's locks, keys and goals, its movement graph, the
// problem they pose and the search (McpLockKey).

#include "Domains/AI/LockKey/McpLevelLocks.h"

#include "Editor.h"
#include "EngineUtils.h"
#include "EngineWireSubsystem.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "Components/PrimitiveComponent.h"
#include "GameFramework/Character.h"
#include "GameFramework/PlayerStart.h"
#include "HAL/PlatformTime.h"

namespace McpLevelLocks
{
// What of Lock blocks the player: the bounds of its parts that block pawns. A door Blueprint's trigger volume only
// overlaps, so it stays out (its box reaches far past the door, above and below the floor); so does a part with no
// shape (a mesh component with no mesh has bounds of a point at the actor), which blocks nothing.
FBox BlockingBox(const AActor* Lock)
{
    FBox Box(ForceInit);
    TInlineComponentArray<UPrimitiveComponent*> Parts(Lock);
    for (const UPrimitiveComponent* Part : Parts)
    {
        if (Part->IsRegistered() && Part->IsCollisionEnabled() && Part->GetCollisionResponseToChannel(ECC_Pawn) == ECR_Block &&
            !Part->Bounds.BoxExtent.IsNearlyZero(1.0))
        {
            Box += Part->Bounds.GetBox();
        }
    }
    return Box;
}

namespace
{
// The room the player stands in at Actor (its bounds' bottom, else its top: a platform), else Off.
int32 RoomAt(const McpReach::FGraph& Graph, const AActor* Actor, double HalfHeight, int32 Off, FVector& OutWhere)
{
    FVector Top;
    McpReachDetail::FeetOf(*Actor, OutWhere, Top);
    int32 Node = McpReach::NearestNode(Graph, OutWhere, HalfHeight);
    Node = Node != INDEX_NONE ? Node : McpReach::NearestNode(Graph, Top, HalfHeight);
    return Node != INDEX_NONE ? Graph.Group[Node] : Off;
}

int32 KeyType(TArray<FString>& Types, const FString& Key)
{
    const int32 Known = Types.IndexOfByPredicate([&Key](const FString& Type) { return Type.Equals(Key, ESearchCase::IgnoreCase); });
    return Known != INDEX_NONE ? Known : Types.Add(Key);
}
} // namespace

bool Verify(UWorld* World, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FJsonObject>& OutResult, FString& OutMessage,
            FString& OutCode)
{
    const auto Refuse = [&](const FString& Message, const TCHAR* Code)
    {
        OutMessage = Message;
        OutCode = Code;
        return false;
    };
    FString PawnName;
    const ACharacter* Pawn = McpReachDetail::PawnDefaults(World, Payload, PawnName);
    if (!Pawn)
    {
        return Refuse(FString::Printf(TEXT("'%s' is no Character class (the level is read with a Character's movement: pass "
                                           "pawnClass, or give the level a game mode whose default pawn is one)."), *PawnName),
                      TEXT("NOT_A_CHARACTER"));
    }
    const McpReach::FMover Mover = McpReachDetail::MoverOf(*Pawn, *World);
    if (Mover.Gravity <= 0.0)
    {
        return Refuse(FString::Printf(TEXT("'%s' falls with no gravity (world gravity times its gravity scale is 0): no jump of it lands, so reach is not modelled."), *PawnName), TEXT("NO_GRAVITY"));
    }
    FSpec Spec;
    FString Error;
    if (!ReadSpec(World, Payload, Spec, Error))
    {
        return Refuse(Error, Error.Contains(TEXT("names no actor")) ? TEXT("ACTOR_NOT_FOUND") : TEXT("INVALID_ARGUMENT"));
    }
    TSharedPtr<FJsonValue> From = Payload->TryGetField(TEXT("startActor"));
    TActorIterator<APlayerStart> FirstStart(World);
    if (!From.IsValid() && FirstStart)
    {
        From = MakeShared<FJsonValueString>(FirstStart->GetActorLabel());
    }
    FVector Start;
    FString StartName;
    if (!McpReachDetail::PointOf(World, From, Start, StartName))
    {
        return Refuse(From.IsValid() ? FString::Printf(TEXT("startActor '%s' names no actor in the level."), *StartName)
                                     : FString(TEXT("Give startActor: the level has no PlayerStart.")),
                      From.IsValid() ? TEXT("ACTOR_NOT_FOUND") : TEXT("INVALID_ARGUMENT"));
    }
    // The graph covers the start and every lock, key and goal, with room around them for a jump and a fall.
    FBox Bounds(Start, Start);
    TArray<const AActor*> Ignore;
    const auto Cover = [&Bounds](const AActor* Actor)
    {
        FVector Bottom, Top;
        McpReachDetail::FeetOf(*Actor, Bottom, Top);
        Bounds += Bottom;
        Bounds += Top;
    };
    for (const FLockSpec& Lock : Spec.Locks) Cover(Lock.Actor);
    for (const FGoalSpec& Goal : Spec.Goals) Cover(Goal.Actor);
    for (const FKeySpec& Key : Spec.Keys)
    {
        Cover(Key.Actor);
        Ignore.Add(Key.Actor); // a pickup is walked into, not stood on
    }
    for (TActorIterator<APawn> It(World); It; ++It) Ignore.Add(*It);
    const double Margin = McpReach::Reach(Mover, 0.0) + 500.0;
    Bounds = FBox(Bounds.Min - FVector(Margin, Margin, 2000.0),
                  Bounds.Max + FVector(Margin, Margin, McpReach::Apex(Mover) + Mover.HalfHeight * 2.0 + 500.0));
    const double Began = FPlatformTime::Seconds();
    const double Deadline = Began + FMath::Clamp(GetJsonIntField(Payload, TEXT("budgetMs"), 8000), 500, 20000) / 1000.0;
    const int32 MaxCells = FMath::Clamp(GetJsonIntField(Payload, TEXT("maxCells"), 20000), 100, 100000);
    TArray<FString> Types;
    TArray<int32> DoorKeys;
    TArray<bool> DoorConsumes;
    TArray<FBox> Boxes;
    for (const FLockSpec& Lock : Spec.Locks)
    {
        Boxes.Add(BlockingBox(Lock.Actor)); // an empty box when nothing of it blocks the player
        DoorKeys.Add(KeyType(Types, Lock.Key));
        DoorConsumes.Add(Lock.bConsumesKey);
    }
    McpReach::FGraph Graph;
    TArray<FDoor> Doors;
    TArray<int32> LockOf;
    McpLockKey::FProblem Problem;
    McpLockKey::FResult Solved;
    // A floor the player reaches that runs on past the area sampled may hold what the answer lacks: the way round to a
    // goal (a corridor cut off at the rim splits one room in two), or a soft-lock out there. Either answer is tried
    // again over a wider area; a negative one stays unproved, and a playable one says so, if the floor still runs on.
    bool bClipped = false;
    for (int32 Try = 0; Try < 4; ++Try)
    {
        Graph = McpReach::Build(World, Mover, Bounds, MaxCells, Deadline, Ignore);
        const int32 StartRoom = McpReach::NearestNode(Graph, Start, Mover.HalfHeight);
        if (StartRoom == INDEX_NONE)
        {
            return Refuse(FString::Printf(TEXT("Nothing the pawn can stand on is found at the start (%s)."), *StartName), TEXT("NO_START_SURFACE"));
        }
        const int32 Off = Graph.GroupCount;
        FVector Where;
        Doors = DoorSides(Graph, Boxes, Mover.Radius + Graph.Cell * 1.5, Mover.HalfHeight);
        Problem = Pose(Graph, Doors, DoorKeys, DoorConsumes, LockOf);
        Problem.Start = Graph.Group[StartRoom];
        for (const FKeySpec& Key : Spec.Keys)
        {
            Problem.Keys.Add({RoomAt(Graph, Key.Actor, Mover.HalfHeight, Off, Where), KeyType(Types, Key.Key)});
        }
        for (const FGoalSpec& Goal : Spec.Goals)
        {
            Problem.Goals.Add(RoomAt(Graph, Goal.Actor, Mover.HalfHeight, Off, Where));
        }
        Problem.MaxStates = FMath::Clamp(GetJsonIntField(Payload, TEXT("maxStates"), 1000000), 1000, 4000000);
        MarkBypassed(Problem, LockOf, Doors);
        Solved = McpLockKey::Solve(Problem);
        if (!Solved.Error.IsEmpty())
        {
            return Refuse(Solved.Error, TEXT("INVALID_ARGUMENT"));
        }
        bClipped = McpReach::ReachesRim(Graph, Solved.RoomReached);
        if (!bClipped || FPlatformTime::Seconds() > Deadline)
        {
            break;
        }
        Bounds = McpReach::Widen(Bounds, Margin * FMath::Pow(2.0, Try));
    }
    OutResult = McpHandlerUtils::CreateResultObject();
    OutMessage = WriteReply(Spec, Doors, LockOf, Problem, Solved, Graph, Types, StartName, bClipped, OutResult);
    OutResult->SetNumberField(TEXT("ms"), FMath::RoundToDouble((FPlatformTime::Seconds() - Began) * 1000.0));
    return true;
}

bool HandleVerifyLockAndKey(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                            TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
    TSharedPtr<FJsonObject> Result;
    FString Message;
    FString Code = TEXT("NO_WORLD");
    if (!World || !Verify(World, Payload, Result, Message, Code))
    {
        Bridge->SendAutomationError(Socket, RequestId, World ? Message : FString(TEXT("No editor level is open.")), Code);
        return true;
    }
    Bridge->SendAutomationResponse(Socket, RequestId, true, Message, Result);
    return true;
}
} // namespace McpLevelLocks
