// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/Modal/McpModalFem.h"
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
#endif
