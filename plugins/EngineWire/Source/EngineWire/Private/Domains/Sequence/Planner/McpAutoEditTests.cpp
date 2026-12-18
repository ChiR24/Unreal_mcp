// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Sequence/Planner/McpAutoEdit.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "CineCameraComponent.h"
#include "Domains/Sequence/Planner/McpAutoEditPose.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpAutoEditTest, "EngineWire.Sequence.AutoEdit",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
TArray<TArray<double>> EditTestShots(int32 Segments, TFunctionRef<TArray<double>(int32 Segment)> Costs)
{
    TArray<TArray<double>> Out;
    for (int32 Segment = 0; Segment < Segments; ++Segment)
    {
        Out.Add(Costs(Segment));
    }
    return Out;
}

FString EditTestText(const TArray<int32>& Edit)
{
    FString Out;
    for (const int32 Camera : Edit)
    {
        Out.AppendChar(TEXT('A') + Camera);
    }
    return Out;
}
} // namespace

// Known answers for the edit: one cut where the better camera changes; no cut for a preference shorter than the
// shortest shot; shots held no longer than the longest; a camera across the line kept out when cutting to it costs
// more than the others' worse framing.
bool FMcpAutoEditTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    const auto Flat = [](int32, int32, int32) { return 0.3; };
    TestEqual(TEXT("one cut at the change"),
              EditTestText(McpAutoEdit::Cut(EditTestShots(12, [](int32 S) { return S < 6 ? TArray<double>{0.0, 1.0} : TArray<double>{1.0, 0.0}; }), Flat, 3, 20)),
              FString(TEXT("AAAAAABBBBBB")));
    TestEqual(TEXT("no cut for two segments"),
              EditTestText(McpAutoEdit::Cut(EditTestShots(12, [](int32 S) { return S == 5 || S == 6 ? TArray<double>{0.4, 0.0} : TArray<double>{0.0, 1.0}; }), Flat, 3, 20)),
              FString(TEXT("AAAAAAAAAAAA")));
    TestEqual(TEXT("shots of four segments at most"),
              EditTestText(McpAutoEdit::Cut(EditTestShots(12, [](int32) { return TArray<double>{0.0, 0.2}; }), [](int32, int32, int32) { return 0.1; }, 3, 4)),
              FString(TEXT("AAAABBBBAAAA")));
    const auto Crossing = [](int32, int32 From, int32 To) { return From == 2 || To == 2 ? 5.0 : 0.3; };
    TestEqual(TEXT("the camera across the line stays out"),
              EditTestText(McpAutoEdit::Cut(EditTestShots(12, [](int32 S) { return S < 6 ? TArray<double>{0.0, 0.5, 2.0} : TArray<double>{0.5, 0.0, 0.0}; }), Crossing, 2, 20)),
              FString(TEXT("AAAAAABBBBBB")));
    TestEqual(TEXT("nothing to cut"), McpAutoEdit::Cut({}, Flat, 2, 4).Num(), 0);

    // A pose hung on a parent: the parent carries the axes held relative, and an axis held absolute stays its own.
    McpAutoEdit::FPoseTrack Hung;
    Hung.Parent = MakeShared<McpAutoEdit::FPoseTrack>();
    Hung.Parent->Rest = FTransform(FRotator(0.0, 90.0, 0.0), FVector(100.0, 0.0, 0.0));
    Hung.Local = FTransform(FRotator(0.0, 10.0, 0.0), FVector(20.0, 0.0, 0.0));
    TestTrue(TEXT("held relative, it is carried round and along"), McpAutoEdit::PoseAt(Hung, FFrameTime()).GetLocation().Equals(FVector(100.0, 20.0, 0.0), 1e-6));
    Hung.bAbsoluteLocation = true;
    TestTrue(TEXT("an absolute location stays where it is set"), McpAutoEdit::PoseAt(Hung, FFrameTime()).GetLocation().Equals(FVector(20.0, 0.0, 0.0), 1e-6));
    TestTrue(TEXT("its rotation still carried"), FMath::IsNearlyEqual(McpAutoEdit::PoseAt(Hung, FFrameTime()).Rotator().Yaw, 100.0, 1e-6));
    Hung.bAbsoluteRotation = true;
    TestTrue(TEXT("an absolute rotation stays its own"), FMath::IsNearlyEqual(McpAutoEdit::PoseAt(Hung, FFrameTime()).Rotator().Yaw, 10.0, 1e-6));

    // A keyed focal length plays held to the lens's range.
    FCameraLensSettings Lens;
    Lens.MinFocalLength = 24.f;
    Lens.MaxFocalLength = 70.f;
    TestEqual(TEXT("a key past the longest plays at the longest"), McpAutoEdit::PlayedFocalLength(Lens, 300.0), 70.0);
    TestEqual(TEXT("a key below the shortest plays at the shortest"), McpAutoEdit::PlayedFocalLength(Lens, 12.0), 24.0);
    TestEqual(TEXT("a key inside plays as keyed"), McpAutoEdit::PlayedFocalLength(Lens, 35.0), 35.0);
    return true;
}
#endif // WITH_DEV_AUTOMATION_TESTS
