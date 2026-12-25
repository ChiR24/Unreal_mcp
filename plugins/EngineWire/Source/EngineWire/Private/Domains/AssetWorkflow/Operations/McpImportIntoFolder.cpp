// Copyright (c) 2025 EngineWire Contributors

#include "Domains/AssetWorkflow/Operations/McpImportIntoFolder.h"

#include "AssetImportTask.h"
#include "Misc/Paths.h"

#if MCP_IMPORT_INTO_FOLDER
#include "InterchangeManager.h"
#include "InterchangePipelineBase.h"
#include "InterchangeProjectSettings.h"
#include "InterchangeSourceData.h"
#include "UObject/UnrealType.h"
#endif

FMcpImportIntoFolder::FMcpImportIntoFolder(UAssetImportTask& Task, int32 Nanite)
{
    (void)Nanite;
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
