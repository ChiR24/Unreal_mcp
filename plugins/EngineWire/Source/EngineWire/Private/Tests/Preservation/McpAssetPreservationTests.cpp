#include "CoreMinimal.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Domains/ControlActor/Placement/McpPartPlacement.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "Engine/StaticMesh.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPCompileHelpers.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Materials/Material.h"
#include "Testing/McpIsolatedTest.h"
#include "Domains/AssetWorkflow/Operations/McpAssetFbxImportOptions.h"
#include "Domains/AssetWorkflow/Operations/Delete/McpMigrateGroup.h"
#include "Domains/AssetWorkflow/Rename/McpAssetRenameFollowSupport.h"
#include "Domains/Inspect/Look/McpLookPair.h"
#include "Domains/Level/Copy/McpLevelCopyOperations.h"
#include "Domains/Level/Lifecycle/McpLevelDeletion.h"
#include "Domains/Sequence/McpSeqEditorSupport.h"
#include "Domains/SystemControl/McpSystemPrivate.h"
#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetOutputs.h"
#include "Foundation/Blueprint/McpAuditPreview.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "PhysicalMaterials/PhysicalMaterial.h"
#include "WorldPartition/WorldPartitionEditorPerProjectUserSettings.h"
#include "Safety/McpSafeOperationsUnsavedLevels.h"
#include "Tests/PathGate/McpPathGateFixture.h"
#include "Tests/McpTestFixtures.h"

namespace McpPreservation
{
FMcpCapturedResponse Run(const TCHAR* Parent, const TSharedPtr<FJsonObject>& Payload)
{
    const FString Id = FGuid::NewGuid().ToString();
    return McpCaptureResponse(Id, [&] { GEditor->GetEditorSubsystem<UEngineWireSubsystem>()->RunHandlerInProcess(Id, Parent, Payload, nullptr); }, false);
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPreserveScope, "EngineWire.Preservation.ExplicitScope", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpPreserveScope::RunTest(const FString&)
{
    FMcpPathGateFixture F;
    UPhysicalMaterial* One = F.Make<UPhysicalMaterial>(F.TeamA, TEXT("PM_One"));
    UPhysicalMaterial* Two = F.Make<UPhysicalMaterial>(F.TeamA, TEXT("PM_Two"));
    One->GetOutermost()->SetDirtyFlag(true);
    Two->GetOutermost()->SetDirtyFlag(true);
    const McpCapabilityPrincipal::FActiveRequestScope Scope(&F.A);
    const auto Save = McpTestFields({{TEXT("action"), TEXT("save_all")}});
    Save->SetArrayField(TEXT("assetPaths"), {});
    const auto Reply = McpPreservation::Run(TEXT("control_editor"), Save);
    TestEqual(TEXT("empty save refused"), Reply.ErrorCode, FString(TEXT("INVALID_ARGUMENT")));
    TestTrue(TEXT("both packages still dirty"), One->GetOutermost()->IsDirty() && Two->GetOutermost()->IsDirty());
    const auto Graph = McpTestFields({{TEXT("action"), TEXT("analyze_graph")}, {TEXT("assetPath"), F.PathOf(One) + TEXT(".Other")}});
    TestEqual(TEXT("wrong object suffix is not the package's first asset"), McpPreservation::Run(TEXT("manage_asset"), Graph).ErrorCode, FString(TEXT("ASSET_NOT_FOUND")));
    using namespace McpSystemControlHandlers;
    FString Why, Code;
    FMcpClassFiles Files;
    TestFalse(TEXT("contradictory class qualifiers"), McpFindClassFiles(McpTestFields({{TEXT("className"), TEXT("/Script/One.A")}, {TEXT("moduleName"), TEXT("Two")}}), Files, Why, Code));
    TestEqual(TEXT("preflight refusal"), Code, FString(TEXT("INVALID_ARGUMENT")));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPreserveAsset, "EngineWire.Preservation.AssetIdentity", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpPreserveAsset::RunTest(const FString&)
{
    FMcpPathGateFixture F;
    auto* Dest = F.Make<UPhysicalMaterial>(F.TeamA, TEXT("PM_Dest"));
    auto* Other = F.Make<UPhysicalMaterial>(F.TeamA, TEXT("PM_Source"));
    const FString Path = Dest->GetPathName();
    const FString Original = Other->GetPathName();
    FString Why, Code;
    TestFalse(TEXT("both names occupied"), McpClearImportTarget(F.TeamA, Dest->GetName(), TEXT("PM_Source.fbx"), true, Why, Code, true));
    TestTrue(TEXT("no early retirement"), Dest->GetPathName() == Path && Other->GetPathName() == Original && Dest->IsAsset());
    TestEqual(TEXT("alternate basename refused before replacement"), Code, FString(TEXT("SOURCE_NAME_TAKEN")));
    TestFalse(TEXT("a plain file asks first"), McpClearImportTarget(F.TeamA, Dest->GetName(), TEXT("T_New.png"), false, Why, Code, false));
    TestTrue(TEXT("and says how: ") + Why, Code == TEXT("DESTINATION_OCCUPIED") && Why.Contains(TEXT("overwrite: true")));
    TestTrue(TEXT("told so, it is written over in place"), McpClearImportTarget(F.TeamA, Dest->GetName(), TEXT("T_New.png"), true, Why, Code, false));
    TestFalse(TEXT("an FBX with options replaces nothing"), McpClearImportTarget(F.TeamA, Dest->GetName(), Dest->GetName() + TEXT(".fbx"), true, Why, Code, true));
    TestTrue(TEXT("and names the way: ") + Why, Code == TEXT("REPLACE_FAILED") && Why.Contains(TEXT("reimport puts the file into it")));
    const auto Delete = McpTestFields({{TEXT("subAction"), TEXT("delete")}, {TEXT("path"), Path}});
    const auto Reply = McpPreservation::Run(TEXT("manage_sequence"), Delete);
    TestEqual(TEXT("wrong kind refused"), Reply.ErrorCode, FString(TEXT("INVALID_SEQUENCE")));
    TestTrue(TEXT("asset still present"), IsValid(Dest) && Dest->IsAsset() && Dest->GetPathName() == Path);
    auto* Staged = NewObject<UPhysicalMaterial>();
    bool bReplaced = false;
    Dest->GetOutermost()->SetDirtyFlag(true);
    TestFalse(TEXT("dirty output retained"), McpMoveStagedToOutput(Staged, F.PathOf(Dest), UPhysicalMaterial::StaticClass(), nullptr, bReplaced, Why, Code));
    TestTrue(TEXT("unchanged after refusal"), !bReplaced && Staged->GetOutermost() == GetTransientPackage() && Dest->GetPathName() == Path);
    TestEqual(TEXT("dirty output did not reach save"), Code, FString(TEXT("REPLACE_FAILED")));
    const auto* Map = FindFProperty<FMapProperty>(UWorldPartitionEditorPerProjectUserSettings::StaticClass(), TEXT("PerWorldEditorSettings"));
    if (!TestNotNull(TEXT("real editor settings map"), Map)) return false;
    TMap<TSoftObjectPtr<UWorld>, FWorldPartitionPerWorldSettings> Views;
    const FSoftObjectPath From(TEXT("/Game/Maps/Source.Source")), To(TEXT("/Game/Maps/Destination.Destination"));
    Views.Add(TSoftObjectPtr<UWorld>(From));
    Views.Add(TSoftObjectPtr<UWorld>(To));
    TestFalse(TEXT("occupied settings entry cannot be replaced"), McpAssetRename::RekeySoftMapEntry(Map, &Views, From, To));
    TestTrue(TEXT("both settings remain"), Views.Num() == 2 && Views.Contains(TSoftObjectPtr<UWorld>(From)) && Views.Contains(TSoftObjectPtr<UWorld>(To)));
    TSet<FSoftObjectPath> Targets;
    const FSoftObjectPath Key(Dest);
    TestFalse(TEXT("preexisting value retained"), McpAssetRename::CanRekey(Key, Targets, true));
    TestTrue(TEXT("free key"), McpAssetRename::CanRekey(Key, Targets, false));
    TestFalse(TEXT("two sources cannot overwrite the same key"), McpAssetRename::CanRekey(Key, Targets, false));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPreserveFiles, "EngineWire.Preservation.Files", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpPreserveFiles::RunTest(const FString&)
{
    using namespace McpLevelHandlers;
    if (!McpRequireIsolatedTest(*this)) return false;
    const FString Root = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / (TEXT("Preservation_") + FGuid::NewGuid().ToString()));
    IFileManager::Get().MakeDirectory(*Root, true);
    ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Root, false, true); };
    const FString Path = Root / TEXT("Map.umap");
    FString Backup, Why, Code, Read;
    bool Existed = false;
    if (!TestTrue(TEXT("fixture"), FFileHelper::SaveStringToFile(TEXT("original"), *Path))) return false;
    TestTrue(TEXT("backup before overwrite"), BackupForOverwrite(Path, false, TEXT("level"), Existed, Backup, Why, Code) && Existed);
    TestTrue(TEXT("restores"), RestoreBackup(Path, Backup, false) && FFileHelper::LoadFileToString(Read, *Path) && Read == TEXT("original"));
    TestFalse(TEXT("lost backup never successful"), RestoreBackup(Path, Backup, false));
    FLevelCopyContext Context;
    Context.DestinationFilename = Path;
    Context.SourceFilename = Root / TEXT("incoming.umap");
    Context.bSourceBuiltDataExists = true;
    Context.SourceBuiltDataFilename = Root / TEXT("missing.uasset");
    Context.DestinationBuiltDataFilename = Root / TEXT("Map_BuiltData.uasset");
    TSharedPtr<FJsonObject> Report;
    if (!TestTrue(TEXT("incoming map"), FFileHelper::SaveStringToFile(TEXT("replacement"), *Context.SourceFilename))) return false;
    if (!TestTrue(TEXT("preserve the previous map"), BackupLevelCopyDestinations(Context, Report, Why, Code))) return false;
    TestFalse(TEXT("missing companion stops the copy"), CopyLevelMapAndArtifacts(Context, Report, Why, Code));
    TestTrue(TEXT("primary map put back after later failure"), Report && Report->GetBoolField(TEXT("rollbackSucceeded")) &&
        FFileHelper::LoadFileToString(Read, *Path) && Read == TEXT("original"));
    FExternalPackageDirectoryCopyPlan Plan;
    TestFalse(TEXT("overlapping actor trees refused"), BuildExternalPackageDirectoryCopyPlan(TEXT("/Game/A"), TEXT("/Game/A/Nested"), TEXT("__ExternalActors__"), true, Plan, Why, Code));
    const TArray<uint8> Bytes{1, 2, 3};
    TestTrue(TEXT("pair"), McpLook::PublishPair(Root / TEXT("look"), Bytes, TEXT("{}"), false, Why));
    TestFalse(TEXT("pair cannot overwrite without approval"), McpLook::PublishPair(Root / TEXT("look"), Bytes, TEXT("[]"), false, Why));
    TestTrue(TEXT("old metadata"), FFileHelper::LoadFileToString(Read, *(Root / TEXT("look.json"))) && Read == TEXT("{}"));
    bool bSkipped = false;
    const FString To = Root / TEXT("new");
    const FString Bulk = Root / TEXT("Map.ubulk");
    IFileManager::Get().MakeDirectory(*To, true);
    TestTrue(TEXT("source sidecar"), FFileHelper::SaveStringToFile(TEXT("bulk"), *Bulk));
    TestTrue(TEXT("existing header"), FFileHelper::SaveStringToFile(TEXT("prior"), *(To / TEXT("Map.umap"))));
    const TArray<FString> Files{TEXT("Map.umap"), TEXT("Map.ubulk")};
    TestTrue(TEXT("skip the whole package"), McpMigrate::CopyGroup(Root, To, Files, false, false, bSkipped, Why) && bSkipped);
    TestFalse(TEXT("no mixed sidecar"), FPaths::FileExists(To / TEXT("Map.ubulk")));
    TestTrue(TEXT("publish a complete package"), McpMigrate::CopyGroup(Root, To, Files, true, false, bSkipped, Why));
    TestTrue(TEXT("both match"), FFileHelper::LoadFileToString(Read, *(To / TEXT("Map.umap"))) && Read == TEXT("original") &&
        FFileHelper::LoadFileToString(Read, *(To / TEXT("Map.ubulk"))) && Read == TEXT("bulk"));
    const FString BadBase = Root / TEXT("invalid");
    TestTrue(TEXT("prior image"), FFileHelper::SaveArrayToFile(Bytes, *(BadBase + TEXT(".exr"))));
    IFileManager::Get().MakeDirectory(*(BadBase + TEXT(".json")), true);
    TestFalse(TEXT("metadata target is a directory"), McpLook::PublishPair(BadBase, TArray<uint8>{9}, TEXT("{}"), true, Why));
    TArray<uint8> Old;
    TestTrue(TEXT("no torn image"), FFileHelper::LoadFileToArray(Old, *(BadBase + TEXT(".exr"))) && Old == Bytes);
    const FString MissingMap = TEXT("/Game/McpNoMap_") + FGuid::NewGuid().ToString(EGuidFormats::Digits) / TEXT("Missing");
    const FString Sidecar = FPackageName::LongPackageNameToFilename(MissingMap + TEXT("_BuiltData"), FPackageName::GetAssetPackageExtension());
    IFileManager::Get().MakeDirectory(*FPaths::GetPath(Sidecar), true);
    ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*FPaths::GetPath(Sidecar), false, true); };
    if (!TestTrue(TEXT("companion without primary"), FFileHelper::SaveStringToFile(TEXT("lighting"), *Sidecar))) return false;
    FLevelFileDeletion Deletion;
    DeleteLevelFiles(MissingMap, true, Deletion);
    TestTrue(TEXT("missing primary preserves companion"), !Deletion.bSidecarDeleteAttempted && FFileHelper::LoadFileToString(Read, *Sidecar) && Read == TEXT("lighting"));
    TestFalse(TEXT("orphan sidecar"), McpMigrate::CopyGroup(Root, Root / TEXT("new"), {TEXT("Map.uexp")}, true, false, bSkipped, Why));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPreserveWorld, "EngineWire.Preservation.World", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpPreserveWorld::RunTest(const FString&)
{
    UPackage* Package = McpCreatePackageOrNull(TEXT("/Temp/McpDirty_") + FGuid::NewGuid().ToString(EGuidFormats::Digits));
    if (!TestNotNull(TEXT("temporary package"), Package)) return false;
    Package->SetDirtyFlag(true);
    TestTrue(TEXT("untracked dirty work retained"), McpSafeOperations::McpUntitledLevelHasEdits(Package));
    Package->SetDirtyFlag(false);
    Package->MarkAsGarbage();
    FPreviewScene Source;
    FMcpAuditPreview Preview;
    AActor* Actor = Source.GetWorld()->SpawnActor<AActor>();
    AActor* Copy = Preview.Actor(Actor);
    if (!TestTrue(TEXT("audit target independent"), Actor && Copy && Actor != Copy && Actor->GetWorld() != Copy->GetWorld())) return false;
    const bool bCollision = Actor->GetActorEnableCollision();
    Copy->SetActorEnableCollision(!bCollision);
    TestEqual(TEXT("audit cannot change source collision"), Actor->GetActorEnableCollision(), bCollision);
    return true;
}
#endif

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPreserveReadOnlyMaterial, "EngineWire.Preservation.ReadOnlyMaterial", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpPreserveReadOnlyMaterial::RunTest(const FString&)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    FMcpPathGateFixture F;
    UMaterial* Material = F.Make<UMaterial>(F.TeamA, TEXT("M_Audit"));
    const FString Path = F.PathOf(Material);
    ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*FPackageName::LongPackageNameToFilename(F.Root), false, true); };
    UPackage* Package = McpCreatePackageOrNull(TEXT("/Temp/McpParts_") + FGuid::NewGuid().ToString(EGuidFormats::Digits));
    UBlueprint* BP = FKismetEditorUtilities::CreateBlueprint(AActor::StaticClass(), Package, TEXT("BP_Parts"), BPTYPE_Normal,
        UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
    if (!TestTrue(TEXT("actor blueprint"), BP && BP->SimpleConstructionScript)) return false;
    ON_SCOPE_EXIT { McpLetGoBlueprint(BP); Package->SetDirtyFlag(false); Package->MarkAsGarbage(); };
    USCS_Node* Node = BP->SimpleConstructionScript->CreateNode(UInstancedStaticMeshComponent::StaticClass(), TEXT("Copies"));
    BP->SimpleConstructionScript->AddNode(Node);
    auto* Part = CastChecked<UInstancedStaticMeshComponent>(Node->ComponentTemplate);
    Part->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
    Part->SetMaterial(0, Material);
#if MCP_HAS_MATERIAL_INSTANCE_USAGE_FLAGS
    Material->SetUsageByFlag(MATUSAGE_InstancedStaticMeshes, true);
#else
    Material->bUsedWithInstancedStaticMeshes = true;
#endif
    McpSafeCompileBlueprint(BP);
    Material->GetOutermost()->SetDirtyFlag(true);
    TestTrue(TEXT("usage is pending"), !McpSystemControlHandlers::McpMissingMaterialUsage(BP).IsEmpty());
    const auto Audit = McpPartPlacement::AuditBlueprintParts(BP, {});
    TestTrue(TEXT("preview ran"), Audit.Error.IsEmpty());
    TestTrue(TEXT("the material remains unsaved"), Material->GetOutermost()->IsDirty() && !FPackageName::DoesPackageExist(Path));
    return true;
}
#endif

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPreserveFailedOutputSave, "EngineWire.Preservation.FailedOutputSave", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpPreserveFailedOutputSave::RunTest(const FString&)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    const FString Path = TEXT("/Temp/McpSwap_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
    UPackage* Package = McpCreatePackageOrNull(Path);
    if (!TestNotNull(TEXT("private package"), Package)) return false;
    UPhysicalMaterial* Old = NewObject<UPhysicalMaterial>(Package, *FPackageName::GetShortName(Path), RF_Public | RF_Standalone);
    ON_SCOPE_EXIT {
        if (Old->IsAsset()) FAssetRegistryModule::AssetDeleted(Old);
        Old->ClearFlags(RF_Public | RF_Standalone);
        Package->SetDirtyFlag(false); Package->MarkAsGarbage();
    };
    FAssetRegistryModule::AssetCreated(Old);
    Old->Friction = 0.75f;
    Package->SetDirtyFlag(false);
    const FString ObjectPath = Old->GetPathName();
    UPhysicalMaterial* Incoming = NewObject<UPhysicalMaterial>();
    bool bReplaced = false;
    FString Why, Code;
    TestFalse(TEXT("the save sink refuses a temporary package"), McpMoveStagedToOutput(Incoming, Path, UPhysicalMaterial::StaticClass(), nullptr, bReplaced, Why, Code));
    TestEqual(TEXT("failure reached the save sink"), Code, FString(TEXT("SAVE_FAILED")));
    TestTrue(TEXT("old asset, name and values remain"), !bReplaced && FindObject<UPhysicalMaterial>(nullptr, *ObjectPath) == Old && Old->Friction == 0.75f);
    TestTrue(TEXT("incoming object is not published"), Incoming->GetOutermost() == GetTransientPackage());
    return true;
}
#endif

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Core/Compatibility/McpPackageCompat.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPreserveDiskOutput, "EngineWire.Preservation.DiskOutput", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpPreserveDiskOutput::RunTest(const FString&)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    FMcpPathGateFixture F;
    UPhysicalMaterial* Material = F.Make<UPhysicalMaterial>(F.TeamA, TEXT("PM_Saved"));
    UPackage* Package = Material->GetOutermost();
    const FString Path = Package->GetName();
    ON_SCOPE_EXIT {
        ResetLoaders(Package);
        IFileManager::Get().DeleteDirectory(*FPackageName::LongPackageNameToFilename(F.Root), false, true);
    };
    Material->Friction = 0.75f;
    if (!TestTrue(TEXT("saved original"), McpSafeOperations::McpSafeAssetSave(Material))) return false;
    FMcpOutputFileBefore Before;
    FString Why;
    if (!TestTrue(TEXT("have original bytes"), Before.Keep(Path, true, Why) && Before.Was.bValid)) return false;
    Material->Friction = 0.125f;
    if (!TestTrue(TEXT("a later package save"), McpSafeOperations::McpSafeAssetSave(Material))) return false;
    TArray<uint8> Now;
    if (!TestTrue(TEXT("changed bytes"), FFileHelper::LoadFileToArray(Now, *Before.File) && Now != Before.Bytes)) return false;
    if (!TestTrue(TEXT("saved package matches its file"), McpPackageFileIsLastSave(Now, *Package))) return false;
    TestTrue(TEXT("restore verified own save"), Before.Restore(*Package, Why));
    TArray<uint8> ReadBack;
    TestTrue(TEXT("compare every byte"), FFileHelper::LoadFileToArray(ReadBack, *Before.File) && ReadBack == Before.Bytes);
    return true;
}
#endif
