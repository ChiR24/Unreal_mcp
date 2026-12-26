// Copyright (c) 2025 EngineWire Contributors
//
// process_asset process=unload and reload. The editor keeps what it has loaded until it closes: a loop over hundreds of meshes,
// read or exported, grew it past what the machine has, and only a restart gave the memory back, or read a file again.

#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Domains/AssetWorkflow/Operations/McpAssetBulkSelection.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetReferencers.h"
#include "Foundation/Diagnostics/McpLowMemory.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsUnload.h"
#include "Safety/McpSafeOperationsAssetClassification.h"

#include "AssetCompilingManager.h"
#include "Editor.h"
#include "Editor/Transactor.h"
#include "PackageTools.h"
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

// What the editor has given back since it held Held, in whole megabytes. The allocator keeps what was freed for a while, and that
// read as nothing given back.
double GivenBack(uint64 Held)
{
    FMemory::Trim();
    const uint64 Now = McpLowMemory::EditorHolds();
    return Now < Held ? FMath::RoundToDouble(static_cast<double>(Held - Now) / (1024.0 * 1024.0)) : 0.0;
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
    const double Freed = GivenBack(Held);
    const TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetArrayField(TEXT("unloaded"), McpHandlerUtils::ToJsonStringArray(Gone));
    Result->SetArrayField(TEXT("kept"), Kept);
    Result->SetNumberField(TEXT("freedMegabytes"), Freed);
    McpHandlerUtils::MarkNoAssetsChanged(Result);
    Bridge->SendAutomationResponse(Socket, RequestId, true, Loaded.Num() == 0 ? FString(TEXT("None of these assets is loaded.")) :
        FString::Printf(TEXT("Unloaded %d of %d loaded asset(s), %.0f MB given back."), Gone.Num(), Loaded.Num(), Freed), Result);
    return true;
}

// The Content Browser's Reload. A script stopped after an import over a mesh leaves the mesh half undone in the editor and whole in
// its file. Here what the file holds takes its place, for whatever uses it too. And of a mesh imported in this session the editor
// keeps the source it saved, 200 to 400 bytes a triangle, until the mesh is read again: that goes, for one the level uses as well.
bool HandleReload(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    TArray<FString> Paths;
    if (!McpCollectBulkAssetPaths(*Bridge, RequestId, Socket, Payload, Paths))
    {
        return true;
    }
    if (McpHandlerUtils::IsPlaySessionRunning())
    {
        Bridge->SendAutomationError(Socket, RequestId, TEXT("The running game uses what is loaded: end Play first. Nothing was reloaded."), TEXT("PIE_ACTIVE"));
        return true;
    }
    TArray<UPackage*> Packages;
    TArray<FString> Names, Unsaved;
    TArray<TSharedPtr<FJsonValue>> Kept;
    for (const FString& Path : Paths)
    {
        const FString Name = FPackageName::ObjectPathToPackageName(SanitizeProjectRelativePath(Path));
        UObject* const Asset = Name.IsEmpty() || Names.Contains(Name) ? nullptr : LoadedAsset(Name);
        if (!Asset)
        {
            continue; // not loaded: its file is what is read next
        }
        const TCHAR* const Why = Asset->GetPackage()->ContainsMap() ? TEXT("it is a level: manage_level load opens one again")
            : McpSafeOperations::IsEngineContentPackage(Name) ? TEXT("it is engine content")
            : !FPackageName::DoesPackageExist(Name) ? TEXT("it was never saved") : nullptr;
        if (Why)
        {
            const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
            Row->SetStringField(TEXT("assetPath"), Name);
            Row->SetStringField(TEXT("reason"), Why);
            Kept.Add(MakeShared<FJsonValueObject>(Row));
            continue;
        }
        Names.Add(Name);
        Packages.Add(Asset->GetPackage());
        if (Asset->GetPackage()->IsDirty())
        {
            Unsaved.Add(Name);
        }
    }
    const TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetArrayField(TEXT("kept"), Kept);
    if (Unsaved.Num() > 0 && !GetJsonBoolField(Payload, TEXT("discardUnsaved"), false))
    {
        Result->SetArrayField(TEXT("unsavedPackages"), McpHandlerUtils::ToJsonStringArray(Unsaved));
        Bridge->SendAutomationResponse(Socket, RequestId, false, TEXT("Nothing was reloaded: the assets in unsavedPackages have unsaved changes, which discardUnsaved true drops."),
                                       Result, TEXT("DIRTY_PACKAGES"));
        return true;
    }
    const uint64 Held = McpLowMemory::EditorHolds();
    FText Error;
    const bool bRead = Packages.Num() == 0 || UPackageTools::ReloadPackages(Packages, Error, EReloadPackagesInteractionMode::AssumePositive);
    TArray<UObject*> Now; // while a mesh loads what it draws, it holds more than it will
    for (const FString& Name : Names)
    {
        if (UObject* const Asset = LoadedAsset(Name)) Now.Add(Asset);
    }
    MCP_FINISH_COMPILATION_FOR_OBJECTS(FAssetCompilingManager::Get(), Now);
    const double Freed = GivenBack(Held);
    Result->SetArrayField(TEXT("reloaded"), McpHandlerUtils::ToJsonStringArray(bRead ? Names : TArray<FString>()));
    Result->SetNumberField(TEXT("freedMegabytes"), Freed);
    Bridge->SendAutomationResponse(Socket, RequestId, bRead, !bRead ? TEXT("The editor could not read them again: ") + Error.ToString()
        : Names.Num() == 0 ? FString(TEXT("None of these assets is loaded: their files are what is read next."))
        : FString::Printf(TEXT("Read %d asset(s) again from their files, %.0f MB given back. The engine cleared the undo history with it."), Names.Num(), Freed),
        Result, bRead ? FString() : FString(TEXT("RELOAD_FAILED")));
    return true;
}
} // namespace McpAssetUnload
