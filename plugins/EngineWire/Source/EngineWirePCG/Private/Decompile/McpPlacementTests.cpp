// Copyright (c) 2025 EngineWire Contributors
//
// EngineWire.PCG.DecompilePlacement: a row, a grid, a ring facing its centre (kilometres out, as level props sit) and a few strays, shuffled together, read
// back as a row, a grid and a ring rule each reproducing its own instances, the strays as points; a ring short of a
// whole turn and a row whose turns vary at random stay points.

#include "Decompile/McpPlacementDecompile.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPlacementDecompileTest, "EngineWire.PCG.DecompilePlacement", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace McpPlacementTestDetail
{
FVector OnCircle(const FVector& Centre, double Radius, double Degrees)
{
    return Centre + Radius * FVector(FMath::Cos(FMath::DegreesToRadians(Degrees)), FMath::Sin(FMath::DegreesToRadians(Degrees)), 0.0);
}

const McpPlacement::FPart* Find(const TArray<McpPlacement::FPart>& Parts, const TCHAR* Mesh)
{
    return Parts.FindByPredicate([Mesh](const McpPlacement::FPart& P) { return P.Mesh == FName(Mesh); });
}

// Each instance has a rule transform within the tolerances, one to one.
bool Reproduces(const McpPlacement::FPart& Part)
{
    TArray<FTransform> Rule = McpPlacement::RuleTransforms(Part);
    for (const FMcpCadInstance& Each : Part.Instances)
    {
        const int32 Hit = Rule.IndexOfByPredicate([&Each](const FTransform& T) {
            return FVector::Dist(T.GetLocation(), Each.Position) <= 0.5
                && FMath::RadiansToDegrees(T.GetRotation().AngularDistance(FRotator(Each.Rotation.X, Each.Rotation.Y, Each.Rotation.Z).Quaternion())) <= 0.1
                && (T.GetScale3D() - Each.Scale).IsNearlyZero(1e-3);
        });
        if (Hit == INDEX_NONE) return false;
        Rule.RemoveAtSwap(Hit);
    }
    return Rule.Num() == 0;
}
} // namespace McpPlacementTestDetail

bool FMcpPlacementDecompileTest::RunTest(const FString& Parameters)
{
    using namespace McpPlacement;
    using namespace McpPlacementTestDetail;
    TArray<FMcpCadInstance> Scene;
    for (int32 I = 0; I < 9; ++I) Scene.Add({TEXT("Fence"), FVector(200.0 * I, 600.0, 0.0), FVector(0.0, 90.0, 0.0), FVector(1.0)});
    for (int32 I = 0; I < 3; ++I)
    {
        for (int32 J = 0; J < 4; ++J) Scene.Add({TEXT("Pillar"), FVector(-2000.0 + 300.0 * J, 400.0 * I, 0.0), FVector::ZeroVector, FVector(1.0, 1.0, 2.0)});
    }
    for (int32 I = 0; I < 8; ++I) Scene.Add({TEXT("Chair"), OnCircle(FVector(1603000.0, 600000.0, 0.0), 400.0, 45.0 * I), FVector(0.0, FRotator::NormalizeAxis(45.0 * I + 180.0), 0.0), FVector(1.0)});
    Scene.Add({TEXT("Rock"), FVector(13.0, 777.0, 4.0), FVector(3.0, 41.0, 0.0), FVector(1.3)});
    Scene.Add({TEXT("Rock"), FVector(-420.0, 95.0, 2.0), FVector(0.0, 200.0, 5.0), FVector(0.8)});
    FRandomStream Shuffle(5);
    for (int32 I = Scene.Num() - 1; I > 0; --I) Scene.Swap(I, Shuffle.RandRange(0, I));

    const FMcpCadOptions Options;
    const FMcpCadResult R = McpCadDecompile(Scene, Options);
    TestTrue(FString::Printf(TEXT("decompiles (%s)"), *R.Error), R.Error.IsEmpty());
    const TArray<FPart> Parts = McpPlacement::Parts(R.Program, Options);
    const FPart* Fence = Find(Parts, TEXT("Fence"));
    const FPart* Pillar = Find(Parts, TEXT("Pillar"));
    const FPart* Chair = Find(Parts, TEXT("Chair"));
    TestTrue(FString::Printf(TEXT("the fence is a row (%s)"), *R.Program.ToString().Left(400)), Fence && Fence->Rule == ERule::Row && Fence->N == 9 && Fence->bAbsolute);
    TestTrue(TEXT("the pillars are a grid of 3 x 4"), Pillar && Pillar->Rule == ERule::Grid && Pillar->N * Pillar->M == 12);
    TestTrue(TEXT("the chairs are a ring turned along it"), Chair && Chair->Rule == ERule::Ring && Chair->N == 8 && !Chair->bAbsolute);
    for (const FPart& Part : Parts)
    {
        TestTrue(FString::Printf(TEXT("%s %s places its own instances"), RuleName(Part.Rule), *Part.Mesh.ToString()), Part.Rule == ERule::Points || Reproduces(Part));
        TestTrue(TEXT("the rocks stay points"), Part.Mesh != FName(TEXT("Rock")) || Part.Rule == ERule::Points);
    }
    TestEqual(TEXT("the ring's spline tangent anticlockwise at 0 deg"), RingTangentYaw(0.0, 45.0), 90.0);

    // Half a ring and a row whose turns vary at random: no rule, and each says why.
    TArray<FMcpCadInstance> Arc, Wobbly;
    for (int32 I = 0; I < 5; ++I) Arc.Add({TEXT("Chair"), OnCircle(FVector::ZeroVector, 400.0, 45.0 * I), FVector(0.0, 45.0 * I + 180.0, 0.0), FVector(1.0)});
    for (int32 I = 0; I < 6; ++I) Wobbly.Add({TEXT("Post"), FVector(150.0 * I, 0.0, 0.0), FVector(0.0, Shuffle.FRandRange(0.0, 360.0), 0.0), FVector(1.0)});
    for (const TArray<FMcpCadInstance>* Set : {&Arc, &Wobbly})
    {
        const FMcpCadResult Each = McpCadDecompile(*Set, Options);
        for (const FPart& Part : McpPlacement::Parts(Each.Program, Options))
        {
            TestTrue(FString::Printf(TEXT("%s stays points (%s)"), *Part.Mesh.ToString(), *Part.Why), Part.Rule == ERule::Points && !Part.Why.IsEmpty());
        }
    }
    return true;
}
#endif
