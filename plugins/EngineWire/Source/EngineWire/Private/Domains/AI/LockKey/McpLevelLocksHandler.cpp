// Copyright (c) 2025 EngineWire Contributors
//
// verify_lock_and_key (McpLevelLocks.h), read on the game thread (ReadVerify) and solved anywhere (SolveVerify): the
// pawn, the level's locks, keys and goals, its movement graph, the problem they pose and the search (McpLockKey).

#include "Domains/AI/LockKey/McpLevelLocks.h"

#include "EngineUtils.h"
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
// The room the player stands in at an actor (its bounds' Bottom, else its Top: a platform), else Off.
int32 RoomAt(const McpReach::FGraph& Graph, const FVector& Bottom, const FVector& Top, double HalfHeight, int32 Off)
{
    int32 Node = McpReach::NearestNode(Graph, Bottom, HalfHeight);
    Node = Node != INDEX_NONE ? Node : McpReach::NearestNode(Graph, Top, HalfHeight);
    return Node != INDEX_NONE ? Graph.Group[Node] : Off;
}

int32 KeyType(TArray<FString>& Types, const FString& Key)
{
    const int32 Known = Types.IndexOfByPredicate([&Key](const FString& Type) { return Type.Equals(Key, ESearchCase::IgnoreCase); });
    return Known != INDEX_NONE ? Known : Types.Add(Key);
}
} // namespace

bool ReadVerify(UWorld* World, const TSharedPtr<FJsonObject>& Payload, FVerifyRead& Out, FString& OutMessage, FString& OutCode)
{
    const auto Refuse = [&](const FString& Message, const TCHAR* Code)
    {
        OutMessage = Message;
        OutCode = Code;
        return false;
    };
    FString& PawnName = Out.PawnName;
    const ACharacter* Pawn = McpReachDetail::PawnDefaults(World, Payload, PawnName);
    if (!Pawn)
    {
        return Refuse(FString::Printf(TEXT("'%s' is no Character class (the level is read with a Character's movement: pass "
                                           "pawnClass, or give the level a game mode whose default pawn is one)."), *PawnName),
                      TEXT("NOT_A_CHARACTER"));
    }
    Out.Mover = McpReachDetail::MoverOf(*Pawn, *World);
    const McpReach::FMover& Mover = Out.Mover;
    if (Mover.Gravity <= 0.0)
    {
        return Refuse(FString::Printf(TEXT("'%s' falls with no gravity (world gravity times its gravity scale is 0): no jump of it lands, so reach is not modelled."), *PawnName), TEXT("NO_GRAVITY"));
    }
    FSpec& Spec = Out.Spec;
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
    FVector& Start = Out.Start;
    FString& StartName = Out.StartName;
    if (!McpReachDetail::PointOf(World, From, Start, StartName))
    {
        return Refuse(From.IsValid() ? FString::Printf(TEXT("startActor '%s' names no actor in the level."), *StartName)
                                     : FString(TEXT("Give startActor: the level has no PlayerStart.")),
                      From.IsValid() ? TEXT("ACTOR_NOT_FOUND") : TEXT("INVALID_ARGUMENT"));
    }
    // The graph covers the start and every lock, key and goal, with room around them for a jump and a fall.
    FBox& Bounds = Out.Bounds;
    Bounds = FBox(Start, Start);
    TArray<const AActor*>& Ignore = Out.Ignore;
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
    Out.Margin = McpReach::Reach(Mover, 0.0) + 500.0;
    const double Margin = Out.Margin;
    Bounds = FBox(Bounds.Min - FVector(Margin, Margin, 2000.0),
                  Bounds.Max + FVector(Margin, Margin, McpReach::Apex(Mover) + Mover.HalfHeight * 2.0 + 500.0));
    Out.BudgetSeconds = FMath::Clamp(GetJsonIntField(Payload, TEXT("budgetMs"), 8000), 500, 20000) / 1000.0;
    Out.MaxCells = FMath::Clamp(GetJsonIntField(Payload, TEXT("maxCells"), 20000), 100, 100000);
    Out.MaxStates = FMath::Clamp(GetJsonIntField(Payload, TEXT("maxStates"), 1000000), 1000, 4000000);
    for (const FLockSpec& Lock : Spec.Locks)
    {
        Out.Boxes.Add(BlockingBox(Lock.Actor)); // an empty box when nothing of it blocks the player
        Out.DoorKeys.Add(KeyType(Out.Types, Lock.Key));
        Out.DoorConsumes.Add(Lock.bConsumesKey);
    }
    return true;
}

bool SolveVerify(UWorld* World, FVerifyRead& Read, double Began, TSharedPtr<FJsonObject>& OutResult, FString& OutMessage,
                 FString& OutCode, McpAnytime::FWorldWatch* Watch)
{
    const auto Refuse = [&](const FString& Message, const TCHAR* Code)
    {
        OutMessage = Message;
        OutCode = Code;
        return false;
    };
    const FSpec& Spec = Read.Spec;
    const McpReach::FMover& Mover = Read.Mover;
    const FString& StartName = Read.StartName;
    const FVector& Start = Read.Start;
    const TArray<const AActor*>& Ignore = Read.Ignore;
    const TArray<FBox>& Boxes = Read.Boxes;
    const TArray<int32>& DoorKeys = Read.DoorKeys;
    const TArray<bool>& DoorConsumes = Read.DoorConsumes;
    TArray<FString>& Types = Read.Types;
    const double Margin = Read.Margin, Deadline = Began + Read.BudgetSeconds;
    const int32 MaxCells = Read.MaxCells;
    FBox Bounds = Read.Bounds;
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
        Graph = McpReach::Build(World, Mover, Bounds, MaxCells, Deadline, Ignore, Watch);
        const int32 StartRoom = McpReach::NearestNode(Graph, Start, Mover.HalfHeight);
        if (StartRoom == INDEX_NONE)
        {
            return Refuse(FString::Printf(TEXT("Nothing the pawn can stand on is found at the start (%s)."), *StartName), TEXT("NO_START_SURFACE"));
        }
        const int32 Off = Graph.GroupCount;
        Doors = DoorSides(Graph, Boxes, Mover.Radius + Graph.Cell * 1.5, Mover.HalfHeight);
        Problem = Pose(Graph, Doors, DoorKeys, DoorConsumes, LockOf);
        Problem.Start = Graph.Group[StartRoom];
        for (const FKeySpec& Key : Spec.Keys)
        {
            Problem.Keys.Add({RoomAt(Graph, Key.Bottom, Key.Top, Mover.HalfHeight, Off), KeyType(Types, Key.Key)});
        }
        for (const FGoalSpec& Goal : Spec.Goals)
        {
            Problem.Goals.Add(RoomAt(Graph, Goal.Bottom, Goal.Top, Mover.HalfHeight, Off));
        }
        Problem.MaxStates = Read.MaxStates;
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
} // namespace McpLevelLocks
