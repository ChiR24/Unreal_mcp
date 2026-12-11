// Copyright (c) 2025 EngineWire Contributors

#include "Domains/AssetWorkflow/Operations/McpImportIntoFolder.h"

#include "AssetImportTask.h"

#define MCP_IMPORT_INTO_FOLDER (MCP_HAS_INTERCHANGE_STACK_FROM_SOURCE && MCP_HAS_IMPORT_TASK_PIPELINE_OVERRIDE)

#if MCP_IMPORT_INTO_FOLDER
#include "InterchangeManager.h"
#include "InterchangePipelineBase.h"
#include "InterchangeProjectSettings.h"
#include "InterchangeSourceData.h"
#include "UObject/UnrealType.h"
#endif

FMcpImportIntoFolder::FMcpImportIntoFolder(UAssetImportTask& Task)
{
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
    if (Override->OverridePipelines.Num() > 0)
    {
        Held.Emplace(Override);
        Task.Options = Override;
    }
#endif
}

#undef MCP_IMPORT_INTO_FOLDER
