#include "Domains/AssetWorkflow/Structs/McpAssetStructsShared.h"

// What a struct edit reaches beyond the struct, judged before the edit for a caller held to paths (McpAssetStructsShared.h).
#include "Core/Security/McpReplyJudge.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/DataTable.h"
#include "Foundation/BridgeHelpers/Blueprints/McpPropCdoComponents.h"
#include "Foundation/McpCapabilityAuthorization.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "UObject/FieldIterator.h"
#include "UObject/UObjectIterator.h"

const TCHAR* const StructUsersOutsideRefusal = TEXT("An asset that uses this struct lies outside the paths this caller may "
    "use, and this change to the struct would change that asset too; nothing was changed.");

namespace
{
// A struct the engine's compile takes for content: not a scratch copy it made of another (UDSS_Duplicate), nor one in
// the transient package.
bool McpStructReachCounts(const UUserDefinedStruct* Struct)
{
    return IsValid(Struct) && Struct->GetOutermost() != GetTransientPackage() &&
        Struct->Status.GetValue() != EUserDefinedStructureStatus::UDSS_Duplicate;
}

// The structs whose layout an edit of S changes (S, and every loaded struct that holds one of them by value, however
// deep) and the loaded assets holding one of them: the Blueprints with a variable, parameter or local of that type and
// those structs. Found as the engine's struct compile finds them, by each FStructProperty's owner.
void McpGatherLoadedStructHolders(UUserDefinedStruct* S, TSet<const UUserDefinedStruct*>& OutStructs, TArray<UObject*>& OutUsers)
{
    TMultiMap<const UUserDefinedStruct*, UObject*> Holders;
    for (TAllFieldsIterator<FStructProperty> It(RF_NoFlags); It; ++It)
    {
        const FStructProperty* Property = *It;
        const UUserDefinedStruct* Held = Property ? Cast<UUserDefinedStruct>(Property->Struct) : nullptr;
        if (!Held)
        {
            continue;
        }
        UObject* Holder = nullptr;
        if (const UBlueprintGeneratedClass* Class = Cast<UBlueprintGeneratedClass>(Property->GetOwnerClass()))
        {
            Holder = UBlueprint::GetBlueprintFromClass(Class);
        }
        else if (UUserDefinedStruct* Owner = Cast<UUserDefinedStruct>(Property->GetOwnerStruct()))
        {
            Holder = McpStructReachCounts(Owner) ? Owner : nullptr;
        }
        if (IsValid(Holder))
        {
            Holders.AddUnique(Held, Holder);
        }
    }
    OutStructs.Add(S);
    TArray<const UUserDefinedStruct*> Queue = {S};
    while (Queue.Num() > 0)
    {
        TArray<UObject*> Found;
        Holders.MultiFind(Queue.Pop(), Found);
        for (UObject* Holder : Found)
        {
            OutUsers.AddUnique(Holder);
            bool bKnown = true;
            if (const UUserDefinedStruct* Nested = Cast<UUserDefinedStruct>(Holder))
            {
                OutStructs.Add(Nested, &bKnown);
                if (!bKnown)
                {
                    Queue.Add(Nested);
                }
            }
        }
    }
}

// Whether Blueprint's graphs use one of Structs (a make, break or member node, a pin of that type) as the engine's struct
// compile reads them: its cached dependencies, or when those are stale the same gathered here and not stored, so the
// Blueprint is only read. A macro library it uses counts with its graphs.
bool McpBlueprintGraphsUseStructs(const UBlueprint& Blueprint, const TSet<const UUserDefinedStruct*>& Structs, const int32 Depth)
{
    TSet<TWeakObjectPtr<UBlueprint>> GatheredBlueprints;
    TSet<TWeakObjectPtr<UStruct>> GatheredStructs;
    const bool bCached = Blueprint.bCachedDependenciesUpToDate;
    if (!bCached)
    {
        FBlueprintEditorUtils::GatherDependencies(&Blueprint, GatheredBlueprints, GatheredStructs);
    }
    for (const TWeakObjectPtr<UStruct>& Used : bCached ? Blueprint.CachedUDSDependencies : GatheredStructs)
    {
        if (Structs.Contains(Cast<UUserDefinedStruct>(Used.Get())))
        {
            return true;
        }
    }
    for (const TWeakObjectPtr<UBlueprint>& Used : bCached ? Blueprint.CachedDependencies : GatheredBlueprints)
    {
        const UBlueprint* Macros = Used.Get();
        if (Depth < 4 && Macros && Macros->BlueprintType == BPTYPE_MacroLibrary && McpBlueprintGraphsUseStructs(*Macros, Structs, Depth + 1))
        {
            return true;
        }
    }
    return false;
}

// Whether a package on disk outside the caller's paths uses one of Packages' structs, directly or through another struct
// on disk: the registry's hard referencers (a variable, pin or member of that type, a table's row struct). The refresh
// that ends every struct edit loads and rebuilds those referencers, and one left unloaded takes the new layout when it
// next loads. An actor kept in a file of its own beside a level counts as that level's map.
bool McpStructUsedOutsideOnDisk(TArray<FName> Packages)
{
    IAssetRegistry& Registry = FAssetRegistryModule::GetRegistry();
    TSet<FName> Seen;
    Seen.Append(Packages);
    while (Packages.Num() > 0)
    {
        TArray<FAssetIdentifier> Referencers;
        Registry.GetReferencers(FAssetIdentifier(Packages.Pop()), Referencers, UE::AssetRegistry::EDependencyCategory::Package,
            UE::AssetRegistry::FDependencyQuery(UE::AssetRegistry::EDependencyQuery::Hard));
        for (const FAssetIdentifier& Referencer : Referencers)
        {
            bool bSeen = false;
            Seen.Add(Referencer.PackageName, &bSeen);
            if (bSeen || Referencer.PackageName.IsNone())
            {
                continue;
            }
            if (!McpCapabilityPrincipal::ActiveRequestPermitsPath(McpReplyJudge::AnswersTo(Referencer.PackageName.ToString())))
            {
                return true;
            }
            TArray<FAssetData> Assets;
            Registry.GetAssetsByPackageName(Referencer.PackageName, Assets);
            if (Assets.ContainsByPredicate([](const FAssetData& Asset) { return MCP_ASSET_DATA_CLASS_NAME(Asset) == TEXT("UserDefinedStruct"); }))
            {
                Packages.Add(Referencer.PackageName);
            }
        }
    }
    return false;
}
} // namespace

bool StructEditReachesOutsideCaller(UUserDefinedStruct* S)
{
    if (!S || !McpCapabilityPrincipal::ActiveRequestIsPathRestricted())
    {
        return false;
    }
    TSet<const UUserDefinedStruct*> Structs;
    TArray<UObject*> Users = {S};
    McpGatherLoadedStructHolders(S, Structs, Users);
    // Only a Blueprint that lies outside is read for its graphs: one inside never holds the edit back.
    for (TObjectIterator<UBlueprint> It; It; ++It)
    {
        UBlueprint* Blueprint = *It;
        if (IsValid(Blueprint) && !Users.Contains(Blueprint) && McpPropertyCdoComponents::ReachesOutsideCaller({Blueprint}) &&
            McpBlueprintGraphsUseStructs(*Blueprint, Structs, 0))
        {
            Users.Add(Blueprint);
        }
    }
    for (TObjectIterator<UDataTable> It; It; ++It)
    {
        UDataTable* Table = *It;
        if (IsValid(Table) && Structs.Contains(Cast<UUserDefinedStruct>(Table->GetRowStruct())))
        {
            Users.Add(Table);
        }
    }
    // A user in scratch or in Play is no one's content, as the write barrier counts it.
    if (McpPropertyCdoComponents::ReachesOutsideCaller(Users))
    {
        return true;
    }
    TArray<FName> Packages;
    for (const UUserDefinedStruct* Struct : Structs)
    {
        Packages.AddUnique(Struct->GetOutermost()->GetFName());
    }
    return McpStructUsedOutsideOnDisk(MoveTemp(Packages));
}

bool RefuseStructEditReachingOutside(UEngineWireSubsystem& Bridge, const FString& RequestId,
    TSharedPtr<FMcpBridgeWebSocket> Socket, UUserDefinedStruct* S)
{
    if (!StructEditReachesOutsideCaller(S))
    {
        return false;
    }
    Bridge.SendAutomationError(Socket, RequestId, StructUsersOutsideRefusal, McpAuthorizationCodes::PathNotPermitted);
    return true;
}

UUserDefinedStruct* LoadStructForEditOrReply(UEngineWireSubsystem& Bridge, const FString& RequestId,
    TSharedPtr<FMcpBridgeWebSocket> Socket, const FString& StructPath)
{
    UUserDefinedStruct* S = LoadStructOrReply(Bridge, RequestId, Socket, StructPath);
    return S && !RefuseStructEditReachingOutside(Bridge, RequestId, Socket, S) ? S : nullptr;
}
