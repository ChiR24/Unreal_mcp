// Copyright (c) 2025 EngineWire Contributors

#include "Domains/AssetWorkflow/GraphIr/McpGraphIrEdGraph.h"
#include "Core/Compatibility/McpVersionCompatibility.h"

#include "NiagaraEmitter.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraGraph.h"
#include "NiagaraNodeFunctionCall.h"
#include "NiagaraScript.h"
#include "NiagaraScriptSource.h"
#include "NiagaraSystem.h"

namespace McpGraphIrNiagaraDetail
{
UEdGraph* SourceGraph(UNiagaraScriptSourceBase* Source)
{
	const UNiagaraScriptSource* Script = Cast<UNiagaraScriptSource>(Source);
	return Script ? Script->NodeGraph : nullptr;
}
} // namespace McpGraphIrNiagaraDetail

bool FMcpNiagaraIrAdapter::CanRead(const UObject& Asset) const
{
	return Asset.IsA<UNiagaraScript>() || Asset.IsA<UNiagaraSystem>();
}

// A script is one graph. A system is its own scripts' graph (spawn and update share it) and one graph per emitter,
// named by the emitter's name in the system.
void FMcpNiagaraIrAdapter::Graphs(UObject& Asset, TArray<TPair<FString, UEdGraph*>>& Out) const
{
	if (UNiagaraScript* Script = Cast<UNiagaraScript>(&Asset))
	{
		if (UEdGraph* Graph = McpGraphIrNiagaraDetail::SourceGraph(Script->GetLatestSource()))
		{
			Out.Emplace(TEXT("Script"), Graph);
		}
		return;
	}
	UNiagaraSystem* System = CastChecked<UNiagaraSystem>(&Asset);
	if (UNiagaraScript* Spawn = System->GetSystemSpawnScript())
	{
		if (UEdGraph* Graph = McpGraphIrNiagaraDetail::SourceGraph(Spawn->GetLatestSource()))
		{
			Out.Emplace(TEXT("System"), Graph);
		}
	}
	for (const FNiagaraEmitterHandle& Handle : System->GetEmitterHandles())
	{
		const MCP_NIAGARA_EMITTER_DATA_TYPE* Data = MCP_GET_EMITTER_DATA(Handle);
		if (UEdGraph* Graph = Data ? McpGraphIrNiagaraDetail::SourceGraph(Data->GraphSource) : nullptr)
		{
			Out.Emplace(Handle.GetName().ToString(), Graph);
		}
	}
}

void FMcpNiagaraIrAdapter::Finish(UObject& Asset) const
{
	TArray<TPair<FString, UEdGraph*>> All;
	Graphs(Asset, All);
	for (const TPair<FString, UEdGraph*>& Each : All)
	{
		Each.Value->NotifyGraphChanged();
	}
	if (UNiagaraScript* Script = Cast<UNiagaraScript>(&Asset))
	{
		Script->RequestCompile(FGuid());
	}
	else
	{
		CastChecked<UNiagaraSystem>(&Asset)->RequestCompile(false);
	}
}

FString FMcpNiagaraIrAdapter::KindOf(const UEdGraphNode& Node) const
{
	const UNiagaraNodeFunctionCall* Call = Cast<UNiagaraNodeFunctionCall>(&Node);
	return Call && Call->FunctionScript ? Node.GetClass()->GetName() + TEXT(":") + Call->FunctionScript->GetPathName() : Node.GetClass()->GetName();
}

bool FMcpNiagaraIrAdapter::Configure(UObject& Asset, UEdGraphNode& Node, const FString& Detail, FString& OutError) const
{
	UNiagaraNodeFunctionCall* Call = Cast<UNiagaraNodeFunctionCall>(&Node);
	if (!Call)
	{
		return FMcpEdGraphIrAdapter::Configure(Asset, Node, Detail, OutError);
	}
	Call->FunctionScript = LoadObject<UNiagaraScript>(nullptr, *Detail);
	OutError = Call->FunctionScript ? FString() : FString::Printf(TEXT("Niagara script %s does not load"), *Detail);
	return Call->FunctionScript != nullptr;
}
