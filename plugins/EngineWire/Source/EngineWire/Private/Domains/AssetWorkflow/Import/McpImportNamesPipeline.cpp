// Copyright (c) 2025 EngineWire Contributors

#include "Domains/AssetWorkflow/Import/McpImportNamesPipeline.h"

#if MCP_IMPORT_INTO_FOLDER
#include "Animation/AnimSequence.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Domains/AssetWorkflow/Materials/McpAssetMeshMatSlots.h"
#include "Domains/AssetWorkflow/Operations/McpImportIntoFolder.h"
#include "Domains/AssetWorkflow/Optimization/McpAssetNanite.h"
#include "EditorFramework/AssetImportData.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"
#include "InterchangeAssetImportData.h"
#include "InterchangeFactoryBase.h"
#include "InterchangeHelper.h"
#include "InterchangeManager.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Nodes/InterchangeBaseNodeContainer.h"
#include "Nodes/InterchangeFactoryBaseNode.h"
#include "Types/AttributeStorage.h"
#include "UObject/Package.h"

namespace McpImportNames
{
// One asset the import makes: its node, the folder it goes in and its name there, as Interchange's object import task
// works them out (InternalGetPackageName): the name sanitized and cut to the folder's budget, the package sanitized.
struct FPlace
{
    UInterchangeFactoryBaseNode* Node = nullptr;
    FString Folder;
    FString Name;

    static FString NameIn(const FString& Folder, FString Name)
    {
        UInterchangeManager::GetInterchangeManager().SanitizeNameInline(
            Name, ESanitizeNameTypeFlags::ObjectName | ESanitizeNameTypeFlags::ObjectPath | ESanitizeNameTypeFlags::LongPackage);
        return UE::Interchange::GetAssetNameWBudget(Name, UE::Interchange::GetAssetNameMaxCharCount(Folder));
    }

    FString Package() const
    {
        FString Path = FPaths::Combine(*Folder, *Name);
        UInterchangeManager::GetInterchangeManager().SanitizeNameInline(Path, ESanitizeNameTypeFlags::ObjectPath | ESanitizeNameTypeFlags::LongPackage);
        return Path;
    }
};

// A node the import makes an asset of. A scene import's actors are no assets (their factory's asset type is None), and
// a node turned off or skipped by an earlier pipeline makes nothing.
static bool MakesAsset(const UInterchangeFactoryBaseNode& Node)
{
    const UClass* Class = Node.GetObjectClass();
    const UClass* FactoryClass = Class ? UInterchangeManager::GetInterchangeManager().GetRegisteredFactoryClass(Class) : nullptr;
    UInterchangeFactoryBase* Factory = FactoryClass ? Cast<UInterchangeFactoryBase>(FactoryClass->GetDefaultObject()) : nullptr;
    return Node.IsEnabled() && !Node.ShouldSkipNodeImport() && Factory && Factory->GetFactoryAssetType() != EInterchangeFactoryAssetType::None;
}

// Whether anything stands at a package: a file on disk, or an asset made in this session and not saved yet.
static bool Taken(const FString& Package)
{
    if (FPackageName::DoesPackageExist(Package))
    {
        return true;
    }
    const UPackage* InMemory = FindPackage(nullptr, *Package);
    return InMemory && IsValid(InMemory->FindAssetInPackage());
}

// The asset at a place that this node made in an import of SourceFile: what overwrite may replace beside the
// destination. Interchange's import data names the files the asset came from and the factory node that made it (the
// node's uid, the same each time the file is translated); an asset with none, of another class (which Interchange
// cannot import over anyway), or made by another node of the file is never this node's own.
static bool MadeByNode(const FPlace& Place, const FString& SourceFile)
{
    const FString Package = Place.Package();
    UPackage* Pkg = FindPackage(nullptr, *Package);
    Pkg = Pkg ? Pkg : LoadPackage(nullptr, *Package, LOAD_NoWarn | LOAD_Quiet);
    UObject* Existing = Pkg ? StaticFindObject(nullptr, Pkg, *Place.Name) : nullptr;
    const UClass* NodeClass = Place.Node->GetObjectClass();
    if (!IsValid(Existing) || !NodeClass || !Existing->GetClass()->IsChildOf(NodeClass))
    {
        return false;
    }
    const FObjectProperty* Property = FindFProperty<FObjectProperty>(Existing->GetClass(), TEXT("AssetImportData"));
    const UInterchangeAssetImportData* ImportData =
        Property ? Cast<UInterchangeAssetImportData>(Property->GetObjectPropertyValue_InContainer(Existing)) : nullptr;
    return ImportData && ImportData->NodeUniqueID == Place.Node->GetUniqueID() &&
           ImportData->ExtractFilenames().ContainsByPredicate([&SourceFile](const FString& File) { return FPaths::IsSamePath(File, SourceFile); });
}

// The Attempt-th free name tried for an asset of the file whose place is taken: Wanted, then Wanted_2, Wanted_3 ...
static FString FreeName(const FString& Folder, const FString& Wanted, int32 Attempt)
{
    return FPlace::NameIn(Folder, Attempt == 1 ? Wanted : FString::Printf(TEXT("%s_%d"), *Wanted, Attempt));
}

// The names of the assets in a folder (not below it), saved or made in this session and not saved yet.
static TSet<FString> NamesIn(FString Folder)
{
    while (Folder.Len() > 1 && Folder.EndsWith(TEXT("/")))
    {
        Folder.LeftChopInline(1);
    }
    TArray<FAssetData> Assets;
    IAssetRegistry::GetChecked().GetAssetsByPath(FName(*Folder), Assets, /*bRecursive=*/false, /*bIncludeOnlyOnDiskAssets=*/false);
    TSet<FString> Names;
    for (const FAssetData& Asset : Assets)
    {
        Names.Add(Asset.AssetName.ToString());
    }
    return Names;
}

// The destination asset among nodes landing at the destination's own place: a mesh before an animation before anything
// else, as manage_asset import picks the asset its reply is about (McpPickPrimaryImport).
static int32 Rank(const FPlace& Place)
{
    const UClass* Class = Place.Node->GetObjectClass();
    int32 Order = 0;
    for (const UClass* Kind : {USkeletalMesh::StaticClass(), UStaticMesh::StaticClass(), UAnimSequence::StaticClass()})
    {
        if (Class && Class->IsChildOf(Kind))
        {
            return Order;
        }
        ++Order;
    }
    return Order;
}
} // namespace McpImportNames

void UMcpImportNamesPipeline::ExecutePipeline(UInterchangeBaseNodeContainer* BaseNodeContainer, const TArray<UInterchangeSourceData*>& SourceDatas,
                                              const FString& ContentBasePath)
{
    using McpImportNames::FPlace;
    if (BaseNodeContainer == nullptr)
    {
        return;
    }
    if (!MaterialPrefix.IsEmpty() && Report != nullptr) McpImportMaterials::Use(*BaseNodeContainer, MaterialPrefix, Report->NoMaterial);
    TArray<FPlace> Places;
    BaseNodeContainer->IterateNodesOfType<UInterchangeFactoryBaseNode>([this, &Places, &ContentBasePath](const FString&, UInterchangeFactoryBaseNode* Node) {
        FSoftObjectPath Existing;
        if (Node && !Node->IsEnabled() && Node->HasAttribute(UE::Interchange::FAttributeKey(TEXT("SearchLocation"))) && Node->GetCustomReferenceObject(Existing) && Report != nullptr)
        {
            // The material pipeline found a material of this name already there: the file's is not made, its users take that one.
            Report->Clashes.Add({Node->GetObjectClass()->GetName(), Node->GetDisplayLabel(), Existing.GetLongPackageName(), FString(), true});
        }
        else if (Node && McpImportNames::MakesAsset(*Node))
        {
            FString SubPath;
            Node->GetCustomSubPath(SubPath);
            const FString Folder = FPaths::Combine(*ContentBasePath, *SubPath);
            Places.Add({Node, Folder, FPlace::NameIn(Folder, Node->GetAssetName())});
        }
    });
    const FPlace Destination{nullptr, ContentBasePath, FPlace::NameIn(ContentBasePath, PrimaryName)};
    // The destination's place is the destination asset's whatever stands there: the caller refused DESTINATION_OCCUPIED
    // already, or was told to overwrite it, and renames the asset its reply is about to it after the import. Any other
    // place this import writes must be free, or hold what overwrite may replace.
    TSet<FString> Claimed{Destination.Package()};
    // Both, as Interchange's own clash renaming does: a texture node's asset name, any other node's label.
    auto Rename = [&Claimed](FPlace& Place, const FString& Name) {
        Place.Name = Name;
        Claimed.Add(Place.Package());
        Place.Node->SetDisplayLabel(Name);
        Place.Node->SetAssetName(Name);
    };
    // All that comes in is the asset the call names, whatever the file calls it: a single movement, written over in place.
    if (Places.Num() == 1) Rename(Places[0], FPlace::NameIn(Places[0].Folder, PrimaryName));
    int32 Primary = INDEX_NONE;
    for (int32 Index = 0; Index < Places.Num(); ++Index)
    {
        if (Places[Index].Package() == Destination.Package() && (Primary == INDEX_NONE || McpImportNames::Rank(Places[Index]) < McpImportNames::Rank(Places[Primary])))
        {
            Primary = Index;
        }
    }
    auto Keeps = [this, &Claimed](const FPlace& Place) {
        const FString Package = Place.Package();
        return !Claimed.Contains(Package) && (!McpImportNames::Taken(Package) || (bOverwrite && McpImportNames::MadeByNode(Place, SourceFile)));
    };
    auto Wanted = [this](const FPlace& Place) { return PrimaryName + TEXT("_") + Place.Node->GetAssetName(); };
    // With overwrite, the free name an earlier import of this same file gave the asset (its own place was taken then):
    // the asset goes back there, replacing that one in place where what uses it points, even where its own place has
    // come free since, rather than being made a second time. Empty when there is none. Every asset's own place is
    // its own and never another's earlier name, whichever of them is matched first.
    TSet<FString> OwnPlaces;
    for (const FPlace& Place : Places)
    {
        OwnPlaces.Add(Place.Package());
    }
    TMap<FString, TSet<FString>> FolderNames;
    auto Earlier = [this, &Claimed, &OwnPlaces, &FolderNames, &Wanted](const FPlace& Place) {
        if (!bOverwrite)
        {
            return FString();
        }
        const TSet<FString>* Names = FolderNames.Find(Place.Folder);
        Names = Names ? Names : &FolderNames.Add(Place.Folder, McpImportNames::NamesIn(Place.Folder));
        FPlace Candidate = Place;
        for (int32 Attempt = 1; Attempt <= 1000; ++Attempt)
        {
            Candidate.Name = McpImportNames::FreeName(Place.Folder, Wanted(Place), Attempt);
            const FString Package = Candidate.Package();
            if (Names->Contains(Candidate.Name) && !OwnPlaces.Contains(Package) && !Claimed.Contains(Package) && McpImportNames::MadeByNode(Candidate, SourceFile))
            {
                return Candidate.Name;
            }
        }
        return FString();
    };
    TArray<int32> Moving;
    for (int32 Index = 0; Index < Places.Num(); ++Index)
    {
        if (Index == Primary)
        {
            continue;
        }
        FPlace& Place = Places[Index];
        if (Keeps(Place) && (McpImportNames::Taken(Place.Package()) || Earlier(Place).IsEmpty()))
        {
            Claimed.Add(Place.Package());
        }
        else if (const FString Back = Earlier(Place); !Back.IsEmpty())
        {
            const FString Own = Place.Package();
            const FString InFile = Place.Node->GetDisplayLabel();
            Rename(Place, Back);
            if (Report != nullptr)
            {
                FMcpImportClash Clash{Place.Node->GetObjectClass()->GetName(), InFile, Own, Place.Package()};
                Clash.bEarlier = true;
                Report->Clashes.Add(Clash);
            }
        }
        else
        {
            Moving.Add(Index);
        }
    }
    for (const int32 Index : Moving)
    {
        FPlace& Place = Places[Index];
        const FString Taken = Place.Package();
        const FString InFile = Place.Node->GetDisplayLabel();
        FPlace Free = Place;
        // A name that is taken yet kept holds what this node made in an earlier import of the file: it goes back there.
        bool bBack = false;
        for (int32 Attempt = 1; Attempt <= 1000; ++Attempt)
        {
            Free.Name = McpImportNames::FreeName(Place.Folder, Wanted(Place), Attempt);
            if (Keeps(Free))
            {
                bBack = McpImportNames::Taken(Free.Package());
                break;
            }
            Free.Name.Reset();
        }
        if (Free.Name.IsEmpty())
        {
            // No free name in a thousand: the asset is not made (Made empty) rather than written over another.
            Place.Node->SetSkipNodeImport();
        }
        else
        {
            Rename(Place, Free.Name);
        }
        if (Report != nullptr)
        {
            FMcpImportClash Clash{Place.Node->GetObjectClass()->GetName(), InFile, Taken, Free.Name.IsEmpty() ? FString() : Place.Package()};
            Clash.bEarlier = bBack;
            Report->Clashes.Add(Clash);
        }
    }
    for (const FPlace& Place : Places) McpMoveDeletedAside(Place.Package());
}

void UMcpImportNamesPipeline::ExecutePostFactoryPipeline(const UInterchangeBaseNodeContainer* BaseNodeContainer, const FString& NodeKey, UObject* CreatedAsset,
                                                         bool /*bIsAReimport*/)
{
    McpImportMaterials::Dress(CreatedAsset, MaterialPrefix); // before Nanite is judged by them
    // By the attribute's name: the mesh factory node's class lives in the Interchange plugin, which EngineWire does not link.
    UStaticMesh* Mesh = Cast<UStaticMesh>(CreatedAsset);
    if (Nanite != INDEX_NONE) McpAssetNanite::Switch(CreatedAsset, Nanite);
    if (Mesh && Report != nullptr) Report->Once.Watch(*Mesh);
    McpMeshMaterials::GiveUsages(CreatedAsset); // before the importer draws a figure for its physics asset, and flags each instance by itself
    const UInterchangeBaseNode* Node = Mesh && BaseNodeContainer ? BaseNodeContainer->GetNode(NodeKey) : nullptr;
    bool bCompute = true;
    if (!Node || !Node->GetBooleanAttribute(TEXT("RecomputeNormals"), bCompute) || bCompute)
    {
        return;
    }
    bool bComputed = false;
    for (int32 Lod = 0; Lod < Mesh->GetNumSourceModels(); ++Lod)
    {
        bComputed |= Mesh->GetSourceModel(Lod).BuildSettings.bRecomputeNormals;
        Mesh->GetSourceModel(Lod).BuildSettings.bRecomputeNormals = false;
    }
    if (bComputed && Report != nullptr)
    {
        FMcpImportClash Clash{Mesh->GetClass()->GetName(), Node->GetDisplayLabel(), Mesh->GetPackage()->GetName(), Mesh->GetPackage()->GetName()};
        Clash.bNormals = true;
        Report->Clashes.Add(Clash);
    }
}
#endif
