// Copyright (c) 2025 EngineWire Contributors
//
// The levels a package leaves out (McpShipReadiness.h). A cook takes the maps it is told to, the project's default map,
// the folders it always cooks, what an asset manager rule adds, and everything those reference. Open Level (by Name) takes
// text, which is no reference: a level reached by its name alone opens in the editor and is missing from the packaged
// game, and the cook says nothing of it. So the project is read as the cook reads it, reference by reference, and each
// file on the way is searched for the names of the levels the cook has not come to.

#include "Domains/Performance/ShipReadiness/McpShipReadiness.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Editor.h"
#include "Engine/AssetManager.h"
#include "Engine/Blueprint.h"
#include "Engine/DataAsset.h"
#include "Engine/DataTable.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "Foundation/BridgeHelpers/Reflection/McpClassResolve.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsHeldAssets.h"
#include "GameMapsSettings.h"
#include "HAL/FileManager.h"
#include "Internationalization/StringTable.h"
#include "LevelSequence.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"

namespace McpShipReadiness
{
namespace
{
using UE::AssetRegistry::EDependencyCategory;
using UE::AssetRegistry::EDependencyQuery;

const UObject* PackagingSettings()
{
    const UClass* Settings = McpFindTypeQuiet(TEXT("ProjectPackagingSettings"));
    return Settings ? Settings->GetDefaultObject() : nullptr;
}

TArray<FAssetData> ProjectAssets(const IAssetRegistry& Registry, std::initializer_list<const UClass*> Classes)
{
    FARFilter Filter;
    for (const UClass* Class : Classes)
    {
        MCP_AR_FILTER_ADD_CLASS(Filter, Class);
    }
    Filter.bRecursiveClasses = true;
    Filter.PackagePaths.Add(TEXT("/Game"));
    Filter.bRecursivePaths = true;
    TArray<FAssetData> Assets;
    McpHandlerUtils::GetHeldAssets(Registry, Filter, Assets);
    return Assets;
}

// What a cook of Maps starts from (UCookOnTheFlyServer::CollectFilesToCook); empty when it takes all content, as it does
// when nothing names a map or a folder.
TArray<FName> CookStarts(const IAssetRegistry& Registry, const TArray<FString>& Maps)
{
    const UObject* Settings = PackagingSettings();
    const FBoolProperty* All = Settings ? FindFProperty<FBoolProperty>(Settings->GetClass(), TEXT("bCookAll")) : nullptr;
    TArray<FString> Told = Maps.Num() > 0 ? Maps : PackagingList(TEXT("MapsToCook"));
    TArray<FString> Always;
    GEditor->LoadMapListFromIni(TEXT("AlwaysCookMaps"), Always);
    Told.Append(Always);
    const TArray<FString> Folders = PackagingList(TEXT("DirectoriesToAlwaysCook"));
    if (Told.Num() + Folders.Num() == 0 || (All && All->GetPropertyValue_InContainer(Settings)))
    {
        return {};
    }
    const UGameMapsSettings* Defaults = GetDefault<UGameMapsSettings>();
    Told.Append({UGameMapsSettings::GetGameDefaultMap(), UGameMapsSettings::GetGlobalDefaultGameMode(), Defaults->GameInstanceClass.ToString()});
    TArray<FName> Starts;
    for (const FString& Each : Told)
    {
        Starts.Add(FName(*FPackageName::ObjectPathToPackageName(Each)));
    }
    for (const FString& Folder : Folders)
    {
        // As the cook reads one: from its root, or relative to the project's content.
        FString Path = Folder.StartsWith(TEXT("/")) ? Folder : TEXT("/Game/") + Folder;
        Path.RemoveFromEnd(TEXT("/"));
        TArray<FAssetData> Inside;
        Registry.GetAssetsByPath(FName(*Path), Inside, true);
        for (const FAssetData& Asset : Inside)
        {
            Starts.Add(Asset.PackageName);
        }
    }
    if (MCP_ASSET_MANAGER_READY())
    {
        const UAssetManager& Manager = UAssetManager::Get();
        TArray<FPrimaryAssetTypeInfo> Types;
        Manager.GetPrimaryAssetTypeInfoList(Types);
        for (const FPrimaryAssetTypeInfo& Type : Types)
        {
            TArray<FPrimaryAssetId> Ids;
            Manager.GetPrimaryAssetIdList(Type.PrimaryAssetType, Ids);
            for (const FPrimaryAssetId& Id : Ids)
            {
                if (Manager.GetPrimaryAssetRules(Id).CookRule == EPrimaryAssetCookRule::AlwaysCook)
                {
                    Starts.Add(Manager.GetPrimaryAssetPath(Id).GetLongPackageFName());
                }
            }
        }
    }
    return Starts;
}

// Adds to Reached what a cook that comes to Packages takes with them: every reference, a soft one too, and a level's
// external actors, which reference it and not the other way round.
void Reach(const IAssetRegistry& Registry, TArray<FName> Packages, const TSet<FName>& Worlds, TSet<FName>& Reached)
{
    while (Packages.Num() > 0)
    {
        const FName Package = Packages.Pop();
        bool bAlready = false;
        Reached.Add(Package, &bAlready);
        if (bAlready)
        {
            continue;
        }
        TArray<FName> Next;
        Registry.GetDependencies(Package, Next, EDependencyCategory::Package, EDependencyQuery::Game);
        if (Worlds.Contains(Package))
        {
            TArray<FAssetData> Actors;
            Registry.GetAssetsByPath(FName(*ULevel::GetExternalActorsPath(Package.ToString())), Actors, true);
            for (const FAssetData& Actor : Actors)
            {
                Next.Add(Actor.PackageName);
            }
        }
        for (const FName& Each : Next)
        {
            const FString Name = Each.ToString();
            if (!Name.StartsWith(TEXT("/Script/")) && !Name.StartsWith(TEXT("/Engine/")))
            {
                Packages.Add(Each);
            }
        }
    }
}
} // namespace

TArray<FString> PackagingList(const TCHAR* ListName)
{
    TArray<FString> Entries;
    const UObject* Settings = PackagingSettings();
    const FArrayProperty* List = Settings ? FindFProperty<FArrayProperty>(Settings->GetClass(), ListName) : nullptr;
    const FStructProperty* Entry = List ? CastField<FStructProperty>(List->Inner) : nullptr;
    // FDirectoryPath holds its text as Path, FFilePath as FilePath.
    const FStrProperty* Text = Entry ? FindFProperty<FStrProperty>(Entry->Struct, TEXT("Path")) : nullptr;
    Text = Entry && !Text ? FindFProperty<FStrProperty>(Entry->Struct, TEXT("FilePath")) : Text;
    if (Text)
    {
        FScriptArrayHelper Values(List, List->ContainerPtrToValuePtr<void>(Settings));
        for (int32 Index = 0; Index < Values.Num(); ++Index)
        {
            Entries.Add(*Text->ContainerPtrToValuePtr<FString>(Values.GetRawPtr(Index)));
        }
    }
    return Entries;
}

TArray<FLevelLeftOut> LevelsLeftOut(const TArray<FString>& Maps)
{
    const IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
    const TArray<FName> Starts = CookStarts(Registry, Maps);
    if (Starts.Num() == 0)
    {
        return {};
    }
    TSet<FName> Worlds;
    for (const FAssetData& World : ProjectAssets(Registry, {UWorld::StaticClass()}))
    {
        Worlds.Add(World.PackageName);
    }
    TSet<FName> Reached;
    Reach(Registry, Starts, Worlds, Reached);
    const TArray<FName> Left = Worlds.Difference(Reached).Array();
    if (Left.Num() == 0)
    {
        return {};
    }
    const FLevelTexts Texts(Left);
    TMap<FName, TArray<FString>> NamedIn;
    TArray<FAssetData> Files = ProjectAssets(Registry, {UBlueprint::StaticClass(), UWorld::StaticClass(), UDataTable::StaticClass(), UDataAsset::StaticClass(), UStringTable::StaticClass(),
                                                         ULevelSequence::StaticClass()});
    // A level found by its name brings its own references, and the names in them, with it: so again until nothing is new.
    for (bool bMore = true; bMore;)
    {
        bMore = false;
        for (int32 Index = Files.Num() - 1; Index >= 0; --Index)
        {
            const FName Package = Files[Index].PackageName;
            if (!Reached.Contains(Package))
            {
                continue;
            }
            Files.RemoveAtSwap(Index);
            FString Path;
            TArray<uint8> File;
            // ponytail: a file over 256 MB is not read; a map that large holds its actors in files of their own.
            if (!FPackageName::DoesPackageExist(Package.ToString(), &Path) || IFileManager::Get().FileSize(*Path) > 256ll * 1024 * 1024 || !FFileHelper::LoadFileToArray(File, *Path))
            {
                continue;
            }
            TSet<FName> Named;
            Texts.Find(File, Named);
            Named.Remove(Package);
            for (const FName& Level : Named)
            {
                NamedIn.FindOrAdd(Level).AddUnique(Package.ToString()); // a cutscene and its Blueprint share a file
                if (!Reached.Contains(Level))
                {
                    Reach(Registry, {Level}, Worlds, Reached);
                    bMore = true;
                }
            }
        }
    }
    TArray<FLevelLeftOut> Out;
    for (TPair<FName, TArray<FString>>& Each : NamedIn)
    {
        Each.Value.Sort();
        Out.Add({Each.Key.ToString(), MoveTemp(Each.Value)});
    }
    Out.Sort([](const FLevelLeftOut& A, const FLevelLeftOut& B) { return A.Level < B.Level; });
    return Out;
}

void ReadLevels(FShipRead& Read)
{
    for (const FLevelLeftOut& Level : LevelsLeftOut())
    {
        Read.Facts.Add(TEXT("level_left_out"), {McpDatalog::FValue::Number(Read.Levels.Num())});
        Read.Levels.Add(Describe(Level));
    }
}

FString Describe(const FLevelLeftOut& Level)
{
    const TArray<FString> Shown(Level.NamedIn.GetData(), FMath::Min(Level.NamedIn.Num(), 3));
    const FString More = Level.NamedIn.Num() > Shown.Num() ? FString::Printf(TEXT(" and %d more"), Level.NamedIn.Num() - Shown.Num()) : FString();
    return FString::Printf(TEXT("%s is reached by its name alone (in %s%s), which is no reference: the cook leaves it out and the packaged game cannot open it. Add it to Project Settings > Packaging > List of maps to include (MapsToCook)."),
                           *Level.Level, *FString::Join(Shown, TEXT(", ")), *More);
}
} // namespace McpShipReadiness
