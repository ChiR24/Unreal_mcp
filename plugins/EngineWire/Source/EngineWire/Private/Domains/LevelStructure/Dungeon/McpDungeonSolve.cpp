// Copyright (c) 2025 EngineWire Contributors
//
// generate_dungeon's search (McpDungeon.h): the layout from clingo, the conflict shrunk to the rules it needs, and
// the independent check over the grid.

#include "Domains/LevelStructure/Dungeon/McpDungeon.h"

#include "HAL/PlatformTime.h"
#include "McpAsp.h"

namespace McpDungeon
{
namespace
{
FIntPoint Cell(const McpAsp::FAtom& Atom, int32 From)
{
    return Atom.Args.Num() >= From + 2 ? FIntPoint(FCString::Atoi(*Atom.Args[From]), FCString::Atoi(*Atom.Args[From + 1])) : FIntPoint::ZeroValue;
}

FLayout Read(const TArray<McpAsp::FAtom>& Model, int32 Keys)
{
    FLayout Out;
    Out.Keys.SetNum(Keys);
    Out.Doors.SetNum(Keys);
    for (const McpAsp::FAtom& Atom : Model)
    {
        const int32 Index = Atom.Args.Num() == 3 ? FCString::Atoi(*Atom.Args[0]) - 1 : 0;
        if (Atom.Name == TEXT("floor")) Out.Floor.Add(Cell(Atom, 0));
        else if (Atom.Name == TEXT("start")) Out.Start = Cell(Atom, 0);
        else if (Atom.Name == TEXT("goal")) Out.Goal = Cell(Atom, 0);
        else if (Atom.Name == TEXT("treasure")) Out.Treasures.Add(Cell(Atom, 0));
        else if (Atom.Name == TEXT("key") && Out.Keys.IsValidIndex(Index)) Out.Keys[Index] = Cell(Atom, 1);
        else if (Atom.Name == TEXT("door") && Out.Doors.IsValidIndex(Index)) Out.Doors[Index] = Cell(Atom, 1);
    }
    Out.Treasures.Sort([](const FIntPoint& A, const FIntPoint& B) { return A.X != B.X ? A.X < B.X : A.Y < B.Y; });
    return Out;
}

McpAsp::FResult Run(const FSpec& Spec, const TArray<FString>& Active, double Budget)
{
    McpAsp::FRequest Request;
    Request.Program = Program(Spec);
    // Randomized so each seed gives its own dungeon (the measured generator's settings).
    Request.Options = {FString::Printf(TEXT("--seed=%d"), Spec.Seed), TEXT("--rand-freq=0.2"), TEXT("--sign-def=rnd")};
    Request.BudgetSeconds = Budget;
    for (const FString& Name : RuleNames())
    {
        (Active.Contains(Name) ? Request.Assume : Request.AssumeNot).Add(FString::Printf(TEXT("rule(%s)"), *Name));
    }
    return McpAsp::Solve(Request);
}

FString RuleOf(const FString& Atom)
{
    return Atom.Mid(5).LeftChop(1); // rule(Name) -> Name
}

// Breadth-first from Start with the cells in Shut closed.
TSet<FIntPoint> Reached(const FLayout& Layout, const TSet<FIntPoint>& Shut)
{
    TSet<FIntPoint> Seen{Layout.Start};
    TArray<FIntPoint> Queue{Layout.Start};
    for (int32 Head = 0; Head < Queue.Num(); ++Head)
    {
        for (const FIntPoint& Step : {FIntPoint(1, 0), FIntPoint(-1, 0), FIntPoint(0, 1), FIntPoint(0, -1)})
        {
            const FIntPoint Next = Queue[Head] + Step;
            if (Layout.Floor.Contains(Next) && !Shut.Contains(Next) && !Seen.Contains(Next))
            {
                Seen.Add(Next);
                Queue.Add(Next);
            }
        }
    }
    return Seen;
}
} // namespace

FGenerated Generate(const FSpec& Spec)
{
    FGenerated Out;
    const double Began = FPlatformTime::Seconds();
    const TArray<TPair<TArray<FString>, FString>> Counted = Lint(Spec);
    if (Counted.Num() > 0)
    {
        // The smallest conflict is the answer (each is minimal by its counting); the others are named in why.
        int32 Best = 0;
        for (int32 Index = 1; Index < Counted.Num(); ++Index)
        {
            if (Counted[Index].Key.Num() < Counted[Best].Key.Num()) Best = Index;
        }
        Out.Outcome = EOutcome::Impossible;
        Out.Conflict = Counted[Best].Key;
        Out.Why = Counted[Best].Value;
        for (int32 Index = 0; Index < Counted.Num(); ++Index)
        {
            if (Index != Best) Out.Why += FString::Printf(TEXT("; also %s (%s)"), *Counted[Index].Value, *FString::Join(Counted[Index].Key, TEXT(", ")));
        }
        Out.bMinimal = true;
        return Out;
    }
    const double Deadline = Began + Spec.BudgetSeconds;
    const McpAsp::FResult First = Run(Spec, RuleNames(), Spec.BudgetSeconds);
    Out.Seconds = FPlatformTime::Seconds() - Began;
    if (First.Outcome == McpAsp::EOutcome::Sat)
    {
        Out.Outcome = EOutcome::Layout;
        Out.Layout = Read(First.Models[0], Spec.Keys);
        const TArray<FString> Failed = Check(Out.Layout, Spec);
        if (Failed.Num() > 0)
        {
            Out.Outcome = EOutcome::Error;
            Out.Why = TEXT("The layout failed the independent check (") + FString::Join(Failed, TEXT(", ")) + TEXT(")");
        }
        return Out;
    }
    if (First.Outcome != McpAsp::EOutcome::Unsat)
    {
        Out.Outcome = First.Outcome == McpAsp::EOutcome::Timeout ? EOutcome::Timeout : EOutcome::Error;
        Out.Why = First.Error;
        return Out;
    }
    // Shrink the conflict: a rule whose removal leaves it impossible is not needed for it. A try that runs out of
    // time keeps its rule, and the conflict is then not proved smallest.
    Out.Outcome = EOutcome::Impossible;
    for (const FString& Atom : First.Core) Out.Conflict.Add(RuleOf(Atom));
    Out.bMinimal = true;
    for (int32 Index = 0; Index < Out.Conflict.Num();)
    {
        TArray<FString> Without = Out.Conflict;
        Without.RemoveAt(Index);
        const double Left = Deadline - FPlatformTime::Seconds();
        const McpAsp::FResult Try = Left > 0.05 ? Run(Spec, Without, Left) : McpAsp::FResult();
        if (Try.Outcome == McpAsp::EOutcome::Unsat)
        {
            Out.Conflict = Without;
            continue;
        }
        Out.bMinimal &= Try.Outcome == McpAsp::EOutcome::Sat;
        ++Index;
    }
    Out.Seconds = FPlatformTime::Seconds() - Began;
    return Out;
}

TArray<FString> Check(const FLayout& Layout, const FSpec& Spec)
{
    TArray<FString> Fails;
    TSet<FIntPoint> Items{Layout.Start, Layout.Goal};
    int32 Count = 2;
    for (const TArray<FIntPoint>* List : {&Layout.Keys, &Layout.Doors, &Layout.Treasures})
    {
        for (const FIntPoint& Point : *List) { Items.Add(Point); ++Count; }
    }
    bool bOnFloor = true;
    for (const FIntPoint& Point : Items) bOnFloor &= Layout.Floor.Contains(Point);
    if (Items.Num() != Count || !bOnFloor) Fails.Add(TEXT("items"));
    // Holding keys 1..P, doors P+1.. are shut: key P+1 must be reached then, and not with one door fewer open.
    TArray<TSet<FIntPoint>> Phase;
    for (int32 P = 0; P <= Spec.Keys; ++P)
    {
        TSet<FIntPoint> Shut;
        for (int32 Door = P; Door < Layout.Doors.Num(); ++Door) Shut.Add(Layout.Doors[Door]);
        Phase.Add(Reached(Layout, Shut));
    }
    for (int32 Key = 0; Key < Layout.Keys.Num(); ++Key)
    {
        if (!Phase[Key].Contains(Layout.Keys[Key])) Fails.Add(FString::Printf(TEXT("key_%d_unreachable"), Key + 1));
        if (Key > 0 && Phase[Key - 1].Contains(Layout.Keys[Key])) Fails.Add(FString::Printf(TEXT("door_%d_skippable"), Key));
    }
    if (Spec.Keys > 0 && Phase[Spec.Keys - 1].Contains(Layout.Goal)) Fails.Add(FString::Printf(TEXT("door_%d_skippable"), Spec.Keys));
    if (!Phase.Last().Contains(Layout.Goal)) Fails.Add(TEXT("goal_unreachable"));
    for (const FIntPoint& Point : Layout.Treasures)
    {
        if (!Phase.Last().Contains(Point)) { Fails.Add(TEXT("treasure_unreachable")); break; }
    }
    if (Layout.Treasures.Num() != Spec.Treasures) Fails.Add(TEXT("treasure_count"));
    if (Layout.Floor.Num() < Spec.MinFloor || Layout.Floor.Num() > Spec.MaxFloor) Fails.Add(TEXT("floor_count"));
    if (FMath::Abs(Layout.Start.X - Layout.Goal.X) + FMath::Abs(Layout.Start.Y - Layout.Goal.Y) < Spec.MinDistance) Fails.Add(TEXT("goal_too_close"));
    if (Phase.Last().Num() != Layout.Floor.Num()) Fails.Add(TEXT("pockets"));
    return Fails;
}

TArray<FString> Rows(const FLayout& Layout, const FSpec& Spec)
{
    TArray<FString> Out;
    for (int32 Y = Spec.Height; Y >= 1; --Y)
    {
        FString Row;
        for (int32 X = 1; X <= Spec.Width; ++X)
        {
            const FIntPoint At(X, Y);
            const int32 Key = Layout.Keys.IndexOfByKey(At);
            const int32 Door = Layout.Doors.IndexOfByKey(At);
            Row += At == Layout.Start ? TEXT('S') : At == Layout.Goal ? TEXT('G') : Key != INDEX_NONE ? TCHAR('a' + Key)
                 : Door != INDEX_NONE ? TCHAR('A' + Door) : Layout.Treasures.Contains(At) ? TEXT('T')
                 : Layout.Floor.Contains(At) ? TEXT('.') : TEXT('#');
        }
        Out.Add(Row);
    }
    return Out;
}
} // namespace McpDungeon
