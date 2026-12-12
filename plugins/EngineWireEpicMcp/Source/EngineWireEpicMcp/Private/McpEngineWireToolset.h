// Copyright (c) 2025 EngineWire Contributors
//
// EngineWire as a toolset of Epic's Toolset Registry: one tool, EngineWire.unreal, with the 'unreal' gateway's own
// contract (search, describe, execute, configure). A call is sent to this editor's EngineWire /mcp over loopback as a
// 2026-07-28 tools/call carrying the configured profile's token, so it passes the same gate as any client of /mcp:
// that profile's scopes, path and project limits, rate limits, consent and receipts. Epic's server is one more client.

#pragma once

#include "CoreMinimal.h"

#if MCP_EPIC_HAS_TOOLSET_REGISTRY
#include "ToolsetRegistry/Toolset.h"

namespace UE::ToolsetRegistry
{
class FToolsetRegistry;
}

class FMcpEngineWireToolset final : public UE::ToolsetRegistry::FToolset
{
public:
#if MCP_EPIC_HAS_TOOLSET_JSON_SCHEMA
	using FSchema = UE::ToolsetRegistry::FToolsetJsonSchema;
#else
	using FSchema = FString;
#endif

	/** The registry the editor's toolsets live in, or null while there is none (its module unloaded, or the editor
	 *  not started where an editor subsystem holds it). */
	static UE::ToolsetRegistry::FToolsetRegistry* LiveRegistry();

	virtual FString GetToolsetName() const override;
	virtual FString GetToolsetVersion() const override;
	virtual FString GetToolsetDescription() const override;

	/** The token of the profile UEngineWireSettings::EpicMcpToolsetProfile names; empty, with OutReason, when there is
	 *  none to run under (no profile set, no such profile, or a profile without a token). Read at each call, so a
	 *  rotated or narrowed token takes effect on the next one. */
	static FString ResolveProfileToken(FString& OutReason);

	/** The tool result EngineWire's /mcp answered (a JSON-RPC response, as JSON or as the SSE stream that carried it),
	 *  as a toolset answers: the structured content serialized, else the text content; an error with the text when the
	 *  call failed. Exposed for the automation test. */
	static TValueOrError<FString, FString> ReadToolResponse(const FString& Body, const FString& ContentType);

protected:
#if MCP_EPIC_HAS_TOOL_CALL_CONTEXT
	/** The call's context (its id, cancellation, undo capture) is not used: the call runs as a request to EngineWire's
	 *  own /mcp, which keeps its own receipt and undo, and answers a call still running at 27 s with its task's receipt. */
	virtual TFuture<TValueOrError<FString, FString>> ExecuteToolInternal(const FString& ToolName, const FString& JsonInput,
		UE::ToolsetRegistry::FToolCallContext Context) override;
#else
	virtual TFuture<TValueOrError<FString, FString>> ExecuteToolInternal(const FString& ToolName, const FString& JsonInput) override;
#endif
	virtual FSchema GetJsonSchemaInternal() const override;
};
#endif
