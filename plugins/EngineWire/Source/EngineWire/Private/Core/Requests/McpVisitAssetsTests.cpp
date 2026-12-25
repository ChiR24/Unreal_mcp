// Copyright (c) 2025 EngineWire Contributors

#include "Core/Requests/McpVisitAssets.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Domains/Play/McpPlaySession.h"
#include "Editor.h"
#include "Engine/World.h"
#include "EngineWireSubsystem.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpVisitAssetsTest, "EngineWire.Requests.VisitAssets",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpVisitInPlayTest, "EngineWire.Requests.VisitInPlay",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
struct FVisitSeen
{
    TArray<int32> Order;
    bool bAllLoaded = true;
    bool bAnswered = false;
};

const TArray<int32> AllVisited = {0, 1, 2};

// Visits three of the engine's meshes, one a frame; Pause makes each last longer than a frame's share.
TSharedRef<FVisitSeen> VisitShapes(UEngineWireSubsystem& Bridge, const FString& Id, float Pause = 0.0f, TSharedPtr<FJsonObject> Changes = nullptr)
{
    const TSharedRef<FVisitSeen> Seen = MakeShared<FVisitSeen>();
    const TArray<FSoftObjectPath> Shapes = {FSoftObjectPath(TEXT("/Engine/BasicShapes/Cube.Cube")), FSoftObjectPath(TEXT("/Engine/BasicShapes/Sphere.Sphere")),
                                            FSoftObjectPath(TEXT("/Engine/BasicShapes/Cone.Cone"))};
    McpVisitAssets(Bridge, Id, TEXT("visit test"), nullptr, Shapes,
        [Seen, Pause](int32 Index, UObject* Asset) { Seen->Order.Add(Index); Seen->bAllLoaded &= Asset != nullptr; FPlatformProcess::Sleep(Pause); },
        [Seen](UEngineWireSubsystem&) { Seen->bAnswered = true; }, 0.0, Changes);
    return Seen;
}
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
    TSharedPtr<FVisitSeen> Step;
    McpCaptureResponse(TEXT("visit-step"), [&] { Step = VisitShapes(*Bridge, TEXT("visit-step")); });
    TestTrue(TEXT("a batch step is through before it returns"), Step->bAnswered && Step->bAllLoaded && Step->Order == AllVisited);

    const TSharedRef<FVisitSeen> Own = VisitShapes(*Bridge, TEXT("visit-own"));
    TestTrue(TEXT("a call of its own goes on after it returned"), !Own->bAnswered && Own->Order.Num() == 1);

    const FString Cancelled = TEXT("visit-cancel");
    FMcpResponseCaptureRegistry::Get().Begin(Cancelled, false);
    const TSharedRef<FVisitSeen> Stopped = VisitShapes(*Bridge, Cancelled);
    TestTrue(TEXT("a cancel is taken as one that stops it"), Bridge->ClaimAutomationRequestCancellation(Cancelled));
    Bridge->CancelAutomationRequest(Cancelled);
    const double Until = FPlatformTime::Seconds() + 10.0;
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Own, Stopped, Cancelled, Until]() {
        FMcpResponseCaptureRegistry& Capture = FMcpResponseCaptureRegistry::Get();
        if ((!Own->bAnswered || !Capture.HasReply(Cancelled)) && FPlatformTime::Seconds() < Until)
        {
            return false;
        }
        TestTrue(TEXT("each asset came once, in order"), Own->bAnswered && Own->bAllLoaded && Own->Order == AllVisited);
        TestEqual(TEXT("the cancelled one is answered as cancelled"), Capture.End(Cancelled).ErrorCode, FString(TEXT("CANCELLED")));
        TestTrue(TEXT("and reads no more"), !Stopped->bAnswered && Stopped->Order.Num() < AllVisited.Num());
        return true;
    }));
    return true;
}

// Assets are not changed while a game plays: a list that is under way stops where it is, and goes on once the game is over.
bool FMcpVisitInPlayTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    UEngineWireSubsystem* Bridge = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
    if (!TestTrue(TEXT("a subsystem, and no Play yet"), Bridge && !McpHandlerUtils::IsPlaySessionRunning()))
    {
        return false;
    }
    McpPlaySession::RequestPlay();
    const TSharedRef<TSharedPtr<FVisitSeen>> Seen = MakeShared<TSharedPtr<FVisitSeen>>();
    const double Until = FPlatformTime::Seconds() + 60.0;
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Bridge, Seen, Until, Frames = 0]() mutable
    {
        const UWorld* World = McpHandlerUtils::GetPlayWorld();
        const bool bPlays = World && World->HasBegunPlay();
        if (!bPlays && FPlatformTime::Seconds() < Until)
        {
            return false;
        }
        if (bPlays && !Seen->IsValid())
        {
            *Seen = VisitShapes(*Bridge, TEXT("visit-in-play"), 0.03f, MakeShared<FJsonObject>());
        }
        if (bPlays && ++Frames < 20)
        {
            return false;
        }
        TestTrue(TEXT("the game runs, and the list stands still"), Seen->IsValid() && !(*Seen)->bAnswered && (*Seen)->Order.Num() == 1);
        GEditor->RequestEndPlayMap();
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Seen, Until]()
    {
        const bool bThrough = !McpHandlerUtils::IsPlaySessionRunning() && (!Seen->IsValid() || (*Seen)->bAnswered);
        if (!bThrough && FPlatformTime::Seconds() < Until)
        {
            return false;
        }
        TestTrue(TEXT("after it the rest is done"), Seen->IsValid() && (*Seen)->bAnswered && (*Seen)->Order == AllVisited);
        return true;
    }));
    return true;
}
#endif // WITH_DEV_AUTOMATION_TESTS
