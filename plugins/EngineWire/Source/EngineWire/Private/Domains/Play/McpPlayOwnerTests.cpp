#include "Domains/Play/McpPlaySession.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Editor.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/World.h"
#include "Foundation/BridgeHelpers/Blueprints/McpNewBlueprint.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "GameFramework/Actor.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "MCP/Transport/McpNativeTransportPrivate.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Tests/AutomationEditorCommon.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpBrokenBlueprintsTest, "EngineWire.Play.BrokenBlueprints",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
UBlueprint* BlueprintToBreak()
{
    UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/McpBroken_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits)));
    return FKismetEditorUtilities::CreateBlueprint(AActor::StaticClass(), Package, TEXT("BP_Broken"), BPTYPE_Normal,
                                                   UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
}

void Discard(UBlueprint* Blueprint)
{
    if (Blueprint)
    {
        McpLetGoBlueprint(Blueprint);
        Blueprint->GetPackage()->MarkAsGarbage();
    }
}
} // namespace

// A Play a call starts leaves out the editor's question about Blueprints that do not compile, so its answer names them.
bool FMcpBrokenBlueprintsTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    UBlueprint* Blueprint = BlueprintToBreak();
    if (!TestNotNull(TEXT("a Blueprint"), Blueprint))
    {
        return false;
    }
    // The warning starts with how many there are: this project may hold some of its own.
    const int32 Before = FCString::Atoi(*McpPlaySession::BrokenBlueprints());
    const EBlueprintStatus Was = Blueprint->Status;
    Blueprint->Status = BS_Error;
    const FString Now = McpPlaySession::BrokenBlueprints();
    TestEqual(TEXT("one more does not compile"), FCString::Atoi(*Now), Before + 1);
    TestTrue(TEXT("and is named"), Before >= 6 || Now.Contains(Blueprint->GetPackage()->GetName()));
    Blueprint->Status = Was;
    TestEqual(TEXT("one that compiles is not counted"), FCString::Atoi(*McpPlaySession::BrokenBlueprints()), Before);
    Discard(Blueprint);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpBrokenBlueprintAskedTest, "EngineWire.Play.BrokenBlueprintAsked",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The editor takes the question left out for a yes and asks no more. The user's own next Play still asks about each such
// Blueprint, but for one they had said yes to themselves.
bool FMcpBrokenBlueprintAskedTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    if (McpHandlerUtils::IsPlaySessionRunning())
    {
        AddError(TEXT("a Play session runs already; this test starts and ends its own"));
        return false;
    }
    const TWeakObjectPtr<UBlueprint> Unasked = BlueprintToBreak(), Accepted = BlueprintToBreak();
    if (!TestTrue(TEXT("two Blueprints"), Unasked.IsValid() && Accepted.IsValid()))
    {
        return false;
    }
    Unasked->Status = Accepted->Status = BS_Error;
    Unasked->bDisplayCompilePIEWarning = true;
    Accepted->bDisplayCompilePIEWarning = false;
    McpPlaySession::RequestPlay();
    const double Until = FPlatformTime::Seconds() + 60.0;
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Unasked, Accepted, Until]() -> bool
    {
        const UWorld* World = McpHandlerUtils::GetPlayWorld();
        const bool bPlays = World && World->HasBegunPlay();
        if (!bPlays && FPlatformTime::Seconds() < Until)
        {
            return false;
        }
        TestTrue(TEXT("Play starts past both"), bPlays);
        TestTrue(TEXT("the editor asks about the one again"), Unasked.IsValid() && Unasked->bDisplayCompilePIEWarning);
        TestFalse(TEXT("and still not about the one it was told yes for"), Accepted.IsValid() && Accepted->bDisplayCompilePIEWarning);
        TestTrue(TEXT("a Play a call started is nobody's to disturb, unless somebody sits at the editor"), McpPlaySession::HeldThePlayer(1.0).IsEmpty() || FApp::HasFocus());
        TestEqual(TEXT("and a call that may be the same caller's is not refused in it"), McpPlaySession::RefuseSecondPlay(), FString());
        GEditor->RequestEndPlayMap();
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Unasked, Accepted, Until]() -> bool
    {
        if (McpHandlerUtils::IsPlaySessionRunning() && FPlatformTime::Seconds() < Until)
        {
            return false;
        }
        Discard(Unasked.Get());
        Discard(Accepted.Get());
        return true;
    }));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpHeldThePlayerTest, "EngineWire.Play.HeldThePlayer",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A call that holds the game of somebody who pressed Play in the editor is told for how long; a short one is not.
bool FMcpHeldThePlayerTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    TestEqual(TEXT("with no Play there is nobody to hold up"), McpPlaySession::HeldThePlayer(1.0), FString());
    if (McpHandlerUtils::IsPlaySessionRunning())
    {
        AddError(TEXT("a Play session runs already; this test starts and ends its own"));
        return false;
    }
    ADD_LATENT_AUTOMATION_COMMAND(FStartPIECommand(false)); // as the editor's own button starts it
    const double Until = FPlatformTime::Seconds() + 60.0;
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Until]() -> bool
    {
        const UWorld* World = McpHandlerUtils::GetPlayWorld();
        const bool bPlays = World && World->HasBegunPlay();
        if (!bPlays && FPlatformTime::Seconds() < Until)
        {
            return false;
        }
        TestTrue(TEXT("Play has begun"), bPlays);
        const FString Said = McpPlaySession::HeldThePlayer(0.74);
        TestTrue(FString::Printf(TEXT("a call that held it is told for how long, and what to do (%s)"), *Said), Said.Contains(TEXT("0.7 s")) && Said.Contains(TEXT("options.afterPlay")));
        TestEqual(TEXT("a frame's share is not worth a word"), McpPlaySession::HeldThePlayer(0.03), FString());
        const FString Second = McpPlaySession::RefuseSecondPlay();
        TestTrue(FString::Printf(TEXT("a call that asks for a Play is told whose this one is, and how to wait (%s)"), *Second), Second.Contains(TEXT("not through EngineWire")) && Second.Contains(TEXT("options.afterPlay")));
        TestTrue(TEXT("what waits for its end waits"), McpPlaySession::PlayHolds());
        GEditor->RequestEndPlayMap();
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Until]() -> bool
    {
        if (McpHandlerUtils::IsPlaySessionRunning() && FPlatformTime::Seconds() < Until)
        {
            return false;
        }
        TestTrue(TEXT("and for a moment longer: they may start it again"), McpPlaySession::PlayHolds());
        return true;
    }));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpWhosePlayTest, "EngineWire.Play.WhosePlay",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Several sessions of one app call with one token, and each was told that a Play another had started was its own to stop.
bool FMcpWhosePlayTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    const auto Whose = [](const TCHAR* Client, const TCHAR* Caller, const TCHAR* CallerClient)
    {
        return McpPlaySession::IsCallersPlay(TEXT("legacy"), Client, Caller, CallerClient);
    };
    TestEqual(TEXT("the session that started it"), Whose(TEXT("one-1"), TEXT("legacy"), TEXT("one-1")), 1);
    TestEqual(TEXT("another session of that app"), Whose(TEXT("one-1"), TEXT("legacy"), TEXT("two-2")), 0);
    TestEqual(TEXT("one that gave no word for itself leaves it open"), Whose(TEXT("one-1"), TEXT("legacy"), TEXT("")), -1);
    TestEqual(TEXT("another app, whatever it calls itself"), Whose(TEXT("one-1"), TEXT("loopback"), TEXT("one-1")), 0);

    FParsedHttpRequest Request;
    TestEqual(TEXT("no label and no session is no word"), McpClientLabel(Request), FString());
    Request.SessionId = TEXT("a-session-id");
    TestTrue(TEXT("a session is told by a piece of its hash, never by its id"),
             McpClientLabel(Request).StartsWith(TEXT("session-")) && !McpClientLabel(Request).Contains(Request.SessionId));
    Request.ClientLabel = TEXT("my game <b>\"-4711");
    TestEqual(TEXT("a label is quoted as a plain word"), McpClientLabel(Request), FString(TEXT("mygameb-4711")));
    return true;
}
#endif
