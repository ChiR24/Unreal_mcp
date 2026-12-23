#include "Domains/Scripts/McpScript.h"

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
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpScriptRollbackTest, "EngineWire.Scripts.Rollback",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A script stopped by a refused step takes back what the steps before it did, and says so. The refused step had opened an
// undo step and kept nothing in it: its Blueprint was named in notUndone, as one the rollback had not reached, beside the
// node that rollback had just taken back. The Blueprint was there before, only in memory: its first save, by the script's
// first step, does not make it an asset the script made.
bool FMcpScriptRollbackTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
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
    const FMcpCapturedResponse Reply = McpCaptureResponse(Id, [&]
    {
        // In the brackets of a request, whose changes the journal keeps as its own; those of the one that runs this test if any.
        Subsystem->IsProcessingAutomationRequest() ? Run() : Subsystem->RunLatentReply(Id, TEXT("system_control run_script"), Run);
    }, false);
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
    return true;
}
#endif
