// Copyright (c) 2025 EngineWire Contributors
//
// The report of a puzzle (McpPuzzle.h): the platforms, the body, every proven move between platforms (and every jump
// that holds only for part of the body's box), the elements, and the plan step by step, or the conflict, the platforms
// the body can reach at all and the jumps that fall short on the way out of them.

#include "Puzzle/McpPuzzle.h"

#include "Foundation/BridgeHelpers/Responses/McpFindings.h"

namespace McpPuzzle
{
namespace
{
const TCHAR* ReachName(EReach R) { return R == EReach::All ? TEXT("proven") : R == EReach::Some ? TEXT("some bodies") : TEXT("no"); }

TArray<TSharedPtr<FJsonValue>> Pair(double A, double B) { return {MakeShared<FJsonValueNumber>(A), MakeShared<FJsonValueNumber>(B)}; }

TSharedPtr<FJsonValue> JumpRow(const FSpec& Spec, const FMoves& M, int32 A, int32 B, const TCHAR* Kind, const FJump& J)
{
    const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
    Row->SetStringField(TEXT("from"), Spec.Platforms[A].Name), Row->SetStringField(TEXT("to"), Spec.Platforms[B].Name);
    Row->SetStringField(TEXT("kind"), Kind);
    Row->SetStringField(TEXT("reach"), ReachName(J.Reach));
    Row->SetNumberField(TEXT("gapCm"), McpFindings::Round(M.G(A, B).Dist, 0.1));
    Row->SetNumberField(TEXT("riseCm"), McpFindings::Round(Spec.Platforms[B].Top - Spec.Platforms[A].Top - (FCString::Strcmp(Kind, TEXT("step")) == 0 ? Spec.CrateCm : 0.0), 0.1));
    if (J.Reach == EReach::All)
    {
        Row->SetNumberField(TEXT("launchSpeed"), McpFindings::Round(J.LaunchSpeed, 0.1));
        Row->SetArrayField(TEXT("takeoffBackCm"), Pair(McpFindings::Round(J.Band.Lo, 0.1), McpFindings::Round(J.Band.Hi, 0.1)));
    }
    return MakeShared<FJsonValueObject>(Row);
}
} // namespace

FString Describe(const FSpec& Spec, const FAction& A)
{
    auto P = [&Spec](int32 I) { return Spec.Platforms.IsValidIndex(I) ? Spec.Platforms[I].Name : FString(TEXT("?")); };
    auto Place = [&](int32 I, bool bPlate) { return bPlate && Spec.Plates.IsValidIndex(I) ? TEXT("plate ") + Spec.Plates[I].Name : P(I); };
    const FString Crate = Spec.Crates.IsValidIndex(A.Crate) ? Spec.Crates[A.Crate].Name : FString(TEXT("a crate"));
    switch (A.Kind)
    {
    case FAction::Walk: return FString::Printf(TEXT("walk from %s to %s"), *P(A.From), *P(A.To));
    case FAction::Jump: return FString::Printf(TEXT("jump from %s to %s"), *P(A.From), *P(A.To));
    case FAction::Step: return FString::Printf(TEXT("climb %s and jump from it to %s"), *Crate, *P(A.To));
    case FAction::Bridge: return FString::Printf(TEXT("cross %s to %s"), Spec.Bridges.IsValidIndex(A.Via) ? *Spec.Bridges[A.Via].Name : TEXT("the bridge"), *P(A.To));
    default: return FString::Printf(TEXT("shove %s from %s onto %s"), *Crate, *Place(A.From, A.bFromPlate), *Place(A.To, A.bToPlate));
    }
}

TSharedPtr<FJsonObject> Report(const FSpec& Spec, const FMoves& M, const FPlan& Plan)
{
    const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    const int32 N = M.N;
    TArray<TSharedPtr<FJsonValue>> Platforms;
    for (int32 P = 0; P < N; ++P)
    {
        const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("name"), Spec.Platforms[P].Name);
        Row->SetNumberField(TEXT("topCm"), McpFindings::Round(Spec.Platforms[P].Top, 0.1));
        Row->SetNumberField(TEXT("crateSpots"), M.Slots[P]);
        Row->SetBoolField(TEXT("crateClimbable"), M.Climb[P].Reach == EReach::All);
        Platforms.Add(MakeShared<FJsonValueObject>(Row));
    }
    Out->SetArrayField(TEXT("platforms"), Platforms);
    const TSharedPtr<FJsonObject> Body = MakeShared<FJsonObject>();
    Body->SetArrayField(TEXT("jumpZVelocity"), Pair(Spec.Body.Jump.Lo, Spec.Body.Jump.Hi));
    Body->SetArrayField(TEXT("gravity"), Pair(Spec.Body.Gravity.Lo, Spec.Body.Gravity.Hi));
    Body->SetArrayField(TEXT("runSpeed"), Pair(Spec.Body.Speed.Lo, Spec.Body.Speed.Hi));
    Body->SetNumberField(TEXT("radiusCm"), Spec.Body.Radius), Body->SetNumberField(TEXT("stepCm"), Spec.Body.StepCm);
    if (!Spec.Body.ClassPath.IsEmpty())
    {
        Body->SetStringField(TEXT("classPath"), Spec.Body.ClassPath);
    }
    Out->SetObjectField(TEXT("character"), Body);
    // every move between platforms the body can make, and the jumps that hold for part of its box only
    TArray<TSharedPtr<FJsonValue>> Moves, Partial;
    for (int32 A = 0; A < N; ++A)
    {
        for (int32 B = 0; B < N; ++B)
        {
            const int32 I = A * N + B;
            if (A == B || M.Gap[I].Dist < 0.0)
            {
                continue;
            }
            if (M.Walk[I])
            {
                Moves.Add(JumpRow(Spec, M, A, B, TEXT("walk"), FJump{EReach::All}));
            }
            for (const TPair<const TCHAR*, const FJump*> Kind : {TPair<const TCHAR*, const FJump*>(TEXT("jump"), &M.Jump[I]), TPair<const TCHAR*, const FJump*>(TEXT("step"), &M.Step[I])})
            {
                (Kind.Value->Reach == EReach::All ? Moves : Partial).Add(Kind.Value->Reach == EReach::None ? nullptr : JumpRow(Spec, M, A, B, Kind.Key, *Kind.Value));
            }
        }
    }
    // jumps the body would make but for a platform in the way
    TArray<TSharedPtr<FJsonValue>> Over;
    for (int32 I = 0; I < N * N; ++I)
    {
        for (const TPair<const TCHAR*, const FJump*> Kind : {TPair<const TCHAR*, const FJump*>(TEXT("jump"), &M.Jump[I]), TPair<const TCHAR*, const FJump*>(TEXT("step"), &M.Step[I])})
        {
            if (Kind.Value->Over >= 0)
            {
                const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
                Row->SetStringField(TEXT("from"), Spec.Platforms[I / N].Name), Row->SetStringField(TEXT("to"), Spec.Platforms[I % N].Name);
                Row->SetStringField(TEXT("kind"), Kind.Key), Row->SetStringField(TEXT("over"), Spec.Platforms[Kind.Value->Over].Name);
                Over.Add(MakeShared<FJsonValueObject>(Row));
            }
        }
    }
    Out->SetArrayField(TEXT("blockedJumps"), Over);
    Moves.RemoveAll([](const TSharedPtr<FJsonValue>& V) { return !V.IsValid(); }), Partial.RemoveAll([](const TSharedPtr<FJsonValue>& V) { return !V.IsValid(); });
    Out->SetArrayField(TEXT("moves"), Moves);
    Out->SetArrayField(TEXT("partialJumps"), Partial);
    // the elements
    TArray<TSharedPtr<FJsonValue>> Bridges;
    for (const FBridge& R : Spec.Bridges)
    {
        const FBridgeFit Fit = BridgeOf(Spec, R.A, R.B, R.Length);
        const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("name"), R.Name);
        Row->SetBoolField(TEXT("fits"), Fit.bFits);
        Row->SetNumberField(TEXT("lengthCm"), McpFindings::Round(Fit.Length, 0.1));
        Row->SetArrayField(TEXT("restPitchDeg"), Pair(McpFindings::Round(Fit.PitchDeg.Lo, 0.001), McpFindings::Round(Fit.PitchDeg.Hi, 0.001)));
        Row->SetArrayField(TEXT("overlapCm"), Pair(McpFindings::Round(Fit.Overlap.Lo, 0.1), McpFindings::Round(Fit.Overlap.Hi, 0.1)));
        if (!Fit.bFits)
        {
            Row->SetStringField(TEXT("why"), Fit.Why);
        }
        Bridges.Add(MakeShared<FJsonValueObject>(Row));
    }
    Out->SetArrayField(TEXT("bridges"), Bridges);
    TArray<TSharedPtr<FJsonValue>> Elements;
    auto Element = [&](const FString& Kind, const FString& Name, const FString& Where) {
        const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("kind"), Kind), Row->SetStringField(TEXT("name"), Name), Row->SetStringField(TEXT("where"), Where);
        Elements.Add(MakeShared<FJsonValueObject>(Row));
    };
    for (const FCrate& C : Spec.Crates) Element(TEXT("crate"), C.Name, Spec.Platforms[C.Platform].Name);
    for (const FPlate& Q : Spec.Plates) Element(TEXT("plate"), Q.Name, Spec.Platforms[Q.Platform].Name);
    for (const FGate& G : Spec.Gates)
    {
        FString Plates;
        for (const int32 Q : G.Plates) Plates += (Plates.IsEmpty() ? TEXT("") : TEXT(", ")) + Spec.Plates[Q].Name;
        Element(TEXT("gate"), G.Name, FString::Printf(TEXT("%s | %s, opened by %s"), *Spec.Platforms[G.A].Name, *Spec.Platforms[G.B].Name, *Plates));
    }
    for (const FBridge& R : Spec.Bridges) Element(TEXT("bridge"), R.Name, FString::Printf(TEXT("%s to %s, dropped by %s"), *Spec.Platforms[R.A].Name, *Spec.Platforms[R.B].Name, *Spec.Plates[R.Plate].Name));
    Out->SetArrayField(TEXT("elements"), Elements);
    // the verdict
    static const TCHAR* const Verdicts[] = {TEXT("solvable"), TEXT("unsolvable"), TEXT("timeout"), TEXT("error")};
    Out->SetStringField(TEXT("verdict"), Verdicts[Plan.Verdict]);
    TArray<TSharedPtr<FJsonValue>> Steps;
    for (const FAction& A : Plan.Steps)
    {
        Steps.Add(MakeShared<FJsonValueString>(Describe(Spec, A)));
    }
    Out->SetArrayField(TEXT("plan"), Steps);
    Out->SetBoolField(TEXT("shortest"), Plan.bOptimal);
    Out->SetBoolField(TEXT("replayed"), Plan.bReplayed);
    if (!Plan.ReplayWhy.IsEmpty())
    {
        Out->SetStringField(TEXT("replayFault"), Plan.ReplayWhy);
    }
    Out->SetNumberField(TEXT("horizon"), Spec.Horizon);
    Out->SetNumberField(TEXT("solveSeconds"), McpFindings::Round(Plan.Seconds, 0.001));
    if (Plan.Verdict == FPlan::Unsolvable)
    {
        TArray<TSharedPtr<FJsonValue>> Conflict, Reachable, Unreached;
        for (const FString& C : Plan.Conflict) Conflict.Add(MakeShared<FJsonValueString>(C));
        for (int32 P = 0; P < N; ++P)
        {
            (Plan.Reachable.Contains(P) ? Reachable : Unreached).Add(MakeShared<FJsonValueString>(Spec.Platforms[P].Name));
        }
        Out->SetArrayField(TEXT("conflict"), Conflict);
        Out->SetArrayField(TEXT("reachableAtMost"), Reachable);
        Out->SetArrayField(TEXT("neverReached"), Unreached);
    }
    return Out;
}
} // namespace McpPuzzle
