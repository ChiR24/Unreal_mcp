#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

struct FMcpCapabilityPrincipal;

class FMcpToolRegistry;

/**
 * Manages MCP tool visibility at runtime.
 */
class FMcpDynamicToolManager
{
public:
	/** Initialize from the tool registry. */
	void Initialize(const FMcpToolRegistry& Registry, bool bLoadAllTools = false);

	/** Check if a tool is enabled (tool AND category must be enabled). */
	bool IsToolEnabled(const FString& ToolName) const;

	/** Dispatch a manage_tools action. Returns JSON result for the response. Caller is the session's principal: the
	 *  consent windows a caller held to paths sees and closes are its own. */
	TSharedPtr<FJsonObject> HandleAction(const FString& Action,
		const TSharedPtr<FJsonObject>& Args, const FMcpCapabilityPrincipal* Caller = nullptr);

private:
	struct FToolState
	{
		FString Name;
		FString Category;
		bool bEnabled = true;
	};

	struct FCategoryState
	{
		FString Name;
		bool bEnabled = true;
	};

	TMap<FString, FToolState> ToolStates;
	TMap<FString, FCategoryState> CategoryStates;

	/** Snapshot of initial enabled state from Initialize(), keyed by tool name. */
	TMap<FString, bool> InitialToolEnabled;
	TMap<FString, bool> InitialCategoryEnabled;

	/**
	 * Protects ToolStates, CategoryStates, InitialToolEnabled,
	 * InitialCategoryEnabled and CatalogStateRevision.
	 */
	mutable FCriticalSection StateMutex;

	/**
	 * Process-local count of effective visibility mutations, reported by
	 * get_status. Runtime state, not the generated catalog's content revision.
	 */
	uint64 CatalogStateRevision = 0;

	/** Lock-free impl — caller must hold StateMutex. */
	bool IsToolEnabled_NoLock(const FString& ToolName) const;

	// Actions
	TSharedPtr<FJsonObject> ListTools();
	TSharedPtr<FJsonObject> ListCategories();
	/** Categories with their tool counts, counted on read. */
	TArray<TSharedPtr<FJsonValue>> DescribeCategories_NoLock() const;
	TSharedPtr<FJsonObject> EnableTools(const TArray<FString>& ToolNames, bool& bOutChanged);
	TSharedPtr<FJsonObject> DisableTools(const TArray<FString>& ToolNames, bool& bOutChanged);
	TSharedPtr<FJsonObject> EnableCategory(const FString& Category, bool& bOutChanged);
	TSharedPtr<FJsonObject> DisableCategory(const FString& Category, bool& bOutChanged);
	TSharedPtr<FJsonObject> GetStatus();
	TSharedPtr<FJsonObject> Reset(bool& bOutChanged);

	static bool IsProtectedTool(const FString& Name);
	static bool IsProtectedCategory(const FString& Name);
};
