// unreachable_focus and focus_trap findings of audit_widget (see McpWidgetAudit.h). Directional navigation as Slate
// runs it: the focused widget's rule for the direction, else the first ancestor with a rule that is not Escape, decides
// the boundary. Explicit goes to its widget; Stop searches inside the boundary and stays when nothing is there; Wrap
// searches inside it and, finding nothing, comes round from the opposite edge; with only Escape the boundary is the
// screen. The search takes the nearest focusable widget ahead that shares the band of the focused one across the
// direction of travel. Every widget focus can reach is then searched with McpModelCheck from the first focusable one.
#include "Domains/WidgetAuthoring/Audit/McpWidgetAudit.h"

#include "Foundation/Solvers/ModelCheck/McpModelCheck.h"

namespace McpWidgetAudit
{
namespace
{
const TCHAR* DirectionName[4] = {TEXT("left"), TEXT("right"), TEXT("up"), TEXT("down")};

// How far Candidate lies ahead of From in Direction, or a negative number when it is not ahead within the band.
double Ahead(const FBox2D& From, const FBox2D& Candidate, int32 Direction)
{
    const bool bHorizontal = Direction < 2;
    const double BandMin = bHorizontal ? From.Min.Y : From.Min.X;
    const double BandMax = bHorizontal ? From.Max.Y : From.Max.X;
    const double CandMin = bHorizontal ? Candidate.Min.Y : Candidate.Min.X;
    const double CandMax = bHorizontal ? Candidate.Max.Y : Candidate.Max.X;
    if (CandMax <= BandMin || CandMin >= BandMax)
    {
        return -1.0;
    }
    switch (Direction)
    {
    case 0: return Candidate.Max.X <= From.Min.X + 0.5 ? From.Min.X - Candidate.Max.X : -1.0;
    case 1: return Candidate.Min.X >= From.Max.X - 0.5 ? Candidate.Min.X - From.Max.X : -1.0;
    case 2: return Candidate.Max.Y <= From.Min.Y + 0.5 ? From.Min.Y - Candidate.Max.Y : -1.0;
    default: return Candidate.Min.Y >= From.Max.Y - 0.5 ? Candidate.Min.Y - From.Max.Y : -1.0;
    }
}

struct FNavigator
{
    const TArray<FItem>& Items;
    FBox2D Screen;
    bool bCustom = false;

    bool Inside(const FBox2D& Boundary, int32 Item) const
    {
        return Boundary.IsInside(Items[Item].Rect.GetCenter());
    }

    int32 Search(int32 From, int32 Direction, const FBox2D& Boundary, bool bWrap) const
    {
        int32 Best = INDEX_NONE;
        double BestDistance = TNumericLimits<double>::Max();
        // Wrapping: search again from a box just past the opposite edge of the boundary, in the same band.
        FBox2D Origin = Items[From].Rect;
        if (bWrap)
        {
            const FVector2D Size = Origin.GetSize();
            switch (Direction)
            {
            case 0: Origin = FBox2D(FVector2D(Boundary.Max.X, Origin.Min.Y), FVector2D(Boundary.Max.X + Size.X, Origin.Max.Y)); break;
            case 1: Origin = FBox2D(FVector2D(Boundary.Min.X - Size.X, Origin.Min.Y), FVector2D(Boundary.Min.X, Origin.Max.Y)); break;
            case 2: Origin = FBox2D(FVector2D(Origin.Min.X, Boundary.Max.Y), FVector2D(Origin.Max.X, Boundary.Max.Y + Size.Y)); break;
            default: Origin = FBox2D(FVector2D(Origin.Min.X, Boundary.Min.Y - Size.Y), FVector2D(Origin.Max.X, Boundary.Min.Y)); break;
            }
        }
        for (int32 Index = 0; Index < Items.Num(); ++Index)
        {
            const double Distance = Index == From || !Items[Index].bFocusable || !Inside(Boundary, Index) ? -1.0 : Ahead(Origin, Items[Index].Rect, Direction);
            if (Distance >= 0.0 && Distance < BestDistance)
            {
                Best = Index;
                BestDistance = Distance;
            }
        }
        return Best;
    }

    int32 Named(const FString& Name) const
    {
        return Items.IndexOfByPredicate([&Name](const FItem& Item) { return Item.Name == Name && Item.bFocusable; });
    }

    // Where pressing Direction on From moves focus; INDEX_NONE: it stays.
    int32 Move(int32 From, int32 Direction)
    {
        TArray<int32> Path = {From};
        Path.Append(Items[From].Ancestors);
        for (const int32 At : Path)
        {
            const FString& Rule = Items[At].Nav[Direction];
            if (Rule.IsEmpty())
            {
                continue;
            }
            if (Rule == TEXT("custom"))
            {
                bCustom = true;
                return INDEX_NONE;
            }
            if (Rule == TEXT("explicit"))
            {
                return Named(Items[At].NavTo[Direction]);
            }
            const int32 Found = Search(From, Direction, Items[At].Rect, false);
            return Found != INDEX_NONE || Rule == TEXT("stop") ? Found : Search(From, Direction, Items[At].Rect, true);
        }
        return Search(From, Direction, Screen, false);
    }
};
} // namespace

bool CheckFocus(const TArray<FItem>& Items, FIntPoint Size, TArray<FFinding>& Out)
{
    TArray<int32> Focusable;
    for (int32 Index = 0; Index < Items.Num(); ++Index)
    {
        if (Items[Index].bFocusable)
        {
            Focusable.Add(Index);
        }
    }
    if (Focusable.Num() < 2)
    {
        return true;
    }
    FNavigator Navigator{Items, FBox2D(FVector2D::ZeroVector, FVector2D(Size))};
    McpModelCheck::FModel Model;
    Model.Initial.Loc = Focusable[0];
    Model.Successors = [&Navigator](const McpModelCheck::FState& State, TArray<McpModelCheck::FMove>& Moves)
    {
        for (int32 Direction = 0; Direction < 4; ++Direction)
        {
            const int32 To = Navigator.Move(State.Loc, Direction);
            if (To != INDEX_NONE && To != State.Loc)
            {
                McpModelCheck::FMove& Move = Moves.AddDefaulted_GetRef();
                Move.Label = Direction;
                Move.To.Loc = To;
            }
        }
    };
    Model.IsTerminal = [](const McpModelCheck::FState&) { return true; };
    for (const int32 Target : Focusable)
    {
        Model.Goals.Add([Target](const McpModelCheck::FState& State) { return State.Loc == Target; });
    }
    const McpModelCheck::FResult Result = McpModelCheck::Check(Model);
    if (Navigator.bCustom || !Result.Error.IsEmpty())
    {
        return false;
    }
    auto Play = [&Items](const McpModelCheck::FTrace& Trace)
    {
        TArray<FString> Steps;
        for (int32 Step = 0; Step < Trace.Labels.Num(); ++Step)
        {
            Steps.Add(FString::Printf(TEXT("%s to %s"), DirectionName[Trace.Labels[Step]], *Items[Trace.States[Step + 1].Loc].Name));
        }
        return Steps.Num() > 0 ? FString::Join(Steps, TEXT(", ")) : FString(TEXT("the first focus"));
    };
    TMap<int32, TArray<FString>> Traps; // the widget focus gets stuck on, and what it can no longer reach
    TMap<int32, FString> TrapPlay;
    for (int32 Goal = 0; Goal < Focusable.Num(); ++Goal)
    {
        const FItem& Item = Items[Focusable[Goal]];
        if (!Result.Goals[Goal].bReachable)
        {
            FFinding& Finding = Out.AddDefaulted_GetRef();
            Finding.Kind = TEXT("unreachable_focus");
            Finding.Severity = 2;
            Finding.Widget = Item.Name;
            Finding.Rect = Item.Rect;
            Finding.Detail = FString::Printf(TEXT("no gamepad or arrow-key navigation from %s reaches it"), *Items[Focusable[0]].Name);
        }
        else if (Result.Goals[Goal].bSoftLock)
        {
            const int32 Stuck = Result.Goals[Goal].SoftLock.States.Last().Loc;
            Traps.FindOrAdd(Stuck).Add(Item.Name);
            TrapPlay.Add(Stuck, Play(Result.Goals[Goal].SoftLock));
        }
    }
    for (const TPair<int32, TArray<FString>>& Trap : Traps)
    {
        FFinding& Finding = Out.AddDefaulted_GetRef();
        Finding.Kind = TEXT("focus_trap");
        Finding.Severity = 3;
        Finding.Widget = Items[Trap.Key].Name;
        Finding.Other = Trap.Value[0];
        Finding.Rect = Items[Trap.Key].Rect;
        Finding.Detail = FString::Printf(TEXT("after %s, focus can no longer reach %s"), *TrapPlay[Trap.Key], *FString::Join(Trap.Value, TEXT(", ")));
    }
    return true;
}
} // namespace McpWidgetAudit
