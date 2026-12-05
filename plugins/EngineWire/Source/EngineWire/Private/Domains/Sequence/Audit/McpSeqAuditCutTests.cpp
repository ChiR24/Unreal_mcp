// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Sequence/Audit/McpSeqAudit.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpSeqAuditCutTest, "EngineWire.Sequence.AuditCut",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
// A camera at Location looking at the origin.
FTransform Looking(const FVector& Location)
{
    return FTransform((-Location).Rotation(), Location);
}
} // namespace

bool FMcpSeqAuditCutTest::RunTest(const FString&)
{
    using namespace McpSeqAudit;
    // Main at the origin, Second at (0, 100): the line of action runs along +Y.
    FCutView Cut;
    Cut.Second = FVector(0.0, 100.0, 0.0);

    // 20 degrees round the subject at the same distance and lens: a jump cut, same side of the line.
    Cut.From = Looking(FVector(500.0, 0.0, 0.0));
    Cut.To = Looking(FVector(500.0 * FMath::Cos(FMath::DegreesToRadians(20.0)), 500.0 * FMath::Sin(FMath::DegreesToRadians(20.0)), 0.0));
    FCutJudgement Judged = JudgeCut(Cut);
    TestTrue(TEXT("20 degrees"), FMath::IsNearlyEqual(Judged.AngleDegrees, 20.0, 1e-6));
    TestTrue(TEXT("same size"), FMath::IsNearlyEqual(Judged.SizeRatio, 1.0, 1e-9));
    TestTrue(TEXT("jump cut"), Judged.bJump);
    TestFalse(TEXT("same side"), Judged.bCrossed);

    // The same angle but half the distance: the subject is twice the size, a change of shot.
    Cut.To = Looking(Cut.To.GetLocation() * 0.5);
    Judged = JudgeCut(Cut);
    TestTrue(TEXT("twice the size"), FMath::IsNearlyEqual(Judged.SizeRatio, 2.0, 1e-9));
    TestFalse(TEXT("punch-in is no jump"), Judged.bJump);

    // A narrower lens from the same place: 90 to 53.13 degrees halves tan(fov/2), so the subject doubles.
    Cut.To = Cut.From;
    Cut.ToFov = 2.0 * FMath::RadiansToDegrees(FMath::Atan(0.5));
    Judged = JudgeCut(Cut);
    TestTrue(TEXT("lens doubles size"), FMath::IsNearlyEqual(Judged.SizeRatio, 2.0, 1e-9));
    Cut.ToFov = 90.0;

    // Across the line: from +X to -X, 180 degrees apart. Walking along +Y reads left to right in one and right to
    // left in the other.
    Cut.To = Looking(FVector(-500.0, 0.0, 0.0));
    Cut.MainVelocity = FVector(0.0, 150.0, 0.0);
    Judged = JudgeCut(Cut);
    TestTrue(TEXT("180 degrees"), FMath::IsNearlyEqual(Judged.AngleDegrees, 180.0, 1e-6));
    TestTrue(TEXT("line crossed"), Judged.bCrossed);
    TestTrue(TEXT("direction flipped"), Judged.bDirectionFlipped);
    TestFalse(TEXT("no jump"), Judged.bJump);

    // 90 degrees on the same side: the walk is toward one camera, so it has no screen direction there.
    Cut.To = Looking(FVector(0.0, -500.0, 0.0));
    Judged = JudgeCut(Cut);
    TestFalse(TEXT("toward the camera has no direction"), Judged.bDirectionFlipped);

    // Too slow to read: no flip even across the line.
    Cut.To = Looking(FVector(-500.0, 0.0, 0.0));
    Cut.MainVelocity = FVector(0.0, MinDirectionSpeed * 0.5, 0.0);
    TestFalse(TEXT("too slow"), JudgeCut(Cut).bDirectionFlipped);
    return true;
}
#endif
