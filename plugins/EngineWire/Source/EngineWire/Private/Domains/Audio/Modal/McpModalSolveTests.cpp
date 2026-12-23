// Copyright (c) 2025 EngineWire Contributors

#if MCP_HAS_EIGEN_HEADERS

#include "Domains/Audio/Modal/McpModalFem.h"
#include "Domains/Audio/Modal/McpModalSteps.h"
#include "Domains/Audio/Modal/McpModalVoxels.h"
#include "Engine/StaticMesh.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace McpModalSolveTestCases
{
// The free-free bar of EngineWire.Audio.Modal.Beam: 1 m long, 2.5 cm square.
McpModalFem::FVoxels Bar()
{
    McpModalFem::FVoxels Voxels;
    Voxels.X = 80;
    Voxels.Y = 2;
    Voxels.Z = 2;
    Voxels.SizeM = 1.0 / 80.0;
    Voxels.Solid.Init(true, Voxels.X * Voxels.Y * Voxels.Z);
    return Voxels;
}
} // namespace McpModalSolveTestCases

// A bar soft enough that its first bending mode rings under 1 Hz is still solved as an elastic mode: the six rigid
// motions are taken out of the solve by their shape, not by a frequency, so every mode asked for is elastic and the
// soft bar's modes are the steel bar's scaled by the square root of the stiffness ratio.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpModalSoftBeamTest, "EngineWire.Audio.Modal.SoftBeam",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpModalSoftBeamTest::RunTest(const FString& Parameters)
{
    const McpModalFem::FVoxels Voxels = McpModalSolveTestCases::Bar();
    const McpModalFem::FMaterial* Steel = McpModalFem::FindMaterial(TEXT("steel"));
    if (!TestNotNull(TEXT("steel is in the table"), Steel))
    {
        return false;
    }
    McpModalFem::FMaterial Soft = *Steel;
    Soft.YoungPa = 3e6;
    McpModalFem::FResult Hard, Weak;
    FString Error;
    if (!TestTrue(FString::Printf(TEXT("steel solves (%s)"), *Error), McpModalFem::Solve(Voxels, *Steel, 6, Hard, Error)) ||
        !TestTrue(FString::Printf(TEXT("soft solves (%s)"), *Error), McpModalFem::Solve(Voxels, Soft, 6, Weak, Error)))
    {
        return false;
    }
    TestEqual(TEXT("six modes asked, six elastic modes"), Weak.Modes.Num(), 6);
    TestEqual(TEXT("six rigid motions left out"), Weak.RigidModes, 6);
    if (Weak.Modes.Num() < 6 || Hard.Modes.Num() < 6)
    {
        return false;
    }
    TestTrue(FString::Printf(TEXT("first soft mode %.3f Hz is under 1 Hz"), Weak.Modes[0].Hz), Weak.Modes[0].Hz < 1.0);
    const double Ratio = FMath::Sqrt(Soft.YoungPa / Steel->YoungPa);
    for (int32 Index = 0; Index < 6; ++Index)
    {
        TestTrue(FString::Printf(TEXT("mode %d: %.4f Hz is %.4f Hz scaled"), Index, Weak.Modes[Index].Hz, Hard.Modes[Index].Hz * Ratio),
                 FMath::Abs(Weak.Modes[Index].Hz / (Hard.Modes[Index].Hz * Ratio) - 1.0) < 1e-4);
    }
    TestTrue(FString::Printf(TEXT("residual %.2e"), Weak.LargestResidual), Weak.LargestResidual < 1e-4);
    return true;
}

// A 4 m x 10 cm x 10 cm bar asked for 1000 voxels: each retry is corrected from the snapped edge that counted the last
// pass, so the rounds settle near the budget instead of drifting to a grid of a third of it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpModalLongBarBudgetTest, "EngineWire.Audio.Modal.LongBarBudget",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpModalLongBarBudgetTest::RunTest(const FString& Parameters)
{
    UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
    McpModalVoxels::FShape Shape;
    FString Error;
    if (!TestNotNull(TEXT("the engine's cube"), Cube) || !TestTrue(TEXT("the bar voxelizes: ") + Error, McpModalVoxels::Voxelize(Cube, FVector(4.0, 0.1, 0.1), 1000, Shape, Error)))
    {
        return false;
    }
    const int32 Count = Shape.Voxels.Count() + Shape.Dropped;
    TestTrue(FString::Printf(TEXT("%d voxels, within 0.8 to 1.3 of the 1000 asked"), Count), Count >= 800 && Count <= 1300);
    return true;
}

// A 40 x 20 x 1 cm steel plate is one voxel thick at any budget near its size, so no coarser voxels exist to estimate
// the solve's error from: the voxels get finer by one more across its thickness instead, and the error is estimated
// from the pair (1 cm, then 0.5 cm).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpModalOneLayerPlateTest, "EngineWire.Audio.Modal.OneLayerPlate",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpModalOneLayerPlateTest::RunTest(const FString& Parameters)
{
    McpModalSteps::FInputs In;
    In.Mesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
    In.Scale = FVector(0.4, 0.2, 0.01);
    const McpModalFem::FMaterial* Steel = McpModalFem::FindMaterial(TEXT("steel"));
    if (!TestNotNull(TEXT("the engine's cube"), In.Mesh) || !TestNotNull(TEXT("steel is in the table"), Steel))
    {
        return false;
    }
    In.Material = *Steel;
    In.Modes = 4;
    In.Voxels = 400;
    In.Strike.PointCm = FVector(10.0, 5.0, 0.5);
    McpModalSteps::FDerived Derived;
    FString Error;
    In.Source = McpModalVoxels::Read(In.Mesh, In.Scale, Error);
    if (!TestTrue(TEXT("the mesh is read: ") + Error, In.Source.IsValid()))
    {
        return false;
    }
    // On a worker, as the calls run it: the solve asks only what was read of the mesh.
    const bool bDerived = Async(EAsyncExecution::ThreadPool, [&In, &Derived, &Error]() { return McpModalSteps::Derive(In, Derived, Error); }).Get();
    if (!TestTrue(TEXT("derived: ") + Error, bDerived))
    {
        return false;
    }
    TestTrue(FString::Printf(TEXT("an estimate from a second voxel size (%.2f cm against %.2f cm)"), Derived.CoarseEdgeCm, Derived.Shape.Voxels.SizeM * 100.0),
             Derived.CoarseHz > 0.0 && Derived.CoarseEdgeCm > Derived.Shape.Voxels.SizeM * 100.0 * 1.05);
    TestTrue(FString::Printf(TEXT("refined to %.3f cm, under the 1 cm thickness"), Derived.Shape.Voxels.SizeM * 100.0), Derived.Shape.Voxels.SizeM * 100.0 < 0.75);
    TestTrue(TEXT("the reply says why it stopped when the error is still over 2%: ") + Derived.Unrefined, Derived.DiscretizationError <= 0.02 || !Derived.Unrefined.IsEmpty());
    return true;
}
#endif

#endif
