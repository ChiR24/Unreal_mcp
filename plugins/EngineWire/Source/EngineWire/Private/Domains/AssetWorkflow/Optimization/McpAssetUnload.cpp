// Copyright (c) 2025 EngineWire Contributors
//
// process_asset process=unload and reload. The editor keeps what it has loaded until it closes: a loop over hundreds of meshes,
// read or exported, grew it past what the machine has, and only a restart gave the memory back, or read a file again.

#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Core/Requests/McpInflightLedger.h"
#include "Domains/AssetWorkflow/Operations/McpAssetBulkSelection.h"
#include "Domains/ControlEditor/McpEditorSupport.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetReferencers.h"
#include "Foundation/Diagnostics/McpLowMemory.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsUnload.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Safety/McpSafeOperationsAssetClassification.h"
#include "Safety/McpSafeOperationsMapLoad.h"

#include "Algo/Transform.h"
#include "AssetCompilingManager.h"
#include "Editor.h"
#include "Editor/Transactor.h"
#include "FileHelpers.h"
#include "LevelEditorViewport.h"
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

// Other assets and actors are made of a class.
bool HoldsClass(const UPackage& Package)
{
    bool bClass = false;
    ForEachObjectWithPackage(&Package, [&bClass](UObject* Object) { bClass |= Object->IsA<UClass>(); return !bClass; });
    return bClass;
}

// Why Asset is kept without asking who uses it; empty when it may go.
FString WhyKept(UObject& Asset)
{
    UPackage* const Package = Asset.GetPackage();
    UAssetEditorSubsystem* const Editors = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();
    return Package->IsDirty() ? TEXT("it has unsaved changes")
        : McpSafeOperations::IsEngineContentPackage(Package->GetName()) ? TEXT("it is engine content")
        : Package->ContainsMap() ? TEXT("it is a level")
        : HoldsClass(*Package) ? TEXT("it holds a class, which other assets and actors are made of")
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

// The open level, closed for a while. It comes back from its file and with no asset open in an editor, so it is closed only where
// nothing is lost by that: not while another call's work goes on in it (a path-traced shot, a sample run), and not for a caller
// held to paths, who does not answer for it.
struct FClosedLevel
{
    FString Name; // empty: it was left open
    TMap<FLevelEditorViewportClient*, TTuple<FVector, FRotator, float>> Views;
    bool bGameView = false;

    static bool MayClose(const FString& RequestId)
    {
        const UWorld* const World = McpHandlerUtils::GetEditorWorld();
        TArray<UPackage*> Unsaved;
        FEditorFileUtils::GetDirtyWorldPackages(Unsaved);
        return World && Unsaved.Num() == 0 && FPackageName::DoesPackageExist(World->GetPackage()->GetName()) &&
            GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->GetAllEditedAssets().Num() == 0 && !FMcpInflightLedger::Get().AnotherWaits(RequestId) &&
            !McpCapabilityPrincipal::ActiveRequestIsPathRestricted();
    }

    void Close()
    {
        for (FLevelEditorViewportClient* const Client : McpHandlerUtils::GetLevelViewportClients())
        {
            Views.Add(Client, MakeTuple(Client->GetViewLocation(), Client->GetViewRotation(), float(Client->GetOrthoZoom())));
        }
        const FEditorViewportClient* const Active = GetActiveEditorViewportClientForMcp();
        bGameView = Active && Active->IsInGameView();
        const FString Open = McpHandlerUtils::GetEditorWorld()->GetPackage()->GetName();
        Name = UEditorLoadingAndSavingUtils::NewBlankMap(false) ? Open : FString();
    }

    bool Reopen() const
    {
        const bool bOpen = McpSafeOperations::McpSafeLoadMap(Name);
        for (FLevelEditorViewportClient* const Client : McpHandlerUtils::GetLevelViewportClients())
        {
            if (const TTuple<FVector, FRotator, float>* const View = Views.Find(Client))
            {
                Client->SetViewLocation(View->Get<0>());
                Client->SetViewRotation(View->Get<1>());
                Client->SetOrthoZoom(View->Get<2>());
            }
        }
        return bOpen;
    }
};

TArray<UPackage*> StillLoaded(const TArray<FString>& Names)
{
    TArray<UPackage*> Loaded;
    for (const FString& Name : Names)
    {
        if (const UObject* const Asset = LoadedAsset(Name)) Loaded.Add(Asset->GetPackage());
    }
    return Loaded;
}

// Lets go of every asset of Names that nothing uses, in one sweep. A class stays, for the engine to put its successor in its place.
void Sweep(const TArray<FString>& Names)
{
    TArray<UPackage*> Idle = StillLoaded(Names);
    Idle.RemoveAll([](const UPackage* Package) { return HoldsClass(*Package); });
    TArray<UObject*> Assets; // one still being built cannot go
    Algo::Transform(Idle, Assets, [](const UPackage* Package) { return LoadedAsset(Package->GetName()); });
    MCP_FINISH_COMPILATION_FOR_OBJECTS(FAssetCompilingManager::Get(), Assets);
    McpHandlerUtils::UnloadUnused(Idle);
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
// The engine reads one package after the other, and for each goes over every object the editor holds: two to three seconds a model,
// and 77 of them held it for over three minutes. With the level closed most of them are used by nothing and go in one sweep; what the level draws is
// read as it opens again.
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
    const double Begun = FPlatformTime::Seconds();
    FClosedLevel Level;
    if (Packages.Num() > 3 && FClosedLevel::MayClose(RequestId))
    {
        Level.Close(); // which collects garbage: from here on the packages are what is found by their names
        if (!Level.Name.IsEmpty()) Sweep(Names);
        Packages = StillLoaded(Names);
    }
    FText Error;
    const bool bRead = Packages.Num() == 0 || UPackageTools::ReloadPackages(Packages, Error, EReloadPackagesInteractionMode::AssumePositive);
    const bool bOpen = Level.Name.IsEmpty() || Level.Reopen();
    TArray<UObject*> Now; // while a mesh loads what it draws, it holds more than it will
    Algo::Transform(StillLoaded(Names), Now, [](const UPackage* Package) { return LoadedAsset(Package->GetName()); });
    MCP_FINISH_COMPILATION_FOR_OBJECTS(FAssetCompilingManager::Get(), Now);
    const double Freed = GivenBack(Held);
    Result->SetArrayField(TEXT("reloaded"), McpHandlerUtils::ToJsonStringArray(bRead ? Names : TArray<FString>()));
    Result->SetNumberField(TEXT("freedMegabytes"), Freed);
    if (bRead && bOpen && !Level.Name.IsEmpty())
    {
        McpReplyWhenLevelSettles(Bridge, Socket, RequestId, FString::Printf(TEXT("Read %d asset(s) again from their files, %.0f MB given back. The level was closed for it and is open again; the undo history is cleared."),
            Names.Num(), Freed), Result, Level.bGameView);
        return true;
    }
    if (const double Took = FPlatformTime::Seconds() - Begun; Took > 10.0 && !McpCapabilityPrincipal::ActiveRequestIsPathRestricted())
    {
        McpHandlerUtils::AppendWarning(Result, FString::Printf(TEXT("The editor did nothing else for %.0f s: with the level open it reads one asset after the other. It closes the level for it, and takes seconds, where the level is saved (manage_level save), no asset is open in its editor and no other call's work goes on."), Took));
    }
    Bridge->SendAutomationResponse(Socket, RequestId, bRead && bOpen, !bOpen ? FString::Printf(TEXT("%s was closed for it and did not open again: manage_level load opens it."), *Level.Name)
        : !bRead ? TEXT("The editor could not read them again: ") + Error.ToString()
        : Names.Num() == 0 ? FString(TEXT("None of these assets is loaded: their files are what is read next."))
        : FString::Printf(TEXT("Read %d asset(s) again from their files, %.0f MB given back. The engine cleared the undo history with it."), Names.Num(), Freed),
        Result, !bOpen ? FString(TEXT("LEVEL_NOT_REOPENED")) : bRead ? FString() : FString(TEXT("RELOAD_FAILED")));
    return true;
}
} // namespace McpAssetUnload
