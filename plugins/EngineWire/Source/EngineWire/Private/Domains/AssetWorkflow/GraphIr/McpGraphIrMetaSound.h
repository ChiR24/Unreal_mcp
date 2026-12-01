// Copyright (c) 2025 EngineWire Contributors

#pragma once

#include "Domains/AssetWorkflow/GraphIr/McpGraphIrCore.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Core/Compatibility/McpMetaSoundCompat.h"

// The document builder that edits a MetaSound by node and vertex id is UE 5.5+.
#if MCP_HAS_METASOUND && MCP_HAS_METASOUND_FRONTEND_V2
#define MCP_HAS_GRAPH_IR_METASOUND 1

class FMcpMetaSoundIrAdapter final : public IMcpGraphIrAdapter
{
public:
	virtual FString Family() const override { return TEXT("metasound"); }
	virtual bool CanRead(const UObject& Asset) const override;
	virtual bool Export(UObject& Asset, FMcpIrDocument& Out, FString& OutError) const override;
	virtual bool Apply(UObject& Asset, const TArray<FMcpIrOp>& Ops, FMcpIrApplyResult& Out) const override;
};
#else
#define MCP_HAS_GRAPH_IR_METASOUND 0
#endif
