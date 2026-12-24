#include "Domains/LevelStructure/McpLevelStructureActions.h"
#include "Domains/LevelStructure/McpLevelStructureEditorWorld.h"
#include "Domains/MaterialAuthoring/Properties/McpMatUsage.h"

#include "Engine/Blueprint.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "LevelInstance/LevelInstanceActor.h"
#include "LevelInstance/LevelInstanceSubsystem.h"
#include "EngineWireSubsystem.h"
#include "Misc/PackageName.h"
#include "Safety/McpSafeOperations.h"

#if MCP_HAS_PACKED_LEVEL_ACTOR_BUILDER && __has_include("PackedLevelActor/PackedLevelActorBuilder.h")
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "Foundation/BridgeHelpers/Blueprints/McpNewBlueprint.h"
#include "PackedLevelActor/PackedLevelActor.h"
#include "PackedLevelActor/PackedLevelActorBuilder.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#define MCP_HAS_PACKED_LEVEL_BUILDER 1
#else
#define MCP_HAS_PACKED_LEVEL_BUILDER 0
#endif

// create_level_instance places an ALevelInstance that really references and loads a world
// asset; create_packed_level_actor runs the editor's "Create Packed Level Blueprint" bake.
namespace McpLevelStructure
{
namespace
{
// The package of levelAssetPath when it names a saved level (a .umap package) other than the open one; replies and
// returns false otherwise. OutWorld is the soft reference the engine APIs take.
bool ResolveInstancedLevel(UEngineWireSubsystem* Subsystem, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket,
                           const TSharedPtr<FJsonObject>& Payload, UWorld* EditorWorld, FString& OutPackage, TSoftObjectPtr<UWorld>& OutWorld)
{
    const FString Requested = GetJsonStringField(Payload, TEXT("levelAssetPath"));
    const FString Sanitized = Requested.IsEmpty() ? FString() : SanitizeProjectRelativePath(Requested);
    OutPackage = Sanitized.IsEmpty() ? FString() : FPackageName::ObjectPathToPackageName(Sanitized);
    // A package that holds another kind of asset (a static mesh, say) exists too, and its world reference loads nothing.
    FString Filename;
    if (OutPackage.IsEmpty() || !FPackageName::DoesPackageExist(OutPackage, &Filename) || !Filename.EndsWith(FPackageName::GetMapPackageExtension()))
    {
        Subsystem->SendAutomationError(Socket, RequestId, FString::Printf(
            TEXT("No level asset at '%s'%s. Pass the /Game path of a saved level (manage_level_structure get_level_structure_info lists them)."),
            *Requested, Filename.IsEmpty() ? TEXT("") : TEXT(" (the package there holds no level)")), TEXT("LEVEL_NOT_FOUND"));
        return false;
    }
    if (EditorWorld && EditorWorld->GetOutermost()->GetName().Equals(OutPackage, ESearchCase::IgnoreCase))
    {
        Subsystem->SendAutomationError(Socket, RequestId, FString::Printf(
            TEXT("'%s' is the level that is open; a level cannot contain an instance of itself. Open another level first."), *OutPackage),
            TEXT("LEVEL_INSTANCE_LOOP"));
        return false;
    }
    OutWorld = TSoftObjectPtr<UWorld>(FSoftObjectPath(McpToObjectPath(OutPackage)));
    return true;
}

// A saved level saves by default; an unsaved /Temp/ level cannot, so it defaults to not saving.
bool SavesByDefault(const UWorld* World)
{
    return World && !World->GetOutermost()->GetName().StartsWith(TEXT("/Temp/"));
}

#if MCP_HAS_PACKED_LEVEL_BUILDER
// Instances the packer wrote into the Blueprint's ISM component templates.
int32 CountPackedBlueprintInstances(const UBlueprint* BP, int32& OutIsmComponents)
{
    int32 Instances = 0;
    OutIsmComponents = 0;
    if (BP && BP->SimpleConstructionScript)
    {
        for (const USCS_Node* Node : BP->SimpleConstructionScript->GetAllNodes())
        {
            if (const UInstancedStaticMeshComponent* Ism = Node ? Cast<UInstancedStaticMeshComponent>(Node->ComponentTemplate) : nullptr)
            {
                ++OutIsmComponents;
                Instances += Ism->GetInstanceCount();
            }
        }
    }
    return Instances;
}

// A new Packed Level Blueprint at BPAsset showing WorldAsset, as the builder's CreatePackedLevelActorBlueprint makes it
// (the Blueprint factory over APackedLevelActor, the level set on its defaults) but without that call's Content Browser
// sync: with no Content Browser docked, the sync opens the Content Drawer, whose opening holds Slate's responsive mode
// until a painted frame ends it, and the editor ticks neither its level nor Play meanwhile (for good in an editor that
// never paints). Null with OutError and OutCode when the path is refused or the factory makes nothing.
UBlueprint* NewPackedBlueprint(const TSoftObjectPtr<UBlueprint>& BPAsset, const TSoftObjectPtr<UWorld>& WorldAsset, FString& OutError, FString& OutCode)
{
    UPackage* Package = McpCreatePackageForNewAsset(BPAsset.GetLongPackageName(), OutError, OutCode);
    UBlueprint* BP = Package ? McpNewBlueprint(Package, FName(*BPAsset.GetAssetName()), APackedLevelActor::StaticClass()) : nullptr;
    if (!BP)
    {
        OutError = OutError.IsEmpty() ? FString::Printf(TEXT("The Blueprint factory made no Blueprint at %s."), *BPAsset.GetLongPackageName()) : OutError;
        OutCode = OutCode.IsEmpty() ? FString(TEXT("CREATE_FAILED")) : OutCode;
        return nullptr;
    }
    FAssetRegistryModule::AssetCreated(BP);
    BP->MarkPackageDirty();
    CastChecked<APackedLevelActor>(BP->GeneratedClass->GetDefaultObject())->SetWorldAsset(WorldAsset);
    return BP;
}

// Packs the level into a throwaway Blueprint and counts what it holds, so an existing Blueprint is only rewritten when
// the pack will really fill it (the builder empties and saves the target before it knows). The throwaway lives in the
// transient package, never as an asset: it needs no path the caller may write (a caller allowed only the level and the
// Blueprint repacks too), nothing of it reaches a folder, and it goes when the count is read. Unset, with OutError,
// when the probe could not pack: a failed probe is never taken for a level with nothing to pack.
TOptional<int32> ProbePackedInstanceCount(FPackedLevelActorBuilder& Builder, const TSoftObjectPtr<UWorld>& WorldAsset, FString& OutError)
{
    UPackage* Transient = GetTransientPackage();
    const TStrongObjectPtr<UBlueprint> Probe(McpNewBlueprint(Transient, MakeUniqueObjectName(Transient, UBlueprint::StaticClass(), TEXT("McpPackProbe")),
                                                             APackedLevelActor::StaticClass()));
    if (!Probe || !Probe->GeneratedClass)
    {
        OutError = TEXT("the Blueprint factory made no probe Blueprint");
        return {};
    }
    Probe->ClearFlags(RF_Standalone | RF_Transactional);
    Probe->SetFlags(RF_Transient);
    CastChecked<APackedLevelActor>(Probe->GeneratedClass->GetDefaultObject())->SetWorldAsset(WorldAsset);
    // Counted on the Blueprint the update leaves (read back by its path, as the real call does).
    const TSoftObjectPtr<UBlueprint> ProbeAsset(Probe.Get());
    int32 IsmComponents = 0;
    const bool bPacked = Builder.CreateOrUpdateBlueprint(WorldAsset, ProbeAsset, false, false);
    const TOptional<int32> Instances = bPacked ? TOptional<int32>(CountPackedBlueprintInstances(ProbeAsset.Get(), IsmComponents)) : TOptional<int32>();
    OutError = bPacked ? FString() : FString(TEXT("the engine's packer did not pack the level"));
    McpLetGoBlueprint(Probe.Get());
    return Instances;
}
#endif
}

bool HandleCreateLevelInstance(UEngineWireSubsystem* Subsystem, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    FString Package;
    TSoftObjectPtr<UWorld> WorldAsset;
    if (!World)
    {
        Subsystem->SendAutomationError(Socket, RequestId, TEXT("No editor world available"), TEXT("NO_WORLD"));
        return true;
    }
    if (!ResolveInstancedLevel(Subsystem, RequestId, Socket, Payload, World, Package, WorldAsset))
    {
        return true;
    }
    const FVector Location = ExtractVectorField(Payload, TEXT("location"), FVector::ZeroVector);
    const FRotator Rotation = ExtractRotatorField(Payload, TEXT("rotation"), FRotator::ZeroRotator);
    const FString Label = GetJsonStringField(Payload, TEXT("label"), TEXT("LI_") + FPackageName::GetShortName(Package));

    FActorSpawnParameters SpawnParams;
    SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    // One undo step for the placement, closed before the level is saved.
    TUniquePtr<FMcpScopedEditorTransaction> SpawnStep = McpBeginSpawnTransaction(RequestId);
    ALevelInstance* Instance = World->SpawnActor<ALevelInstance>(ALevelInstance::StaticClass(), Location, Rotation, SpawnParams);
    if (!Instance)
    {
        Subsystem->SendAutomationError(Socket, RequestId, TEXT("The Level Instance actor could not be spawned."), TEXT("ACTOR_SPAWN_FAILED"));
        return true;
    }
    // SetWorldAsset refuses a level that would contain itself somewhere down its instances.
    if (!Instance->SetWorldAsset(WorldAsset))
    {
        World->DestroyActor(Instance);
        if (SpawnStep) SpawnStep->Cancel(); // nothing was placed
        Subsystem->SendAutomationError(Socket, RequestId, FString::Printf(
            TEXT("The engine refused '%s' as the instance's level (it would instance the open level through its own level instances). Nothing was placed."),
            *Package), TEXT("LEVEL_INSTANCE_LOOP"));
        return true;
    }
    Instance->SetActorLabel(Label);
    // LoadLevelInstance only queues the load for a later tick; the block-load finishes it now so the reply
    // reads the real level (5.0 takes ALevelInstance*, 5.1+ the ILevelInstanceInterface it implements).
    if (ULevelInstanceSubsystem* LevelInstances = World->GetSubsystem<ULevelInstanceSubsystem>())
    {
        LevelInstances->BlockLoadLevelInstance(Instance);
    }
    if (!Instance->IsLoaded() || !Instance->GetLoadedLevel())
    {
        World->DestroyActor(Instance);
        if (SpawnStep) SpawnStep->Cancel(); // nothing was placed
        Subsystem->SendAutomationError(Socket, RequestId, FString::Printf(
            TEXT("'%s' did not load as a Level Instance, so nothing was placed. Open the level on its own to check it loads, then retry."),
            *Package), TEXT("LEVEL_INSTANCE_NOT_LOADED"));
        return true;
    }

    const int32 ChildActors = McpHandlerUtils::CountValidActors(Instance->GetLoadedLevel());
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetStringField(TEXT("actorName"), Instance->GetName());
    Result->SetStringField(TEXT("actorLabel"), Instance->GetActorLabel());
    Result->SetStringField(TEXT("worldAsset"), Instance->GetWorldAsset().ToString());
    Result->SetBoolField(TEXT("loaded"), Instance->IsLoaded());
    Result->SetNumberField(TEXT("childActorCount"), ChildActors);
    McpHandlerUtils::AddVerification(Result, Instance);
    SpawnStep.Reset();
    LevelStructureHelpers::SendLevelEditResult(Subsystem, RequestId, Socket, Payload, Instance->GetLevel(), FString::Printf(
        TEXT("Placed Level Instance '%s' of %s (%s, %d actors)"), *Label, *Package,
        Instance->IsLoaded() ? TEXT("loaded") : TEXT("not loaded"), ChildActors), Result, SavesByDefault(World));
    return true;
}

bool HandleCreatePackedLevelActor(UEngineWireSubsystem* Subsystem, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
#if MCP_HAS_PACKED_LEVEL_BUILDER
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    FString Package;
    TSoftObjectPtr<UWorld> WorldAsset;
    if (!World || !ResolveInstancedLevel(Subsystem, RequestId, Socket, Payload, World, Package, WorldAsset))
    {
        if (!World)
        {
            Subsystem->SendAutomationError(Socket, RequestId, TEXT("No editor world available"), TEXT("NO_WORLD"));
        }
        return true;
    }
    const FString RequestedBP = GetJsonStringField(Payload, TEXT("blueprintPath"),
        FPackageName::GetLongPackagePath(Package) / (FPackedLevelActorBuilder::GetPackedBPPrefix() + FPackageName::GetShortName(Package)));
    FString BPPackage = SanitizeProjectRelativePath(RequestedBP);
    BPPackage = BPPackage.IsEmpty() ? FString() : FPackageName::ObjectPathToPackageName(BPPackage);
    if (BPPackage.IsEmpty() || !FPackageName::IsValidLongPackageName(BPPackage))
    {
        Subsystem->SendAutomationError(Socket, RequestId, FString::Printf(
            TEXT("blueprintPath '%s' is not a valid asset path; pass a /Game path such as /Game/Maps/BPP_Room."), *RequestedBP), TEXT("INVALID_ASSET_PATH"));
        return true;
    }
    const FString BPObjectPath = McpToObjectPath(BPPackage);
    TSoftObjectPtr<UBlueprint> BPAsset{FSoftObjectPath(BPObjectPath)};
    // An unsaved Blueprint counts too: creating over it would open the editor's modal overwrite dialog.
    const bool bExisted = StaticFindObject(UObject::StaticClass(), nullptr, *BPObjectPath) != nullptr || FPackageName::DoesPackageExist(BPPackage);
    UBlueprint* BP = bExisted ? BPAsset.LoadSynchronous() : nullptr;
    if (bExisted && (!BP || !BP->GeneratedClass || !BP->GeneratedClass->IsChildOf(APackedLevelActor::StaticClass())))
    {
        Subsystem->SendAutomationError(Socket, RequestId, FString::Printf(
            TEXT("'%s' exists and is not a Packed Level Blueprint; pass another blueprintPath."), *BPPackage), TEXT("ASSET_EXISTS"));
        return true;
    }
    const TSharedPtr<FPackedLevelActorBuilder> Builder = FPackedLevelActorBuilder::CreateDefaultBuilder();
    FString ProbeError;
    const TOptional<int32> Probed = bExisted ? ProbePackedInstanceCount(*Builder, WorldAsset, ProbeError) : TOptional<int32>();
    if (bExisted && Probed.Get(0) == 0)
    {
        Subsystem->SendAutomationError(Socket, RequestId, Probed.IsSet()
            ? FString::Printf(TEXT("%s has nothing to pack (no static meshes would reach the Blueprint), so the existing Blueprint '%s' was left unchanged."), *Package, *BPPackage)
            : FString::Printf(TEXT("%s could not be packed to count what it holds (%s), so the existing Blueprint '%s' was left unchanged."), *Package, *ProbeError, *BPPackage),
            Probed.IsSet() ? TEXT("NOTHING_TO_PACK") : TEXT("PACK_FAILED"));
        return true;
    }
    // Created here so the builder never opens its save-as dialog for a missing Blueprint.
    FString CreateError, CreateCode;
    if (!BP && !NewPackedBlueprint(BPAsset, WorldAsset, CreateError, CreateCode))
    {
        Subsystem->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("Could not create the Blueprint '%s': %s"), *BPPackage, *CreateError), CreateCode);
        return true;
    }
    const bool bSave = GetJsonBoolField(Payload, TEXT("save"), true);
    const bool bPacked = Builder->CreateOrUpdateBlueprint(WorldAsset, BPAsset, bSave, false);
    BP = BPAsset.LoadSynchronous();
    int32 IsmComponents = 0;
    const int32 Instances = CountPackedBlueprintInstances(BP, IsmComponents);
    if (!bPacked || Instances == 0)
    {
        const bool bRemoved = !bExisted && McpSafeOperations::McpDeleteAssetAndFile(BPObjectPath);
        Subsystem->SendAutomationError(Socket, RequestId, FString::Printf(
            TEXT("%s %s%s."), *Package, bPacked ? TEXT("had nothing to pack (no static meshes reached the Blueprint)") : TEXT("could not be packed by the engine's packer"),
            bExisted ? TEXT("; the existing Blueprint now holds no instances") : (bRemoved ? TEXT("; the new Blueprint was removed") : TEXT("; the new Blueprint could not be removed"))),
            bPacked ? TEXT("NOTHING_TO_PACK") : TEXT("PACK_FAILED"));
        return true;
    }
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetStringField(TEXT("blueprintPath"), BPObjectPath);
    Result->SetBoolField(TEXT("blueprintCreated"), !bExisted);
    Result->SetNumberField(TEXT("ismComponentCount"), IsmComponents);
    Result->SetNumberField(TEXT("instanceCount"), Instances);
    // The level's meshes now draw as instances: their materials need the instanced mesh usage, saved
    // (materialUsageSet / materialUsageMissing).
    McpMaterialUsage::EnsureForBlueprintInstances(BP, true, *Result);
    Result->SetBoolField(TEXT("blueprintSaved"), bSave && !BP->GetOutermost()->IsDirty());
    const FString Message = FString::Printf(TEXT("Packed %s into %s (%d ISM components, %d instances)"), *Package, *BPObjectPath, IsmComponents, Instances);
    if (!GetJsonBoolField(Payload, TEXT("spawn"), true))
    {
        Subsystem->SendAutomationResponse(Socket, RequestId, true, Message, Result);
        return true;
    }
    FActorSpawnParameters SpawnParams;
    SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    TUniquePtr<FMcpScopedEditorTransaction> SpawnStep = McpBeginSpawnTransaction(RequestId);
    AActor* Spawned = World->SpawnActor<AActor>(BP->GeneratedClass, ExtractVectorField(Payload, TEXT("location"), FVector::ZeroVector), FRotator::ZeroRotator, SpawnParams);
    if (!Spawned)
    {
        if (SpawnStep) SpawnStep->Cancel(); // nothing was placed
        Subsystem->SendAutomationResponse(Socket, RequestId, false, Message + TEXT(", but the actor could not be placed."), Result, TEXT("ACTOR_SPAWN_FAILED"));
        return true;
    }
    Spawned->SetActorLabel(FPackageName::GetShortName(BPPackage));
    Result->SetStringField(TEXT("actorName"), Spawned->GetName());
    McpHandlerUtils::AddVerification(Result, Spawned);
    SpawnStep.Reset();
    LevelStructureHelpers::SendLevelEditResult(Subsystem, RequestId, Socket, Payload, Spawned->GetLevel(), Message + TEXT(" and placed it"), Result,
                                               SavesByDefault(World));
#else
    Subsystem->SendAutomationError(Socket, RequestId,
        TEXT("Packed Level Blueprints can be built from code on Unreal Engine 5.3 or later; on this version use the editor's Create Packed Level Blueprint command, or create_level_structure kind level_instance."),
        TEXT("ENGINE_VERSION_UNSUPPORTED"));
#endif
    return true;
}
}
