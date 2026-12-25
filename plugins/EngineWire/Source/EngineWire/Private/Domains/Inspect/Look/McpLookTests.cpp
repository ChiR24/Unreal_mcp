// Copyright (c) 2025 EngineWire Contributors
//
// Looks (McpLook.h) without drawing a frame: how far a frame is viewed is set by one option alone, an image too large to
// compare is refused from its size, a look asked for that cannot be judged is unknown with why (not left out of the
// visual regression check), and a kept look can be deleted.

#include "Domains/Inspect/Look/McpLook.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "Engine/World.h"
#include "Foundation/BridgeHelpers/Security/McpProjectFileWrite.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpLookViewingTest, "EngineWire.Inspect.Look.Viewing",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpLookViewingTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    const FIntPoint Size(960, 544);
    const auto Read = [&Size](const TSharedPtr<FJsonObject>& Payload, double& OutPpd) {
        FString Error;
        return McpLook::ReadPixelsPerDegree(Payload, Size, 90.f, OutPpd, Error);
    };
    TSharedPtr<FJsonObject> Viewing = MakeShared<FJsonObject>();
    Viewing->SetNumberField(TEXT("distanceM"), 0.5);
    double Ppd = 0.0;

    TSharedPtr<FJsonObject> PpdAlone = MakeShared<FJsonObject>();
    PpdAlone->SetNumberField(TEXT("ppd"), 30.0);
    TestTrue(TEXT("ppd alone is taken"), Read(PpdAlone, Ppd) && FMath::IsNearlyEqual(Ppd, 30.0));
    TSharedPtr<FJsonObject> ViewingAlone = MakeShared<FJsonObject>();
    ViewingAlone->SetObjectField(TEXT("viewing"), Viewing);
    TestTrue(TEXT("viewing alone is taken"), Read(ViewingAlone, Ppd));

    TSharedPtr<FJsonObject> PpdAndViewing = MakeShared<FJsonObject>();
    PpdAndViewing->SetNumberField(TEXT("ppd"), 30.0);
    PpdAndViewing->SetObjectField(TEXT("viewing"), Viewing);
    TestFalse(TEXT("ppd with viewing is refused, not one of them dropped"), Read(PpdAndViewing, Ppd));
    TSharedPtr<FJsonObject> PpdAndFrom = MakeShared<FJsonObject>();
    PpdAndFrom->SetNumberField(TEXT("ppd"), 30.0);
    PpdAndFrom->SetStringField(TEXT("ppdFrom"), TEXT("fov"));
    TestFalse(TEXT("ppd with ppdFrom is refused"), Read(PpdAndFrom, Ppd));
    TSharedPtr<FJsonObject> ViewingAndFov = MakeShared<FJsonObject>();
    ViewingAndFov->SetObjectField(TEXT("viewing"), Viewing);
    ViewingAndFov->SetStringField(TEXT("ppdFrom"), TEXT("fov"));
    TestFalse(TEXT("viewing with ppdFrom fov is refused"), Read(ViewingAndFov, Ppd));
    TSharedPtr<FJsonObject> ViewingOnDisplay = MakeShared<FJsonObject>();
    ViewingOnDisplay->SetObjectField(TEXT("viewing"), Viewing);
    ViewingOnDisplay->SetStringField(TEXT("ppdFrom"), TEXT("display"));
    TestTrue(TEXT("viewing with ppdFrom display says the same thing twice"), Read(ViewingOnDisplay, Ppd));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpLookImageSizeTest, "EngineWire.Inspect.Look.ImageSize",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpLookImageSizeTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    FString Error;
    TestTrue(TEXT("a 4K frame is compared"), McpLook::ImageSizeAllowed(3840, 2160, Error));
    TestTrue(TEXT("4096 x 4096 is the largest"), McpLook::ImageSizeAllowed(4096, 4096, Error));
    TestFalse(TEXT("one pixel more is refused"), McpLook::ImageSizeAllowed(4096, 4097, Error));
    TestFalse(TEXT("a 16k tile is refused"), McpLook::ImageSizeAllowed(16384, 16384, Error));
    // 50000 x 50000 overflows a 32-bit pixel count into a small or negative one; counted in 64 bits it is refused.
    TestFalse(TEXT("a size whose 32-bit pixel count overflows is refused"), McpLook::ImageSizeAllowed(50000, 50000, Error));
    TestFalse(TEXT("an empty image is refused"), McpLook::ImageSizeAllowed(0, 16, Error));
    TestFalse(TEXT("and says why"), Error.IsEmpty());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpLookKeptTest, "EngineWire.Inspect.Look.Kept",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpLookKeptTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    if (!TestNotNull(TEXT("an editor level is open"), World))
    {
        return false;
    }
    const FString Level = UWorld::RemovePIEPrefix(World->GetOutermost()->GetName());
    const FString Stem = FGuid::NewGuid().ToString(EGuidFormats::Digits).Left(12);
    const FString Gone = TEXT("LookGone_") + Stem;   // its record names this level, its image is gone
    const FString Other = TEXT("LookOther_") + Stem; // kept for another level
    const FString Never = TEXT("LookNever_") + Stem; // never kept
    const auto Record = [](const FString& Name, const FString& For) {
        return FString::Printf(TEXT("{\"name\":\"%s\",\"level\":\"%s\",\"width\":64,\"height\":64,\"source\":\"ldr\"}"), *Name, *For);
    };
    FString Error;
    TestTrue(TEXT("the record of a look whose image is gone is written"),
             McpWriteProjectText(McpLook::BaselineFolder() / (Gone + TEXT(".json")), Record(Gone, Level), Error));
    TestTrue(TEXT("the record of a look of another level is written"),
             McpWriteProjectText(McpLook::BaselineFolder() / (Other + TEXT(".json")), Record(Other, TEXT("/Game/MCPNoSuchLevel_") + Stem), Error));

    const TArray<McpLook::FKeptVerdict> Verdicts = McpLook::JudgeKeptLooks(World, 0.0, {Gone, Other, Never});
    TestEqual(TEXT("every look asked for has a verdict"), Verdicts.Num(), 3);
    for (const FString& Name : {Gone, Other, Never})
    {
        const McpLook::FKeptVerdict* Verdict = Verdicts.FindByPredicate([&Name](const McpLook::FKeptVerdict& Each) { return Each.Name == Name; });
        if (TestNotNull(*FString::Printf(TEXT("'%s' is in the check"), *Name), Verdict))
        {
            TestEqual(*FString::Printf(TEXT("'%s' is unknown"), *Name), Verdict->Verdict, FString(TEXT("unknown")));
            TestFalse(*FString::Printf(TEXT("'%s' says why"), *Name), Verdict->Actual.IsEmpty());
        }
    }
    const McpLook::FKeptVerdict* OtherVerdict = Verdicts.FindByPredicate([&Other](const McpLook::FKeptVerdict& Each) { return Each.Name == Other; });
    TestTrue(TEXT("a look of another level names that level"), OtherVerdict && OtherVerdict->Actual.Contains(TEXT("MCPNoSuchLevel_")));
    const TArray<McpLook::FKeptVerdict> Unasked = McpLook::JudgeKeptLooks(World, 0.0, {});
    TestTrue(TEXT("unasked, a look of this level whose image is gone is unknown too"),
             Unasked.ContainsByPredicate([&Gone](const McpLook::FKeptVerdict& Each) { return Each.Name == Gone && Each.Verdict == TEXT("unknown"); }));
    TestFalse(TEXT("unasked, a look of another level is not this level's"),
              Unasked.ContainsByPredicate([&Other](const McpLook::FKeptVerdict& Each) { return Each.Name == Other; }));

    // Deleted, whatever of it is there; a name with nothing kept, or that is no look name, is refused.
    TArray<FString> Removed;
    FString Code;
    TestTrue(TEXT("a look with only its record is deleted"), McpLook::Delete(Gone, Removed, Code, Error) && Removed.Num() == 1);
    Removed.Reset();
    TestTrue(TEXT("the other is deleted"), McpLook::Delete(Other, Removed, Code, Error));
    TestFalse(TEXT("its record is gone"), FPaths::FileExists(McpLook::BaselineFolder() / (Other + TEXT(".json"))));
    Removed.Reset();
    TestFalse(TEXT("a look never kept is not deleted"), McpLook::Delete(Never, Removed, Code, Error));
    TestEqual(TEXT("LOOK_NOT_FOUND"), Code, FString(TEXT("LOOK_NOT_FOUND")));
    TestFalse(TEXT("a path is no look name"), McpLook::Delete(TEXT("../Escape"), Removed, Code, Error));
    TestEqual(TEXT("INVALID_ARGUMENT"), Code, FString(TEXT("INVALID_ARGUMENT")));
    return true;
}
#endif // WITH_DEV_AUTOMATION_TESTS

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPreserveCaptureEvidence, "EngineWire.Preservation.CaptureEvidence", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpPreserveCaptureEvidence::RunTest(const FString&)
{
    McpLook::FSettledCapture Capture;
    Capture.Pixels.Add(FLinearColor::White);
    const FIntPoint Size(1, 1);
    TestFalse(TEXT("unsettled"), Capture.Complete(Size));
    Capture.bSettled = true;
    TestFalse(TEXT("truncated"), Capture.Complete(FIntPoint(2, 1)));
    TestTrue(TEXT("complete"), Capture.Complete(Size));
    Capture.NonFinitePixels = 1;
    TestFalse(TEXT("nonfinite"), Capture.Complete(Size));
    Capture.NonFinitePixels = 0;
    Capture.NotSettledWhy = TEXT("compiling");
    TestFalse(TEXT("not ready"), Capture.Complete(Size));
    return true;
}
#endif
