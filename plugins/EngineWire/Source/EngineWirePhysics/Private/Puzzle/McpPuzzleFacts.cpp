// Copyright (c) 2025 EngineWire Contributors
//
// The kept Play test of a compiled puzzle (McpPuzzleDirector.h): the probes are spawned high above the level, parked,
// and launched in turn as the plan replays; its facts are judged as the replay ends: each jump's probe came down on its
// platform, each gate stands open or shut as the plan's last state leaves its plates, and each bridge rests at its
// proven pitch once dropped, or still stands. A test that would stop holding before the replay ends is not kept.

#include "Puzzle/McpPuzzleDirector.h"

#include "Domains/Play/Tests/McpPlayTests.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"

namespace McpPuzzle
{
namespace
{
/** Which plates the plan leaves pressed: each crate's last place after its shoves. */
TSet<int32> PuzzlePressedAtEnd(const FSpec& Spec, const FPlan& Plan)
{
    TArray<int32> OnPlate;
    OnPlate.Init(-1, Spec.Crates.Num());
    for (const FAction& A : Plan.Steps)
    {
        if (A.Kind == FAction::Shove && OnPlate.IsValidIndex(A.Crate))
        {
            OnPlate[A.Crate] = A.bToPlate ? A.To : -1;
        }
    }
    TSet<int32> Out;
    for (const int32 Q : OnPlate)
    {
        if (Q >= 0) Out.Add(Q);
    }
    return Out;
}

FString PuzzleWithin(const FString& Var, double Lo, double Hi) { return FString::Printf(TEXT("(%s >= %.3f and %s <= %.3f)"), *Var, Lo, *Var, Hi); }
} // namespace

/** The Play test's facts at Hold (McpPuzzleDirector.h). */
TArray<FString> PlayFacts(const FSpec& Spec, const FPlan& Plan, const FLayout& Layout, const FString& Director, double Hold)
{
    TArray<FString> Facts;
    const FString At = FString::Printf(TEXT("at %g: "), Hold);
    // every jump's probe came down with its whole capsule on the platform it jumped to, standing on its top
    for (int32 K = 0; K < Plan.Steps.Num() && K < Layout.Data.Steps.Num(); ++K)
    {
        const FReplayStep& S = Layout.Data.Steps[K];
        if (!S.bJump)
        {
            continue;
        }
        const FPlatform& B = Spec.Platforms[Plan.Steps[K].To];
        const FString P = FString::Printf(TEXT("%s.%s%d"), *McpPlayTests::AssertionName(Director), Vars::ProbePrefix, S.Probe);
        const double R = Spec.Body.Radius;
        Facts.Add(At + PuzzleWithin(P + TEXT("X"), B.Min.X + R, B.Max.X - R));
        Facts.Add(At + PuzzleWithin(P + TEXT("Y"), B.Min.Y + R, B.Max.Y - R));
        Facts.Add(At + PuzzleWithin(P + TEXT("Z"), B.Top + Spec.Body.HalfHeight - 3.0, B.Top + Spec.Body.HalfHeight + 5.0));
    }
    // every gate open or shut as the plan's last state leaves its plates
    const TSet<int32> Down = PuzzlePressedAtEnd(Spec, Plan);
    for (int32 G = 0; G < Spec.Gates.Num(); ++G)
    {
        bool bOpen = true;
        for (const int32 Q : Spec.Gates[G].Plates) bOpen &= Down.Contains(Q);
        const double Z = Layout.Data.GateClosed[G].Z - (bOpen ? Layout.Data.GateDrop[G] : 0.0);
        Facts.Add(At + PuzzleWithin(McpPlayTests::AssertionName(Layout.Gates[G].Label) + TEXT(".location.z"), Z - 2.0, Z + 2.0));
    }
    // every bridge the plan dropped (its plate pressed at any step: it stays down) rests at its proven pitch, one the plan
    // never dropped still stands
    for (int32 R = 0; R < Spec.Bridges.Num(); ++R)
    {
        const FString Pitch = McpPlayTests::AssertionName(Layout.Planks[R].Label) + TEXT(".rotation.pitch");
        const FInterval& Rest = Layout.Fits[R].PitchDeg;
        const bool bDropped = Plan.Steps.ContainsByPredicate([&](const FAction& A) { return A.Kind == FAction::Shove && A.bToPlate && A.To == Spec.Bridges[R].Plate; });
        Facts.Add(At + (bDropped ? PuzzleWithin(Pitch, Rest.Lo - 1.5, Rest.Hi + 1.5) : PuzzleWithin(Pitch, 80.0, 90.0)));
    }
    return Facts;
}

void KeepPlayTest(FJsonObject& Out, const TSharedPtr<FJsonObject>& Payload, const FSpec& Spec, const FPlan& Plan, const FLayout& Layout, const FString& Director,
                  const FString& Probe)
{
    const double Hold = Layout.Data.EndsAt + 1.0;
    const double Asked = GetJsonNumberField(Payload, TEXT("playTestHoldSeconds"), Hold);
    if (GetJsonBoolField(Payload, TEXT("keepPlayTest"), false) && (Hold > 60.0 || Asked < Hold))
    {
        const TSharedPtr<FJsonObject> NotKept = MakeShared<FJsonObject>();
        NotKept->SetBoolField(TEXT("kept"), false);
        NotKept->SetStringField(TEXT("why"), Hold > 60.0 ? FString::Printf(TEXT("the plan's replay takes %.1f game seconds, more than the 60 a Play test holds"), Hold)
                                                         : FString::Printf(TEXT("playTestHoldSeconds (%g) ends before the plan's replay (%.1f game seconds)"), Asked, Hold));
        Out.SetObjectField(TEXT("playTest"), NotKept);
        return;
    }
    TArray<McpPlayTests::FSpawn> Spawns;
    for (const FVector& Park : Layout.Parks)
    {
        McpPlayTests::FSpawn Spawn;
        Spawn.Class = Probe, Spawn.Location = Park;
        Spawns.Add(Spawn);
    }
    McpPlayTests::KeepCompiledInto(Out, Payload, TEXT("animation_physics.compile_physics_puzzle"), PlayFacts(Spec, Plan, Layout, Director, Hold), Hold, Spawns);
}
} // namespace McpPuzzle
