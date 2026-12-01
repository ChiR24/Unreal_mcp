// Copyright (c) 2025 EngineWire Contributors

#pragma once

#include "McpGraphIr.h"
#include "McpPCGPrivate.h"

#if MCP_HAS_PCG
class UPCGGraph;

/** The PCG family of the graph IR; registered by this pack's StartupModule, since core does not link PCG. */
class FMcpPCGGraphIrAdapter final : public IMcpGraphIrAdapter
{
public:
	virtual FString Family() const override { return TEXT("pcg"); }
	virtual bool CanRead(const UObject& Asset) const override;
	virtual bool Export(UObject& Asset, FMcpIrDocument& Out, FString& OutError) const override;
	virtual bool Apply(UObject& Asset, const TArray<FMcpIrOp>& Ops, FMcpIrApplyResult& Out) const override;

private:
	bool ApplyOne(UPCGGraph& Graph, const FMcpIrOp& Op, FMcpIrApplyResult& Result) const;
};
#endif
