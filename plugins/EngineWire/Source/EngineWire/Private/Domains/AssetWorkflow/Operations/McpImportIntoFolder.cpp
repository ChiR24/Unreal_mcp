// Copyright (c) 2025 EngineWire Contributors

#include "Domains/AssetWorkflow/Operations/McpImportIntoFolder.h"

#include "AssetImportTask.h"
#include "Misc/Paths.h"

#if MCP_IMPORT_INTO_FOLDER
#include "Core/Compatibility/McpInterchangeCompat.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "InterchangeAssetImportData.h"
#include "InterchangeManager.h"
#include "InterchangePipelineBase.h"
#include "InterchangeProjectSettings.h"
#include "InterchangeSourceData.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialInterface.h"
#include "Misc/PackageName.h"
#include "Nodes/InterchangeBaseNodeContainer.h"
#include "Nodes/InterchangeFactoryBaseNode.h"
#include "UObject/UnrealType.h"

namespace McpImportMaterials
{
// The project's material that a name in the file stands for, spelled as the importer would name the file's own.
static UMaterialInterface* Find(const FString& Prefix, FString Name)
{
    UInterchangeManager::GetInterchangeManager().SanitizeNameInline(
        Name, ESanitizeNameTypeFlags::ObjectName | ESanitizeNameTypeFlags::ObjectPath | ESanitizeNameTypeFlags::LongPackage);
    const FString Package = Prefix + Name;
    const bool bThere = !Name.IsEmpty() && (FindPackage(nullptr, *Package) != nullptr || FPackageName::DoesPackageExist(Package));
    return bThere ? LoadObject<UMaterialInterface>(nullptr, *(Package + TEXT(".") + FPackageName::GetShortName(Package)), nullptr, LOAD_NoWarn | LOAD_Quiet) : nullptr;
}

void Use(UInterchangeBaseNodeContainer& Nodes, const FString& Prefix, TArray<FString>& OutNone)
{
    TSet<FString> LeftOut; // what a material that is not made would have read
    TSet<FString> Read;    // and what anything that is made reads
    TArray<UInterchangeFactoryBaseNode*> None;
    Nodes.IterateNodesOfType<UInterchangeFactoryBaseNode>([&](const FString&, UInterchangeFactoryBaseNode* Node)
    {
        const UClass* Class = Node ? Node->GetObjectClass() : nullptr;
        const bool bMaterial = Class && Class->IsChildOf(UMaterialInterface::StaticClass());
        UMaterialInterface* Own = bMaterial ? Find(Prefix, Node->GetDisplayLabel()) : nullptr;
        if (Own)
        {
            // As the importer's own material pipeline leaves out one it found by name, which may have been one of the
            // destination folder: that match, told by this attribute, is no news then.
            Node->SetEnabled(false);
            Node->SetCustomReferenceObject(FSoftObjectPath(Own));
            Node->RemoveAttribute(TEXT("SearchLocation"));
            LeftOut.Append(McpCompat::FactoryDependencies(*Node, 0));
        }
        else if (Node && Node->IsEnabled())
        {
            Read.Append(McpCompat::FactoryDependencies(*Node, 0));
            if (bMaterial)
            {
                None.Add(Node);
            }
        }
    });
    for (const FString& Uid : LeftOut.Difference(Read))
    {
        if (UInterchangeFactoryBaseNode* Node = Nodes.GetFactoryNode(Uid))
        {
            Node->SetEnabled(false);
        }
    }
    for (const UInterchangeFactoryBaseNode* Node : None)
    {
        if (Node->IsEnabled()) // not the parent only such a material had
        {
            OutNone.AddUnique(Node->GetDisplayLabel());
        }
    }
}

// Whether somebody gave a slot this material: neither the engine's stand-in nor one an import made, which notes its file.
static bool IsChosen(const UMaterialInterface* Material)
{
    return Material && !Material->AssetImportData && Material != UMaterial::GetDefaultMaterial(MD_Surface);
}

void Dress(UObject* Mesh, const FString& Prefix)
{
    const auto InSlots = [&Prefix](auto& Slots)
    {
        for (auto& Slot : Slots)
        {
            UMaterialInterface* Own = IsChosen(Slot.MaterialInterface) ? nullptr : Find(Prefix, Slot.MaterialSlotName.ToString());
            if (Own)
            {
                Slot.MaterialInterface = Own;
            }
        }
    };
    if (Prefix.IsEmpty())
    {
        return;
    }
    if (UStaticMesh* Static = Cast<UStaticMesh>(Mesh))
    {
        InSlots(Static->GetStaticMaterials());
    }
    else if (USkeletalMesh* Skeletal = Cast<USkeletalMesh>(Mesh))
    {
        InSlots(Skeletal->GetMaterials());
    }
}
} // namespace McpImportMaterials
#endif

void McpMendImportNotes(UObject* Asset)
{
    (void)Asset;
#if MCP_IMPORT_INTO_FOLDER
    const UInterchangeAssetImportData* Notes = Asset ? UInterchangeAssetImportData::GetFromObject(Asset) : nullptr;
    if (Notes && !Notes->GetNodeContainer())
    {
        Notes->SetNodeContainer(NewObject<UInterchangeBaseNodeContainer>());
    }
#endif
}

FMcpImportIntoFolder::FMcpImportIntoFolder(UAssetImportTask& Task, int32 Nanite, const FString& MaterialPrefix)
{
    (void)Nanite;
    (void)MaterialPrefix;
#if MCP_IMPORT_INTO_FOLDER
    if (Task.Factory != nullptr || Task.Options != nullptr || Task.Filename.IsEmpty())
    {
        return;
    }
    UInterchangeSourceData* Source = UInterchangeManager::CreateSourceData(Task.Filename);
    if (Source == nullptr)
    {
        return;
    }
    Held.Emplace(Source);
    // Fresh instances of the stack an automated import of this file takes, as the import itself would make them.
    const TArray<UInterchangePipelineBase*> Pipelines = UInterchangeProjectSettingsScript::GetPipelineStackFromSourceData(false, Source);
    UInterchangePipelineStackOverride* Override = NewObject<UInterchangePipelineStackOverride>();
    for (UInterchangePipelineBase* Pipeline : Pipelines)
    {
        if (Pipeline == nullptr)
        {
            continue;
        }
        Held.Emplace(Pipeline);
        // The generic assets pipeline's own switches, found by name: that pipeline lives in the Interchange plugin,
        // which EngineWire does not link, and a project pipeline of another class may declare them too.
        for (const TCHAR* Switch : {TEXT("bSceneNameSubFolder"), TEXT("bAssetTypeSubFolders")})
        {
            if (FBoolProperty* Flag = FindFProperty<FBoolProperty>(Pipeline->GetClass(), Switch))
            {
                Flag->SetPropertyValue_InContainer(Pipeline, false);
            }
        }
        Override->OverridePipelines.Add(FSoftObjectPath(Pipeline));
    }
    // No stack for the file (Interchange does not take it): the import chooses as it always did.
    if (Override->OverridePipelines.Num() == 0)
    {
        return;
    }
    // Last, once the file's own pipelines have named everything the import makes.
    UMcpImportNamesPipeline* Last = NewObject<UMcpImportNamesPipeline>();
    Last->SourceFile = FPaths::ConvertRelativePathToFull(Task.Filename);
    Last->PrimaryName = Task.DestinationName.IsEmpty() ? FPaths::GetBaseFilename(Task.Filename) : Task.DestinationName;
    Last->bOverwrite = Task.bReplaceExisting;
    Last->Nanite = Nanite;
    Last->MaterialPrefix = MaterialPrefix;
    Last->Report = NewObject<UMcpImportClashes>();
    Found = Last->Report;
    Held.Emplace(Last->Report);
    Held.Emplace(Last);
    Override->OverridePipelines.Add(FSoftObjectPath(Last));
    Held.Emplace(Override);
    Task.Options = Override;
#endif
}

TArray<FMcpImportClash> FMcpImportIntoFolder::Clashes() const
{
    return Found.IsValid() ? Found->Clashes : TArray<FMcpImportClash>();
}

TArray<FString> FMcpImportIntoFolder::NoMaterial() const
{
    return Found.IsValid() ? Found->NoMaterial : TArray<FString>();
}
