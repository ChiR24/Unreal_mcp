// Copyright (c) 2025 EngineWire Contributors
//
// verify_lock_and_key's reply (McpLevelLocks.h): the verdict, each lock, key and goal, and the plays found, step by step.

#include "Domains/AI/LockKey/McpLevelLocks.h"

namespace McpLevelLocks
{
namespace
{
using FRows = TArray<TSharedPtr<FJsonValue>>;

FString RoomName(const McpReach::FGraph& Graph, int32 Room)
{
    return Room >= Graph.GroupCount ? FString(TEXT("off the floor")) : FString::Printf(TEXT("room %d"), Room);
}

// The feet in Room nearest Point: where a play that goes through a door into Room stands just past it.
FVector NearestIn(const McpReach::FGraph& Graph, int32 Room, const FVector& Point)
{
    int32 Best = INDEX_NONE;
    for (int32 Node = 0; Node < Graph.Feet.Num(); ++Node)
    {
        if (Graph.Group[Node] == Room && (Best == INDEX_NONE || FVector::DistSquared(Graph.Feet[Node], Point) < FVector::DistSquared(Graph.Feet[Best], Point)))
        {
            Best = Node;
        }
    }
    return Best == INDEX_NONE ? Point : Graph.Feet[Best];
}

// The control_editor playtest leg that plays a step in the running game: a walk to Goal, the floor by the key, beside
// the door, just past it, or a jump's landing. Played in order, a game whose doors do not open for the key fails the leg.
TSharedPtr<FJsonObject> Leg(const FVector& Goal, double AcceptRadius)
{
    TSharedPtr<FJsonObject> Point = MakeShared<FJsonObject>();
    Point->SetNumberField(TEXT("x"), FMath::RoundToDouble(Goal.X));
    Point->SetNumberField(TEXT("y"), FMath::RoundToDouble(Goal.Y));
    Point->SetNumberField(TEXT("z"), FMath::RoundToDouble(Goal.Z));
    TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    Out->SetObjectField(TEXT("goal"), Point);
    Out->SetNumberField(TEXT("acceptRadius"), FMath::RoundToDouble(AcceptRadius));
    return Out;
}

// Steps as rows and the same in words. A walk is the fall or jump that first joins the two rooms.
FRows Steps(const FSpec& Spec, const TArray<int32>& LockOf, const McpLockKey::FProblem& Problem, const McpReach::FGraph& Graph,
            const TArray<FString>& Types, const TArray<McpLockKey::FStep>& Play, FString& OutWords)
{
    FRows Rows;
    TArray<FString> Words;
    int32 Room = Problem.Start;
    for (const McpLockKey::FStep& Step : Play)
    {
        TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        FString Text;
        switch (Step.Kind)
        {
        case McpLockKey::EStep::Take:
            Row->SetStringField(TEXT("do"), TEXT("take"));
            Row->SetStringField(TEXT("actor"), Spec.Keys[Step.Index].Name);
            Text = FString::Printf(TEXT("take %s (%s)"), *Spec.Keys[Step.Index].Name, *Spec.Keys[Step.Index].Key);
            // To the floor nearest the key: a pickup that blocks carves the nav mesh under itself.
            Row->SetObjectField(TEXT("playtest"), Leg(NearestIn(Graph, Room, Spec.Keys[Step.Index].Location), 40.0));
            break;
        case McpLockKey::EStep::Open:
        case McpLockKey::EStep::Through:
        {
            const FLockSpec& Lock = Spec.Locks[LockOf[Step.Index]];
            const bool bOpen = Step.Kind == McpLockKey::EStep::Open;
            Row->SetStringField(TEXT("do"), bOpen ? TEXT("open") : TEXT("through"));
            Row->SetStringField(TEXT("actor"), Lock.Name);
            Text = bOpen ? FString::Printf(TEXT("open %s with a %s key%s"), *Lock.Name, *Types[Problem.Locks[Step.Index].KeyType],
                                           Lock.bConsumesKey ? TEXT(", spending it") : TEXT(""))
                         : FString::Printf(TEXT("go through %s into %s"), *Lock.Name, *RoomName(Graph, Step.Room));
            // The door blocks its own middle: open walks to the floor beside it on this side, through to the floor just
            // past it on the other. Through is reached only past the door: within half the way back to this side's floor
            // (a 100 cm radius around a point 1 m past a thin door took in the pawn still waiting in front of it).
            const FVector Door = Lock.Location;
            const FVector Goal = NearestIn(Graph, bOpen ? Room : Step.Room, Door);
            const double Past = FMath::Clamp(FVector::Dist2D(Goal, NearestIn(Graph, Room, Goal)) * 0.5, 10.0, 100.0);
            Row->SetObjectField(TEXT("playtest"), Leg(Goal, bOpen ? 40.0 : Past));
            break;
        }
        case McpLockKey::EStep::Walk:
        {
            const McpReach::FJump* Move = Graph.Out.IsValidIndex(Room) ? Graph.Out[Room].Find(Step.Room) : nullptr;
            const bool bUp = Move && Graph.Feet[Move->To].Z > Graph.Feet[Move->From].Z + 1.0;
            Row->SetStringField(TEXT("do"), bUp ? TEXT("jump") : TEXT("drop"));
            if (Move)
            {
                Row->SetArrayField(TEXT("takeOff"), McpReachDetail::Vec(Graph.Feet[Move->From]));
                Row->SetArrayField(TEXT("landing"), McpReachDetail::Vec(Graph.Feet[Move->To]));
                Row->SetObjectField(TEXT("playtest"), Leg(Graph.Feet[Move->To], 100.0));
            }
            Text = FString::Printf(TEXT("%s into %s"), bUp ? TEXT("jump up") : TEXT("drop or jump across"), *RoomName(Graph, Step.Room));
            break;
        }
        }
        Room = Step.Kind == McpLockKey::EStep::Take || Step.Kind == McpLockKey::EStep::Open ? Room : Step.Room;
        Row->SetNumberField(TEXT("room"), Step.Room);
        Row->SetStringField(TEXT("text"), Text);
        Rows.Add(MakeShared<FJsonValueObject>(Row));
        Words.Add(Text);
    }
    OutWords = FString::Join(Words, TEXT(", "));
    return Rows;
}

const TCHAR* SideName(ESide Side)
{
    return Side == ESide::Door ? TEXT("door") : Side == ESide::Bypassed ? TEXT("bypassed") : TEXT("nowhere");
}
} // namespace

FString WriteReply(const FSpec& Spec, const TArray<FDoor>& Doors, const TArray<int32>& LockOf, const McpLockKey::FProblem& Problem,
                   const McpLockKey::FResult& Solved, const McpReach::FGraph& Graph, const TArray<FString>& Types,
                   const FString& StartName, bool bClipped, const TSharedPtr<FJsonObject>& Result)
{
    FRows Locks, Keys, Goals;
    TArray<FString> Notes, Missed;
    for (int32 Index = 0; Index < Doors.Num(); ++Index)
    {
        const FDoor& Door = Doors[Index];
        TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("actor"), Spec.Locks[Index].Name);
        Row->SetStringField(TEXT("key"), Spec.Locks[Index].Key);
        Row->SetBoolField(TEXT("consumesKey"), Spec.Locks[Index].bConsumesKey);
        Row->SetStringField(TEXT("status"), SideName(Door.Side));
        Row->SetNumberField(TEXT("sides"), Door.Sides);
        const int32 Lock = LockOf.IndexOfByKey(Index);
        if (Lock != INDEX_NONE)
        {
            Row->SetArrayField(TEXT("between"), FRows{MakeShared<FJsonValueNumber>(Door.A), MakeShared<FJsonValueNumber>(Door.B)});
            Row->SetBoolField(TEXT("opened"), Solved.LockOpened[Lock]);
        }
        Locks.Add(MakeShared<FJsonValueObject>(Row));
        if (Door.Side == ESide::Bypassed)
        {
            Notes.Add(FString::Printf(TEXT("%s locks nothing: the floor runs on past it, or a drop or jump gets around it."), *Spec.Locks[Index].Name));
        }
        else if (Door.Side == ESide::Nowhere)
        {
            Notes.Add(FString::Printf(TEXT("%s stands where the player never stands beside it."), *Spec.Locks[Index].Name));
        }
        else if (Door.Sides > 2)
        {
            Notes.Add(FString::Printf(TEXT("%s touches %d rooms; it is read as joining the two with the most floor beside it."), *Spec.Locks[Index].Name, Door.Sides));
        }
    }
    for (int32 Index = 0; Index < Spec.Keys.Num(); ++Index)
    {
        TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("actor"), Spec.Keys[Index].Name);
        Row->SetStringField(TEXT("key"), Spec.Keys[Index].Key);
        Row->SetStringField(TEXT("room"), RoomName(Graph, Problem.Keys[Index].Room));
        Row->SetBoolField(TEXT("taken"), Solved.KeyTaken[Index]);
        Keys.Add(MakeShared<FJsonValueObject>(Row));
    }
    for (int32 Index = 0; Index < Spec.Goals.Num(); ++Index)
    {
        TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("actor"), Spec.Goals[Index].Name);
        Row->SetStringField(TEXT("room"), RoomName(Graph, Problem.Goals[Index]));
        Row->SetBoolField(TEXT("reached"), Solved.GoalReached[Index]);
        Goals.Add(MakeShared<FJsonValueObject>(Row));
        if (!Solved.GoalReached[Index])
        {
            Missed.Add(Spec.Goals[Index].Name + (Problem.Goals[Index] >= Graph.GroupCount ? TEXT(" (nothing the player stands on is near it)") : TEXT("")));
        }
    }
    Result->SetArrayField(TEXT("locks"), Locks);
    Result->SetArrayField(TEXT("keys"), Keys);
    Result->SetArrayField(TEXT("goals"), Goals);
    FString Play;
    Result->SetArrayField(TEXT("witness"), Steps(Spec, LockOf, Problem, Graph, Types, Solved.Witness, Play));
    FString Message;
    FString Verdict;
    if (!Solved.bExhausted)
    {
        Verdict = TEXT("inconclusive");
        Message = FString::Printf(TEXT("Inconclusive: the search stopped at maxStates %d before every order of play was tried."), Problem.MaxStates);
    }
    else if (Missed.Num() > 0)
    {
        Verdict = TEXT("goal_unreachable");
        Message = FString::Printf(TEXT("Not finishable from %s: no order of play reaches %s."), *StartName, *FString::Join(Missed, TEXT(", ")));
    }
    else if (!Solved.bAllGoals)
    {
        Verdict = TEXT("goal_unreachable");
        Message = FString::Printf(TEXT("Not finishable from %s: each goal can be reached, but no one play reaches them all (a key spent on "
                                       "one door is missing at another)."), *StartName);
    }
    else if (Solved.bSoftLock)
    {
        Verdict = TEXT("soft_lock");
        FString Trap;
        TSharedPtr<FJsonObject> SoftLock = MakeShared<FJsonObject>();
        SoftLock->SetArrayField(TEXT("steps"), Steps(Spec, LockOf, Problem, Graph, Types, Solved.SoftLockTrace, Trap));
        TArray<FString> Lost;
        for (const int32 Goal : Solved.SoftLockMissing) Lost.Add(Spec.Goals[Goal].Name);
        FRows LostRows;
        for (const FString& Name : Lost) LostRows.Add(MakeShared<FJsonValueString>(Name));
        SoftLock->SetArrayField(TEXT("stranded"), LostRows);
        Result->SetObjectField(TEXT("softLock"), SoftLock);
        Message = FString::Printf(TEXT("Soft-lock: a player who plays %s can no longer reach %s."), Trap.IsEmpty() ? TEXT("nothing at all") : *Trap,
                                  *FString::Join(Lost, TEXT(", ")));
    }
    else
    {
        Verdict = TEXT("playable");
        Message = FString::Printf(TEXT("Playable from %s: every goal is reached and no order of play strands the player (%d states). "
                                       "Shortest play: %s."), *StartName, Solved.States, Play.IsEmpty() ? TEXT("walk there") : *Play);
    }
    if (bClipped)
    {
        // The floor the player reaches runs on past the widest area sampled: a way out of a dead end may lie there.
        Result->SetBoolField(TEXT("areaClipped"), true);
        if (Verdict != TEXT("playable") && Verdict != TEXT("inconclusive"))
        {
            Verdict = TEXT("inconclusive");
            Message += TEXT(" Not proved: the floor the player reaches runs on past the widest area searched, and a way round may "
                            "lie there.");
        }
        else if (Verdict == TEXT("playable"))
        {
            Message += TEXT(" The floor runs on past the area searched: a soft-lock out there is not ruled out.");
        }
    }
    if (Graph.bBudget)
    {
        Verdict = TEXT("inconclusive");
        Message += TEXT(" The time ran out before every jump was tried, so a way in or out may be missing: raise budgetMs.");
        Result->SetBoolField(TEXT("budgetExhausted"), true);
    }
    Result->SetStringField(TEXT("verdict"), Verdict);
    Result->SetNumberField(TEXT("states"), Solved.States);
    Result->SetBoolField(TEXT("exhausted"), Solved.bExhausted);
    Result->SetNumberField(TEXT("rooms"), Graph.GroupCount);
    Result->SetNumberField(TEXT("surfaces"), Graph.Feet.Num());
    Result->SetNumberField(TEXT("cellSize"), FMath::RoundToDouble(Graph.Cell));
    return Notes.Num() > 0 ? Message + TEXT(" ") + FString::Join(Notes, TEXT(" ")) : Message;
}
} // namespace McpLevelLocks
