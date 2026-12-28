#include "Core/Journal/McpChangeJournal.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/StaticMeshComponent.h"
#include "Core/Journal/McpChangeJournalState.h"
#include "Core/Journal/McpValidateDelta.h"
#include "Dom/JsonObject.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"
#include "Foundation/BridgeHelpers/Assets/McpMeshBuild.h"
#include "Foundation/BridgeHelpers/Blueprints/McpNewBlueprint.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "GameFramework/Actor.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Safety/McpSafeOperationsUnsavedLevels.h"
#include "Testing/McpIsolatedTest.h"
#include "PhysicalMaterials/PhysicalMaterial.h"
#include "ScopedTransaction.h"
#include "StaticMeshCompiler.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpChangeJournalDirtyTest, "EngineWire.Core.ChangeJournal.MarkedDirty",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A handler that edits an asset without Modify() still marks its package dirty. Inside a request that is the call's own
// change, named among the assets it changed; outside one it is nobody's and makes no row.
bool FMcpChangeJournalDirtyTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    if (!McpRequireIsolatedTest(*this)) return false;
    using namespace McpChangeJournal;
    const FString Path = TEXT("/Game/_McpScratch/") + FGuid::NewGuid().ToString(EGuidFormats::Digits) + TEXT("/McpJournalDirtyTest");
    FJournalState& State = JournalState();
    const int32 Depth = State.RequestDepth;
    const FString RequestId = State.RequestId;
    const FString Action = State.Action;
    State.RequestDepth = 0;
    State.RequestId.Reset();
    State.Action.Reset();

    UPackage* Package = CreatePackage(*Path);
    UPhysicalMaterial* Material = NewObject<UPhysicalMaterial>(Package, TEXT("McpJournalDirtyTest"), RF_Public);
    const auto HasRow = [&State, &Path]() { return State.Entries.ContainsByPredicate([&Path](const FJournalEntry& Row) { return Row.Path == Path; }); };
    Package->SetDirtyFlag(false);
    Material->MarkPackageDirty();
    TestFalse(TEXT("marked dirty outside a request it is no row"), HasRow());
    Package->SetDirtyFlag(false);
    BeginRequest(TEXT("journal-dirty-test"), TEXT("inspect journal_dirty_test"));
    Material->MarkPackageDirty();
    TArray<FString> Changed;
    AssetsChangedBy(TEXT("journal-dirty-test"), Changed);
    TestTrue(TEXT("marked dirty inside a request it is an asset the call changed"), Changed.Contains(Path));
    // The reply names it once while it stays unsaved, and again when it is changed after a save.
    const auto Told = [&Path](const TSharedRef<FJsonObject>& Reply)
    {
        McpValidateDelta::AddWarnings(TEXT("journal-dirty-test"), Reply);
        TArray<FString> Said;
        Reply->TryGetStringArrayField(TEXT("warnings"), Said);
        return Said.ContainsByPredicate([&Path](const FString& Each) { return Each.Contains(TEXT("unsaved")) && Each.Contains(Path); });
    };
    const TSharedRef<FJsonObject> Unsaved = MakeShared<FJsonObject>();
    Unsaved->SetBoolField(TEXT("saved"), false);
    TestFalse(TEXT("a reply that says saved false is not told twice"), Told(Unsaved));
    TestTrue(TEXT("left unsaved, it is named in the reply"), Told(MakeShared<FJsonObject>()));
    TestFalse(TEXT("once"), Told(MakeShared<FJsonObject>()));
    FMcpCapabilityPrincipal Other;
    Other.Client = TEXT("another session");
    {
        // As a reply has it: its caller is the active one, the request's own record is forgotten before the warnings come.
        const McpCapabilityPrincipal::FActiveRequestScope As(&Other);
        TestTrue(TEXT("another session is told of its own change, though the first was told"), Told(MakeShared<FJsonObject>()));
        TestFalse(TEXT("once as well"), Told(MakeShared<FJsonObject>()));
    }
    Package->SetDirtyFlag(false);
    TestFalse(TEXT("not when it is saved"), Told(MakeShared<FJsonObject>()));
    Material->MarkPackageDirty();
    TestTrue(TEXT("and again when it is changed after that"), Told(MakeShared<FJsonObject>()));
    EndRequest();
    // Changed in an earlier turn of a call that answers now: judged as it is by then.
    BeginRequest(TEXT("journal-dirty-test"), TEXT("inspect journal_dirty_test"));
    const auto Later = [&Path]()
    {
        const TSharedRef<FJsonObject> Reply = MakeShared<FJsonObject>();
        Reply->SetArrayField(TEXT("changedPackages"), McpHandlerUtils::ToJsonStringArray({Path}));
        return Reply;
    };
    Package->SetDirtyFlag(false);
    TestFalse(TEXT("saved by a later turn, it is not named"), Told(Later()));
    Package->SetDirtyFlag(true);
    TestTrue(TEXT("still unsaved, it is"), Told(Later()));
    EndRequest();

    // Which of its changes no undo takes back. The asset has unsaved edits by now, where a step that records it before an
    // edit (Modify(false), nothing changed yet) once read as a change. All in one frame, as a script's steps are.
    const auto Outside = [&](const bool bStep, const bool bTransactional, const bool bEdit)
    {
        BeginRequest(TEXT("journal-outside-test"), TEXT("inspect journal_outside_test"));
        const uint64 Before = State.Seq;
        {
            const TUniquePtr<FScopedTransaction> Step = bStep ? MakeUnique<FScopedTransaction>(FText::FromString(TEXT("Mcp Journal Test"))) : nullptr;
            bTransactional ? Material->SetFlags(RF_Transactional) : Material->ClearFlags(RF_Transactional);
            Material->Modify(false); // as a handed step records it before the edit
            if (bEdit) { Material->Modify(); }
        }
        const bool bOutside = ChangedOutsideUndo(Before).Contains(Path);
        EndRequest();
        return bOutside;
    };
    TestFalse(TEXT("recorded by a step and left alone it is no change"), Outside(true, true, false));
    TestFalse(TEXT("nor with no step open"), Outside(false, true, false));
    TestFalse(TEXT("changed in a step that holds it, undo takes that back"), Outside(true, true, true));
    TestTrue(TEXT("an object no step can hold is changed outside undo"), Outside(true, false, true));
    TestTrue(TEXT("and so is one changed with no step open"), Outside(false, true, true));

    State.Entries.RemoveAll([&Path](const FJournalEntry& Kept) { return Kept.Path == Path; });
    Reindex(State);
    Package->SetDirtyFlag(false);
    Material->MarkAsGarbage();
    Package->MarkAsGarbage();
    State.RequestDepth = Depth;
    State.RequestId = RequestId;
    State.Action = Action;
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpChangeJournalValidatedTest, "EngineWire.Core.ChangeJournal.ValidatesAll",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A dozen small assets of one call are all validated: only the first eight were, and nobody ever followed the warning that said so.
bool FMcpChangeJournalValidatedTest::RunTest(const FString& Parameters)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    using namespace McpChangeJournal;
    FJournalState& State = JournalState();
    const TGuardValue<int32> Depth(State.RequestDepth, 0);
    const TGuardValue<FString> Id(State.RequestId, FString()), Action(State.Action, FString());
    TArray<UPhysicalMaterial*> Made;
    BeginRequest(TEXT("journal-validates-test"), TEXT("asset journal_validates_test"));
    for (int32 Index = 0; Index < 12; ++Index)
    {
        const FString Name = FString::Printf(TEXT("McpJournalValidates%d"), Index);
        Made.Add(NewObject<UPhysicalMaterial>(CreatePackage(*(TEXT("/Game/_McpScratch/") + Name)), *Name, RF_Public));
        Made.Last()->MarkPackageDirty();
    }
    TArray<FString> Changed;
    AssetsChangedBy(TEXT("journal-validates-test"), Changed);
    TestEqual(TEXT("the call changed them all"), Changed.Num(), Made.Num());
    const TSharedRef<FJsonObject> Reply = MakeShared<FJsonObject>();
    McpValidateDelta::AddWarnings(TEXT("journal-validates-test"), Reply);
    TestFalse(TEXT("none is said to be left out"), Reply->HasField(TEXT("assetsNotValidated")));
    EndRequest();
    State.Entries.RemoveAll([](const FJournalEntry& Kept) { return Kept.Path.Contains(TEXT("McpJournalValidates")); });
    Reindex(State);
    for (UPhysicalMaterial* Material : Made)
    {
        Material->GetPackage()->SetDirtyFlag(false);
        Material->GetPackage()->MarkAsGarbage();
        Material->MarkAsGarbage();
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpChangeJournalMeshTest, "EngineWire.Core.ChangeJournal.MeshBuiltAgain",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A car's body imported again left the car's Blueprint "with unsaved changes": of fourteen such calls eight were followed by one that
// saved it, though nothing of it had changed.
bool FMcpChangeJournalMeshTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    if (!McpRequireIsolatedTest(*this)) return false;
    using namespace McpChangeJournal;
    FJournalState& State = JournalState();
    const TGuardValue<int32> Depth(State.RequestDepth, 0);
    const TGuardValue<FString> Id(State.RequestId, FString()), Action(State.Action, FString());
    const FString Folder = TEXT("/Game/_McpScratch/McpJournalMesh_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
    UStaticMesh* const Mesh = DuplicateObject<UStaticMesh>(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")), CreatePackage(*(Folder + TEXT("/SM_Body"))), TEXT("SM_Body"));
    UPackage* const Package = CreatePackage(*(Folder + TEXT("/BP_Car")));
    UBlueprint* const Car = FKismetEditorUtilities::CreateBlueprint(AActor::StaticClass(), Package, TEXT("BP_Car"), BPTYPE_Normal, UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
    USCS_Node* const Node = Car->SimpleConstructionScript->CreateNode(UStaticMeshComponent::StaticClass(), TEXT("Body"));
    Car->SimpleConstructionScript->AddNode(Node);
    UStaticMeshComponent* const Body = CastChecked<UStaticMeshComponent>(Node->ComponentTemplate);
    Body->SetStaticMesh(Mesh);
    const auto IsLeftChanged = [&](bool bTold)
    {
        Package->SetDirtyFlag(false);
        BeginRequest(TEXT("journal-mesh-test"), TEXT("asset journal_mesh_test"));
        {
            const TUniquePtr<FMcpMeshBuild> Building = bTold ? MakeUnique<FMcpMeshBuild>() : nullptr;
            Mesh->GetSourceModel(0).BuildSettings.BuildScale3D.X += 0.5; // built the same as before, it changes nothing and no part is told
            Mesh->Build(true);
            FStaticMeshCompilingManager::Get().FinishCompilation({Mesh});
        }
        TArray<FString> Changed;
        AssetsChangedBy(TEXT("journal-mesh-test"), Changed);
        EndRequest();
        TestEqual(TEXT("it is named as changed just when it is left so"), Changed.Contains(Package->GetName()), Package->IsDirty());
        return Package->IsDirty();
    };
    TestFalse(TEXT("a call that builds a mesh again leaves a Blueprint with it as it was"), IsLeftChanged(true));
    TestTrue(TEXT("which the engine by itself does not"), IsLeftChanged(false));
    Body->SetLODDataCount(1, 1);
    TestTrue(TEXT("a part with colours painted on its mesh is fitted to the new one"), IsLeftChanged(true));

    State.Entries.RemoveAll([&Folder](const FJournalEntry& Kept) { return Kept.Path.StartsWith(Folder); });
    Reindex(State);
    McpLetGoBlueprint(Car);
    for (UObject* Made : TArray<UObject*>{Mesh, Mesh->GetPackage(), Package})
    {
        Made->GetPackage()->SetDirtyFlag(false);
        Made->MarkAsGarbage();
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPreserveUntitledTemplate, "EngineWire.Preservation.UntitledTemplate",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A level opened from a template is dirty with nobody's work in it, until anything marks it dirty again.
bool FMcpPreserveUntitledTemplate::RunTest(const FString&)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    using namespace McpChangeJournal;
    const UWorld* World = McpHandlerUtils::GetEditorWorldUnheld();
    UPackage* const Open = World ? World->GetOutermost() : nullptr;
    const bool bOpenIsOne = IsPristineTemplate(Open);
    ON_SCOPE_EXIT { RememberTemplate(bOpenIsOne ? Open : nullptr); };
    UPackage* Template = McpCreatePackageOrNull(TEXT("/Temp/McpTemplate_") + FGuid::NewGuid().ToString(EGuidFormats::Digits));
    if (!TestNotNull(TEXT("template package"), Template)) return false;
    Template->SetDirtyFlag(true);
    TestFalse(TEXT("unknown dirty package is not pristine"), IsPristineTemplate(Template));
    RememberTemplate(Template);
    TestTrue(TEXT("template observed at load"), IsPristineTemplate(Template));
    Template->MarkPackageDirty();
    TestFalse(TEXT("nontransactional edit invalidates it while already dirty"), IsPristineTemplate(Template));
    Template->SetDirtyFlag(false);
    Template->SetDirtyFlag(true);
    TestFalse(TEXT("changing dirtiness cannot recover template status"), IsPristineTemplate(Template));
    Template->SetDirtyFlag(false);
    Template->MarkAsGarbage();
    return true;
}

#endif
