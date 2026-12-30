#include "Testing/McpIsolatedTest.h"
#include "Domains/Scripts/McpScript.h"
#include "Domains/Scripts/Tests/McpDailyCalls.h"
#include "Tests/AutomationCommon.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Core/Security/McpPrequeueGate.h"
#include "Foundation/BridgeHelpers/Blueprints/McpNewBlueprint.h"
#include "EdGraph/EdGraph.h"
#include "Editor.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "EngineWireSubsystem.h"
#include "GameFramework/Actor.h"
#include "HAL/FileManager.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"
#include <string_view>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpScriptRollbackTest, "EngineWire.Scripts.Rollback",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A script stopped by a refused step takes back what the steps before it did, and says so. The refused step had opened an
// undo step and kept nothing in it: its Blueprint was named in notUndone, as one the rollback had not reached, beside the
// node that rollback had just taken back. The Blueprint was there before, only in memory: its first save, by the script's
// first step, does not make it an asset the script made.
bool FMcpScriptRollbackTest::RunTest(const FString& Parameters)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    UEngineWireSubsystem* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
    // Under /Game: the journal, which tells what a step changed, keeps nothing of /Temp.
    const FString Path = TEXT("/Game/McpScriptRollback_") + FGuid::NewGuid().ToString(EGuidFormats::Digits) + TEXT("/BP_Rollback");
    UPackage* Package = CreatePackage(*Path);
    UBlueprint* Blueprint = FKismetEditorUtilities::CreateBlueprint(AActor::StaticClass(), Package, TEXT("BP_Rollback"), BPTYPE_Normal,
                                                                    UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
    const UEdGraph* Events = Blueprint ? FBlueprintEditorUtils::FindEventGraph(Blueprint) : nullptr;
    if (!TestTrue(TEXT("a Blueprint with an event graph"), Subsystem && Events))
    {
        return false;
    }
    Blueprint->MarkPackageDirty(); // unsaved work, as the editor leaves a new asset
    // What an earlier test left in the undo history can be stale: a compile then clears it, the script's own steps with it.
    GEditor->ResetTransaction(FText::FromString(TEXT("script rollback test")));
    const FString Id = TEXT("script-rollback-test");
    ON_SCOPE_EXIT
    {
        McpPrequeueGate::ForgetRequestPrincipal(Id);
        Package->SetDirtyFlag(false);
        McpLetGoBlueprint(Blueprint);
        Package->MarkAsGarbage();
        IFileManager::Get().DeleteDirectory(*FPaths::GetPath(FPackageName::LongPackageNameToFilename(Path)), false, true);
    };
    FMcpCapabilityPrincipal Owner;
    Owner.Identity = TEXT("test:script-rollback");
    Owner.Scopes = {EMcpCapabilityScope::Admin};
    Owner.bAuthenticated = true;
    TestTrue(TEXT("the script's caller is kept"), McpPrequeueGate::RememberRequestPrincipal(Id, Owner));
    const TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
    Payload->SetStringField(TEXT("subAction"), TEXT("run_script"));
    Payload->SetStringField(TEXT("script"), FString::Printf(TEXT(R"((let made (blueprint.edit_graph :edit "create_node" :blueprintPath "%s" :graphName "EventGraph" :nodeType "CallFunction" :memberName "PrintString"))
(blueprint.edit_graph :edit "connect_pins" :blueprintPath "%s" :graphName "EventGraph" :fromNodeId made.nodeId :fromPinName "NoSuchPin" :toNodeId made.nodeId :toPinName "execute"))"), *Path, *Path));

    const int32 NodesBefore = Events->Nodes.Num();
    const auto Run = [&] { Subsystem->RunHandlerInProcess(Id, TEXT("system_control"), Payload, nullptr); };
    const auto Answer = [&]
    {
        // In the brackets of a request, whose changes the journal keeps as its own; those of the one that runs this test if any.
        return McpCaptureResponse(Id, [&] { Subsystem->IsProcessingAutomationRequest() ? Run() : Subsystem->RunLatentReply(Id, TEXT("system_control run_script"), Run); }, false);
    };
    const FMcpCapturedResponse Reply = Answer();
    if (Reply.ErrorCode == TEXT("SCRIPT_UNAVAILABLE"))
    {
        AddWarning(TEXT("Not run: a script needs the native MCP gateway, which is off in this editor (bEnableNativeMCP)."));
        return true;
    }
    TestEqual(FString::Printf(TEXT("the second step is refused (%s)"), *Reply.Message), Reply.ErrorCode, FString(TEXT("PIN_NOT_FOUND")));
    TestEqual(TEXT("the first one's node is gone"), Events->Nodes.Num(), NodesBefore);
    TestTrue(TEXT("and the script says it was rolled back"), Reply.Result.IsValid() && Reply.Result->GetBoolField(TEXT("rolledBack")));
    TestFalse(TEXT("naming nothing as left behind"), Reply.Result.IsValid() && Reply.Result->HasField(TEXT("notUndone")));
    TestFalse(TEXT("nor the Blueprint as one to delete"), Reply.Result.IsValid() && Reply.Result->HasField(TEXT("cleanupCall")));
    // The step that made the node had saved it: a restart without a save brought the failed script's node back.
    TArray<uint8> Bytes;
    FFileHelper::LoadFileToArray(Bytes, *FPackageName::LongPackageNameToFilename(Path, FPackageName::GetAssetPackageExtension()));
    const std::string_view Holds(reinterpret_cast<const char*>(Bytes.GetData()), Bytes.Num());
    const auto Names = [&Holds](const char* Name) { return Holds.find(Name) != std::string_view::npos; };
    TestTrue(TEXT("and its file holds the Blueprint without the node too"), Names("BP_Rollback") && !Names("PrintString") && !Package->IsDirty());

    // A refused write of code puts the Blueprint back by hand, outside any undo step: it was named as left changed.
    Payload->SetStringField(TEXT("script"), FString::Printf(TEXT(R"ew((blueprint.write_graph_from_code :blueprintPath "%s" :code "(event Custom|Once (Development|PrintString (NoSuchNode 1)))"))ew"), *Path));
    const FMcpCapturedResponse Write = Answer();
    TestTrue(FString::Printf(TEXT("code with an unknown node is refused (%s)"), *Write.Message), Write.ErrorCode == TEXT("CODE_INVALID") && Events->Nodes.Num() == NodesBefore);
    TestFalse(TEXT("and leaves nothing changed"), Write.Result.IsValid() && Write.Result->HasField(TEXT("notUndone")));

    // What a refused step says beside its message reaches the script's caller, as a direct call's caller has it: a batch names
    // the step it stopped at, a wire the outputs its node does have. The message itself is not said twice.
    Payload->SetStringField(TEXT("script"), FString::Printf(TEXT(R"((blueprint.edit_graph :edit "batch" :blueprintPath "%s" :graphName "EventGraph" :operations (list (obj :edit "connect_pins" :fromNodeId "NoSuchNode" :fromPinName "then" :toNodeId "NoSuchNode" :toPinName "execute"))))"), *Path));
    const FMcpCapturedResponse Batch = Answer();
    const TSharedPtr<FJsonObject>* Detail = nullptr;
    const bool bDetail = Batch.Result.IsValid() && Batch.Result->TryGetObjectField(TEXT("stepDetail"), Detail) && Detail;
    TestTrue(FString::Printf(TEXT("a batch refused in a script says at which step (%s)"), *Batch.Message), bDetail && (*Detail)->HasField(TEXT("failedIndex")));
    TestFalse(TEXT("and nothing the message said"), bDetail && ((*Detail)->HasField(TEXT("success")) || (*Detail)->HasField(TEXT("message"))));

    // With keep a stop leaves what the finished steps did: one model that failed took hundreds of finished ones back with it.
    Payload->SetBoolField(TEXT("keep"), true);
    Payload->SetStringField(TEXT("script"), FString::Printf(TEXT(R"((blueprint.edit_graph :edit "create_node" :blueprintPath "%s" :graphName "EventGraph" :nodeType "CallFunction" :memberName "PrintString")
(control_actor.get_transform :actorName "NoSuchActorToTry"))"), *Path));
    const FMcpCapturedResponse Kept = Answer();
    TestTrue(FString::Printf(TEXT("kept, it says so (%s)"), *Kept.Message), Kept.ErrorCode == TEXT("ACTOR_NOT_FOUND") && Kept.Message.Contains(TEXT("was kept")) &&
             Kept.Result.IsValid() && !Kept.Result->GetBoolField(TEXT("rolledBack")) && !Kept.Result->HasField(TEXT("notUndone")));
    TestTrue(TEXT("and names what it changed"), McpHandlerUtils::GetStringArrayField(Kept.Result, TEXT("changedPackages")).Contains(Path));
    TestEqual(TEXT("and the node stays"), Events->Nodes.Num(), NodesBefore + 1);
    Payload->RemoveField(TEXT("keep"));

    // With rollback one that finished is taken back too, and still says what it returned: something is tried, looked at, and gone.
    Payload->SetBoolField(TEXT("rollback"), true);
    Payload->SetStringField(TEXT("script"), FString::Printf(TEXT(R"((let made (blueprint.edit_graph :edit "create_node" :blueprintPath "%s" :graphName "EventGraph" :nodeType "CallFunction" :memberName "PrintString"))
(return made.nodeId))"), *Path));
    const FMcpCapturedResponse Trial = Answer();
    FString Node;
    TestTrue(FString::Printf(TEXT("a trial returns what it found (%s)"), *Trial.Message), Trial.bSuccess && Trial.Result.IsValid() && Trial.Result->TryGetStringField(TEXT("returned"), Node) && !Node.IsEmpty());
    TestTrue(FString::Printf(TEXT("says that nothing of it is left, and names no change (%s %s)"), *Trial.Message, *FString::Join(McpHandlerUtils::GetStringArrayField(Trial.Result, TEXT("changedPackages")), TEXT(", "))),
             Trial.bSuccess && Trial.Result->GetBoolField(TEXT("rolledBack")) && !Trial.Result->HasField(TEXT("changedPackages")));
    TestTrue(TEXT("and nothing is, nor to be saved"), Events->Nodes.Num() == NodesBefore + 1 && !Package->IsDirty());
    Payload->RemoveField(TEXT("rollback"));

    // A component a failed script had added, compiled and saved leaves its name free: the class kept it, so the next "A" became
    // "A_1" and what was to go under "A" failed. One plain undo compiles nothing, and says so: it puts back "up to date" too.
    const FString Adds = FString(TEXT(R"((blueprint.edit_scs :edit "modify" :blueprintPath "%s" :applyAndSave true :operations (list (obj :type "add_component" :componentName "A" :componentClass "SceneComponent") (obj :type "add_component" :componentName "B" :componentClass "SceneComponent" :attachTo "A"))))")).Replace(TEXT("%s"), *Path);
    const auto InClass = [Blueprint](const TCHAR* Name) { return Blueprint->GeneratedClass && Blueprint->GeneratedClass->FindPropertyByName(Name) != nullptr; };
    Payload->SetStringField(TEXT("script"), Adds + TEXT("\n(control_actor.get_transform :actorName \"NoSuchActorToTry\")"));
    const FMcpCapturedResponse Took = Answer();
    TestTrue(FString::Printf(TEXT("the class goes back with the components (%s)"), *Took.Message), Took.ErrorCode == TEXT("ACTOR_NOT_FOUND") && !InClass(TEXT("A")) && !InClass(TEXT("B")));
    Payload->SetStringField(TEXT("script"), Adds);
    const FMcpCapturedResponse Again = Answer();
    TestTrue(FString::Printf(TEXT("the same two go in under their names (%s)"), *Again.Message), Again.bSuccess && InClass(TEXT("A")) && InClass(TEXT("B")) && !InClass(TEXT("A_1")));
    const TSharedPtr<FJsonObject> Undo = MakeShared<FJsonObject>();
    Undo->SetStringField(TEXT("subAction"), TEXT("undo"));
    const FMcpCapturedResponse Back = McpCaptureResponse(Id, [&] { Subsystem->RunHandlerInProcess(Id, TEXT("control_editor"), Undo, nullptr); }, false);
    TestTrue(FString::Printf(TEXT("undone by hand, the class waits for a compile, as it says (%s)"), *Back.Message), Back.bSuccess && InClass(TEXT("A")) && Blueprint->Status == BS_Dirty &&
             FString::Join(McpHandlerUtils::GetStringArrayField(Back.Result, TEXT("warnings")), TEXT(" ")).Contains(TEXT("Not compiled since")));

    // A step that fails inside a (try ...) does not stop the script: its other value is taken, and the reply still tells the failure.
    Payload->SetStringField(TEXT("script"), TEXT(R"((let got (map n (range 3) (try (control_actor.get_transform :actorName "NoSuchActorToTry") (+ n 7))))
(let none (try (control_actor.get_transform :actorName "NoSuchActorToTry")))
(return (+ got.0 got.2 (if (== none null) 100 0))))"));
    const FMcpCapturedResponse Tried = Answer();
    double Sum = 0.0;
    TArray<FString> Rows;
    TestTrue(FString::Printf(TEXT("a script goes on past a step it only tries (%s)"), *Tried.Message), Tried.bSuccess && Tried.Result.IsValid() && Tried.Result->TryGetNumberField(TEXT("returned"), Sum));
    TestEqual(TEXT("with the other value, null where none is given"), Sum, 116.0);
    TestTrue(TEXT("a loop's failures are one row, with how often"), Tried.Result.IsValid() && Tried.Result->TryGetStringArrayField(TEXT("steps"), Rows) && Rows.Num() == 2 &&
             Rows[0].Contains(TEXT("ACTOR_NOT_FOUND")) && Rows[0].EndsWith(TEXT(" x3")));

    // The same for a step that answers later: the pass after the wait meets its failure again and takes the other value.
    using namespace McpScript;
    TArray<McpGraphCode::FSExpr> Forms;
    FString Error;
    FRunLimits Limits;
    Limits.DeadlineSeconds = FPlatformTime::Seconds() + 5.0;
    TestTrue(TEXT("parses"), McpGraphCode::ParseScript(TEXT("(let a (try (control_actor.get_transform :actorName \"X\") 7))\n(return a)"), Forms, Error));
    for (const bool bTry : {true, false})
    {
        FRunner Later(*Subsystem, TEXT("script-test-tried"), nullptr, Owner, TSet<FString>(), Limits);
        Later.Steps.AddDefaulted();
        Later.Waiting = TEXT("script-test-tried#step1");
        Later.bTried = bTry;
        FMcpCapturedResponse Gone;
        Gone.bCaptured = Gone.bInRequest = true;
        Gone.ErrorCode = TEXT("ACTOR_NOT_FOUND");
        const bool bGoesOn = Later.Resume(Gone);
        TestEqual(bTry ? TEXT("its failure inside a try lets the run go on") : TEXT("outside one it stops it"), bGoesOn, bTry);
        TestEqual(TEXT("with its own code when it stops"), Later.ErrorCode, bTry ? FString() : FString(TEXT("ACTOR_NOT_FOUND")));
        TestTrue(TEXT("to the other value"), !bTry || (Later.Run(Forms) && Later.Returned.IsValid() && Later.Returned->AsNumber() == 7.0));
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpScriptRestsTest, "EngineWire.Scripts.Rests",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A script that has held the editor for a stretch lets it go before its next call, and goes on from there: a set of forty models
// was stopped at the 25th second, and what it had done to them undone.
bool FMcpScriptRestsTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    if (!McpRequireIsolatedTest(*this)) return false;
    const TSharedRef<FMcpDaily> Daily = MakeShared<FMcpDaily>(*this);
    {
        const TGuardValue<double> Short(McpScript::StretchSeconds, 0.0);
        Daily->Start(TEXT(R"ew((let made (map end (list "_A" "_B" "_P")
  (control_actor.spawn :spawnKind "class" :classPath "/Script/Engine.TargetPoint" :actorName (+ "DAILY" end)) 1))
(return (list (len made))))ew"));
    }
    TestFalse(TEXT("between two calls the editor has its turn"), Daily->IsDone());
    TestTrue(TEXT("the first one made"), Daily->Actor<AActor>(TEXT("_A")) != nullptr);
    TestTrue(TEXT("and the next not yet"), Daily->Actor<AActor>(TEXT("_B")) == nullptr);
    const double Until = FPlatformTime::Seconds() + 20.0;
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Daily, Until]() -> bool
    {
        if (!Daily->IsDone() && FPlatformTime::Seconds() < Until)
        {
            return false;
        }
        TestEqual(TEXT("then it goes on to its end"), Daily->Finish(), FString(TEXT("3")));
        TestTrue(TEXT("with every call made"), Daily->Actor<AActor>(TEXT("_B")) && Daily->Actor<AActor>(TEXT("_P")));
        return true;
    }));
    return true;
}
#endif
