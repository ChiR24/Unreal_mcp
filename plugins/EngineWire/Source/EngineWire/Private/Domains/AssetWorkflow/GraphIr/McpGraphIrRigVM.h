// Copyright (c) 2025 EngineWire Contributors

#pragma once

#include "Domains/AssetWorkflow/GraphIr/McpGraphIrCore.h"

// RigVM assets answer through IRigVMEditorAssetInterface where the engine has it (5.6+, Blueprint-backed or not).
#if __has_include("RigVMEditorAsset.h")
#include "RigVMEditorAsset.h"
#define MCP_HAS_GRAPH_IR_RIGVM 1
#else
#define MCP_HAS_GRAPH_IR_RIGVM 0
#endif

#if MCP_HAS_GRAPH_IR_RIGVM
class URigVMController;
class URigVMGraph;

class FMcpRigVMIrAdapter final : public IMcpGraphIrAdapter
{
public:
	virtual FString Family() const override { return TEXT("control_rig"); }
	virtual int32 Specificity() const override { return 1; }
	virtual bool CanRead(const UObject& Asset) const override;
	virtual bool Export(UObject& Asset, FMcpIrDocument& Out, FString& OutError) const override;
	virtual bool Apply(UObject& Asset, const TArray<FMcpIrOp>& Ops, FMcpIrApplyResult& Out) const override;
	virtual void Refresh(UObject& Asset) const override;
	virtual FString CopyText(UObject& Asset, const FString& Graph, const FString& NodeId) const override;

private:
	static IRigVMEditorAssetInterface* Host(UObject& Asset);
	static URigVMGraph* FindModel(UObject& Asset, const FString& Name);
	bool ApplyOne(URigVMController& Controller, const FMcpIrOp& Op, FMcpIrApplyResult& Result) const;
};
#endif
