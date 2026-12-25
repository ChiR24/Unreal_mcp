// Copyright (c) 2025 EngineWire Contributors
//
// process_asset process=unload. The editor keeps what it has loaded until it closes: a loop over hundreds of meshes, read or
// exported, grew it past what the machine has, and only a restart gave the memory back.

#include "Domains/AssetWorkflow/Operations/McpAssetBulkSelection.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetReferencers.h"
#include "Foundation/Diagnostics/McpLowMemory.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsUnload.h"
#include "Safety/McpSafeOperationsAssetClassification.h"

#include "Editor.h"
#include "Editor/Transactor.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "UObject/UObjectHash.h"

namespace McpAssetUnload
{
namespace
{
UObject* LoadedAsset(const FString& Package)
{
    UPackage* const Found = FindPackage(nullptr, *Package);
    return Found ? FindObject<UObject>(Found, *FPackageName::GetShortName(Package)) : nullptr;
}

// Why Asset is kept without asking who uses it; empty when it may go.
FString WhyKept(UObject& Asset)
{
    UPackage* const Package = Asset.GetPackage();
    bool bClass = false;
    ForEachObjectWithPackage(Package, [&bClass](UObject* Object) { bClass |= Object->IsA<UClass>(); return !bClass; });
    UAssetEditorSubsystem* const Editors = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();
    return Package->IsDirty() ? TEXT("it has unsaved changes")
        : McpSafeOperations::IsEngineContentPackage(Package->GetName()) ? TEXT("it is engine content")
        : Package->ContainsMap() ? TEXT("it is a level")
        : bClass ? TEXT("it holds a class, which other assets and actors are made of")
        : Editors && Editors->FindEditorsForAsset(&Asset).Num() > 0 ? TEXT("it is open in its editor")
        : TEXT("");
}

// Who still holds Asset: the first content that uses it, else the undo history, else the editor itself.
FString WhoHolds(UObject& Asset)
{
    TArray<FString> Users;
    bool bUndo = false;
    for (const UObject* User : FReferencerFinder::GetAllReferencers(TArray<UObject*>{&Asset}, nullptr))
    {
        const UPackage* const Package = McpReferencerPackage(User);
        bUndo |= User->IsA<UTransactor>();
        if (Package && Package != Asset.GetPackage() && Package != GetTransientPackage() && !Package->HasAnyFlags(RF_Transient))
        {
            Users.AddUnique(Package->GetName());
        }
    }
    McpTellUsers(Users);
    return Users.Num() > 0 ? TEXT("it is used by ") + Users[0] : FString(bUndo ? TEXT("a step of the undo history changed it") : TEXT("the editor uses it"));
}
} // namespace

bool HandleUnload(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    TArray<FString> Paths;
    if (!McpCollectBulkAssetPaths(*Bridge, RequestId, Socket, Payload, Paths))
    {
        return true;
    }
    const uint64 Held = McpLowMemory::EditorHolds();
    TMap<FString, FString> Loaded; // by package, why it is kept; empty for one that may go
    TArray<UPackage*> Idle;
    for (const FString& Path : Paths)
    {
        const FString Package = FPackageName::ObjectPathToPackageName(SanitizeProjectRelativePath(Path));
        if (UObject* const Asset = Package.IsEmpty() || Loaded.Contains(Package) ? nullptr : LoadedAsset(Package))
        {
            const FString Why = WhyKept(*Asset);
            Loaded.Add(Package, Why);
            if (Why.IsEmpty())
            {
                Idle.Add(Asset->GetPackage());
            }
        }
    }
    McpHandlerUtils::UnloadUnused(Idle);
    Loaded.KeySort(TLess<FString>());
    const double NamedUntil = FPlatformTime::Seconds() + 2.0; // each search for who uses one reads every object there is
    TArray<FString> Gone;
    TArray<TSharedPtr<FJsonValue>> Kept;
    for (const TPair<FString, FString>& Each : Loaded)
    {
        UObject* const Still = LoadedAsset(Each.Key);
        if (!Still)
        {
            Gone.Add(Each.Key);
            continue;
        }
        const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("assetPath"), Each.Key);
        Row->SetStringField(TEXT("reason"), !Each.Value.IsEmpty() ? Each.Value : FPlatformTime::Seconds() < NamedUntil ? WhoHolds(*Still)
            : FString(TEXT("something uses it (inspect_asset lookup dependencies, referencers true, names what)")));
        Kept.Add(MakeShared<FJsonValueObject>(Row));
    }
    const uint64 Now = McpLowMemory::EditorHolds();
    const double Freed = Now < Held ? static_cast<double>(Held - Now) / (1024.0 * 1024.0) : 0.0;
    const TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetArrayField(TEXT("unloaded"), McpHandlerUtils::ToJsonStringArray(Gone));
    Result->SetArrayField(TEXT("kept"), Kept);
    Result->SetNumberField(TEXT("freedMegabytes"), FMath::RoundToDouble(Freed));
    McpHandlerUtils::MarkNoAssetsChanged(Result);
    Bridge->SendAutomationResponse(Socket, RequestId, true, Loaded.Num() == 0 ? FString(TEXT("None of these assets is loaded.")) :
        FString::Printf(TEXT("Unloaded %d of %d loaded asset(s), %.0f MB given back."), Gone.Num(), Loaded.Num(), Freed), Result);
    return true;
}
} // namespace McpAssetUnload
