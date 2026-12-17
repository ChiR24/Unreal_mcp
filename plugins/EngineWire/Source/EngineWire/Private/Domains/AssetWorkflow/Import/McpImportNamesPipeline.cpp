// Copyright (c) 2025 EngineWire Contributors

#include "Domains/AssetWorkflow/Import/McpImportNamesPipeline.h"

#if MCP_IMPORT_INTO_FOLDER
#include "Animation/AnimSequence.h"
#include "EditorFramework/AssetImportData.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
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

// The asset at a place, of the node's class, that an import of SourceFile made: what overwrite may replace beside the
// destination. Its import data names the files it came from (meshes, textures and materials keep one; an asset with
// none, or of another class, which Interchange cannot import over anyway, is never the file's own).
static bool MadeFromFile(const FPlace& Place, const FString& SourceFile)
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
    const UAssetImportData* ImportData = Property ? Cast<UAssetImportData>(Property->GetObjectPropertyValue_InContainer(Existing)) : nullptr;
    return ImportData && ImportData->ExtractFilenames().ContainsByPredicate([&SourceFile](const FString& File) {
        return FPaths::IsSamePath(File, SourceFile);
    });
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
        return !Claimed.Contains(Package) && (!McpImportNames::Taken(Package) || (bOverwrite && McpImportNames::MadeFromFile(Place, SourceFile)));
    };
    TArray<int32> Moving;
    for (int32 Index = 0; Index < Places.Num(); ++Index)
    {
        if (Index != Primary)
        {
            Keeps(Places[Index]) ? (void)Claimed.Add(Places[Index].Package()) : (void)Moving.Add(Index);
        }
    }
    for (const int32 Index : Moving)
    {
        FPlace& Place = Places[Index];
        const FString Taken = Place.Package();
        const FString InFile = Place.Node->GetDisplayLabel();
        const FString Wanted = PrimaryName + TEXT("_") + Place.Node->GetAssetName();
        FPlace Free = Place;
        for (int32 Attempt = 1; Attempt <= 1000; ++Attempt)
        {
            Free.Name = FPlace::NameIn(Place.Folder, Attempt == 1 ? Wanted : FString::Printf(TEXT("%s_%d"), *Wanted, Attempt));
            if (Keeps(Free))
            {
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
            Claimed.Add(Free.Package());
            // Both, as Interchange's own clash renaming does: a texture node's asset name, any other node's label.
            Place.Node->SetDisplayLabel(Free.Name);
            Place.Node->SetAssetName(Free.Name);
        }
        if (Report != nullptr)
        {
            Report->Clashes.Add({Place.Node->GetObjectClass()->GetName(), InFile, Taken, Free.Name.IsEmpty() ? FString() : Free.Package()});
        }
    }
}
#endif
