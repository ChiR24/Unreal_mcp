// Copyright (c) 2025 EngineWire Contributors

#include "Core/Requests/McpVisitAssets.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpVisitAssetsTest, "EngineWire.Requests.VisitAssets",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
struct FVisitSeen
{
    TArray<int32> Order;
    bool bAllLoaded = true;
    bool bAnswered = false;
};
} // namespace

// A search over a game's assets held the editor until its last one was read. With no time given each frame reads one asset:
// each comes once and in order, a cancel ends the visit and is answered, and a batch step is through before it returns.
bool FMcpVisitAssetsTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    UEngineWireSubsystem* Bridge = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
    if (!TestNotNull(TEXT("subsystem"), Bridge))
    {
        return false;
    }
    const auto Visit = [Bridge](const FString& Id) {
        const TSharedRef<FVisitSeen> Seen = MakeShared<FVisitSeen>();
        const TArray<FSoftObjectPath> Shapes = {FSoftObjectPath(TEXT("/Engine/BasicShapes/Cube.Cube")), FSoftObjectPath(TEXT("/Engine/BasicShapes/Sphere.Sphere")),
                                                FSoftObjectPath(TEXT("/Engine/BasicShapes/Cone.Cone"))};
        McpVisitAssets(*Bridge, Id, TEXT("visit test"), nullptr, Shapes,
            [Seen](int32 Index, UObject* Asset) { Seen->Order.Add(Index); Seen->bAllLoaded &= Asset != nullptr; },
            [Seen](UEngineWireSubsystem&) { Seen->bAnswered = true; }, 0.0);
        return Seen;
    };
    const TArray<int32> All = {0, 1, 2};
    TSharedPtr<FVisitSeen> Step;
    McpCaptureResponse(TEXT("visit-step"), [&] { Step = Visit(TEXT("visit-step")); });
    TestTrue(TEXT("a batch step is through before it returns"), Step->bAnswered && Step->bAllLoaded && Step->Order == All);

    const TSharedRef<FVisitSeen> Own = Visit(TEXT("visit-own"));
    TestTrue(TEXT("a call of its own goes on after it returned"), !Own->bAnswered && Own->Order.Num() == 1);

    const FString Cancelled = TEXT("visit-cancel");
    FMcpResponseCaptureRegistry::Get().Begin(Cancelled, false);
    const TSharedRef<FVisitSeen> Stopped = Visit(Cancelled);
    TestTrue(TEXT("a cancel is taken as one that stops it"), Bridge->ClaimAutomationRequestCancellation(Cancelled));
    Bridge->CancelAutomationRequest(Cancelled);
    const double Until = FPlatformTime::Seconds() + 10.0;
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, All, Own, Stopped, Cancelled, Until]() {
        FMcpResponseCaptureRegistry& Capture = FMcpResponseCaptureRegistry::Get();
        if ((!Own->bAnswered || !Capture.HasReply(Cancelled)) && FPlatformTime::Seconds() < Until)
        {
            return false;
        }
        TestTrue(TEXT("each asset came once, in order"), Own->bAnswered && Own->bAllLoaded && Own->Order == All);
        TestEqual(TEXT("the cancelled one is answered as cancelled"), Capture.End(Cancelled).ErrorCode, FString(TEXT("CANCELLED")));
        TestTrue(TEXT("and reads no more"), !Stopped->bAnswered && Stopped->Order.Num() < All.Num());
        return true;
    }));
    return true;
}
#endif // WITH_DEV_AUTOMATION_TESTS
