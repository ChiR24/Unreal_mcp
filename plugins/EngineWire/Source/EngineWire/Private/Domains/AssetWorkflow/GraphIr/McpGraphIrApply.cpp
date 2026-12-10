// Copyright (c) 2025 EngineWire Contributors
//
// manage_asset apply_graph_ir, and the core families' registration. An apply takes ops, or a target (another asset,
// an IR document, or with revertToSaved the asset's saved file) that it diffs against first. With a target it reads the
// asset back afterwards and diffs again: remaining is what still differs (0 when the asset now matches the target).
// An apply is all or none: when an op fails, the ops before it are undone. Engine content is refused (ENGINE_CONTENT).

#include "Domains/AssetWorkflow/GraphIr/McpGraphIrHandlers.h"

#include "Domains/AssetWorkflow/Analysis/McpAssetAnalysisShared.h"
#include "Domains/AssetWorkflow/GraphIr/McpGraphIrEdGraph.h"
#include "Domains/AssetWorkflow/GraphIr/McpGraphIrMaterial.h"
#include "Domains/AssetWorkflow/GraphIr/McpGraphIrMetaSound.h"
#include "Domains/AssetWorkflow/GraphIr/McpGraphIrRigVM.h"
#include "Safety/McpSafeOperationsAssetSave.h"
#include "UObject/UObjectIterator.h"

namespace McpGraphIr
{
namespace
{
// The core adapters; where two read one asset (a Control Rig is a Blueprint too), Specificity picks the RigVM one.
TArray<IMcpGraphIrAdapter*>& CoreAdapters()
{
	static FMcpBlueprintIrAdapter Blueprint;
	static FMcpNiagaraIrAdapter Niagara;
	static FMcpMaterialIrAdapter Material;
#if MCP_HAS_GRAPH_IR_RIGVM
	static FMcpRigVMIrAdapter RigVM;
#endif
#if MCP_HAS_GRAPH_IR_METASOUND
	static FMcpMetaSoundIrAdapter MetaSound;
#endif
	static TArray<IMcpGraphIrAdapter*> All{&Blueprint, &Niagara, &Material,
#if MCP_HAS_GRAPH_IR_RIGVM
		&RigVM,
#endif
#if MCP_HAS_GRAPH_IR_METASOUND
		&MetaSound,
#endif
	};
	return All;
}
} // namespace

UClass* FindClass(const FString& ShortName, const UClass* Base)
{
	static TMap<FString, TWeakObjectPtr<UClass>> Known;
	if (const TWeakObjectPtr<UClass>* Cached = Known.Find(ShortName))
	{
		if (UClass* Class = Cached->Get(); Class && Class->IsChildOf(Base))
		{
			return Class;
		}
	}
	for (TObjectIterator<UClass> It; It; ++It)
	{
		if (It->GetFName() == FName(*ShortName) && It->IsChildOf(Base) && !It->HasAnyClassFlags(CLASS_NewerVersionExists))
		{
			Known.Add(ShortName, *It);
			return *It;
		}
	}
	return nullptr;
}

void RegisterCoreAdapters()
{
	for (IMcpGraphIrAdapter* Adapter : CoreAdapters())
	{
		IModularFeatures::Get().RegisterModularFeature(IMcpGraphIrAdapter::FeatureName(), Adapter);
	}
}

void UnregisterCoreAdapters()
{
	for (IMcpGraphIrAdapter* Adapter : CoreAdapters())
	{
		IModularFeatures::Get().UnregisterModularFeature(IMcpGraphIrAdapter::FeatureName(), Adapter);
	}
}

bool HandleApply(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	UObject* Asset = nullptr;
	IMcpGraphIrAdapter* Adapter = nullptr;
	if (!LoadAsset(Bridge, RequestId, Payload, TEXT("assetPath"), Socket, Asset, Adapter) || RefuseEngineContent(Bridge, RequestId, Socket, *Asset))
	{
		return true;
	}
	TArray<FMcpIrOp> Ops;
	FString Error;
	const TArray<TSharedPtr<FJsonValue>>* Given = nullptr;
	const bool bTarget = Payload->HasField(TEXT("targetPath")) || Payload->HasField(TEXT("target")) || GetJsonBoolField(Payload, TEXT("revertToSaved"), false);
	TUniquePtr<FSide> Target;
	if (Payload->TryGetArrayField(TEXT("ops"), Given) && Given && !bTarget)
	{
		for (int32 Index = 0; Index < Given->Num(); ++Index)
		{
			FMcpIrOp& Op = Ops.AddDefaulted_GetRef();
			if (!OpFromJson((*Given)[Index]->AsObject(), Op, Error))
			{
				Bridge->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("ops[%d]: %s"), Index, *Error), TEXT("INVALID_ARGUMENT"));
				return true;
			}
		}
	}
	else if (bTarget && !Given)
	{
		Target = MakeUnique<FSide>();
		FMcpIrDocument From;
		FDiffStats Stats;
		if (!LoadTarget(Bridge, RequestId, Payload, Socket, *Asset, *Adapter, *Target))
		{
			return true;
		}
		Adapter->Export(*Asset, From, Error);
		DiffInto(*Adapter, From, *Target, GetJsonBoolField(Payload, TEXT("positions"), false), Ops, Stats);
	}
	else
	{
		Bridge->SendAutomationError(Socket, RequestId, TEXT("Give ops, or one target (targetPath, target, or revertToSaved true) to make the asset match."), TEXT("INVALID_ARGUMENT"));
		return true;
	}

	FMcpIrApplyResult Result;
	const EMcpApplyEnd End = ApplyAllOrNone(*Adapter, *Asset, Ops, Result);
	const bool bApplied = End == EMcpApplyEnd::Applied;
	const bool bRolledBack = End == EMcpApplyEnd::RolledBack;
	TSharedPtr<FJsonObject> Out = McpHandlerUtils::CreateResultObject();
	Out->SetStringField(TEXT("family"), Adapter->Family());
	Out->SetNumberField(TEXT("applied"), bRolledBack ? 0 : Result.Applied);
	Out->SetNumberField(TEXT("total"), Ops.Num());
	TSharedPtr<FJsonObject> Added = MakeShared<FJsonObject>();
	for (const TPair<FString, FString>& Pair : Result.Added)
	{
		Added->SetStringField(Pair.Key, Pair.Value);
	}
	Out->SetObjectField(TEXT("added"), Added);
	if (!bApplied)
	{
		Out->SetNumberField(TEXT("failedOp"), Result.FailedOp);
		Out->SetObjectField(TEXT("failed"), OpToJson(Ops[Result.FailedOp]));
		Out->SetStringField(TEXT("error"), Result.Error);
		Out->SetBoolField(TEXT("rolledBack"), bRolledBack);
	}
	if (Target.IsValid())
	{
		FMcpIrDocument After;
		TArray<FMcpIrOp> Remaining;
		FDiffStats Stats;
		Adapter->Export(*Asset, After, Error);
		Diff(After, Target->Document, Remaining, Stats, [](const FString&, const FString&) { return FString(); });
		Out->SetStringField(TEXT("against"), Target->Label);
		Out->SetNumberField(TEXT("remaining"), Remaining.Num());
		Out->SetArrayField(TEXT("remainingOps"), OpsJson(Remaining));
	}
	const bool bSaved = bApplied && GetJsonBoolField(Payload, TEXT("save"), false) && McpSafeAssetSave(Asset);
	Out->SetBoolField(TEXT("saved"), bSaved);
	const FString Message = bApplied
		? FString::Printf(TEXT("Applied %d op(s) to %s%s."), Result.Applied, *Asset->GetName(), bSaved ? TEXT(" and saved it") : TEXT(""))
		: bRolledBack ? FString::Printf(TEXT("Op %d (%s) failed: %s. Nothing was kept: the %d op(s) before it were undone, so %s is as it was."), Result.FailedOp,
			OpName(Ops[Result.FailedOp].Op), *Result.Error, Result.Applied, *Asset->GetName())
		: FString::Printf(TEXT("Applied %d of %d op(s) to %s; op %d (%s) failed: %s. The ops before it were not undone here (inside a batch, the batch's rollback owns them)."), Result.Applied,
			Ops.Num(), *Asset->GetName(), Result.FailedOp, OpName(Ops[Result.FailedOp].Op), *Result.Error);
	Bridge->SendAutomationResponse(Socket, RequestId, bApplied, Message, Out,
		bApplied ? FString() : !Result.ErrorCode.IsEmpty() ? Result.ErrorCode : FString(TEXT("APPLY_FAILED")));
	return true;
}
} // namespace McpGraphIr
