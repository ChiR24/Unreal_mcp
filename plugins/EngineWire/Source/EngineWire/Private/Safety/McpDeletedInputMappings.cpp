// Copyright (c) 2025 EngineWire Contributors
#include "Safety/McpDeletedInputMappings.h"

#include "InputAction.h"
#include "InputMappingContext.h"
#include "InputModifiers.h"
#include "InputTriggers.h"
#include "Safety/McpSafeOperationsAssetSave.h"
#include "Safety/McpSafeOperationsLog.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectIterator.h"

namespace
{
// A context whose mappings of deleted actions were removed: its mappings before, which of them went, and the actions
// held weakly (a deleted one is gone after the delete) with each mapping's triggers and modifiers held strongly (they
// are the context's subobjects, and a garbage collection in the delete would take them while no mapping refers to them).
struct FPending
{
	TWeakObjectPtr<UInputMappingContext> Context;
	TArray<FEnhancedActionKeyMapping> Before;
	TArray<TWeakObjectPtr<const UInputAction>> Actions;
	TSet<int32> Removed;
	TArray<TSharedPtr<TStrongObjectPtr<UObject>>> Held;
};
TArray<FPending> GPending;

void Rebuild(UInputMappingContext& Context, const FPending& Pending, TFunctionRef<bool(int32)> Keep)
{
	Context.UnmapAll();
	for (int32 Index = 0; Index < Pending.Before.Num(); ++Index)
	{
		if (Keep(Index))
		{
			Context.MapKey(static_cast<const UInputAction*>(Pending.Before[Index].Action), Pending.Before[Index].Key) = Pending.Before[Index];
		}
	}
}
} // namespace

int32 McpRemoveMappingsOfDeleted(const TArray<UObject*>& BatchObjects)
{
	// The packages going: an action in one of them, or any object of one, is deleted with it.
	TSet<const UPackage*> Going;
	for (const UObject* Object : BatchObjects)
	{
		if (Object) Going.Add(Object->GetOutermost());
	}
	int32 Removed = 0;
	for (TObjectIterator<UInputMappingContext> It; It; ++It)
	{
		UInputMappingContext* Context = *It;
		if (!Context || Going.Contains(Context->GetOutermost()) || Context->HasAnyFlags(RF_ClassDefaultObject)) continue;
		FPending Pending;
		Pending.Context = Context;
		Pending.Before = Context->GetMappings();
		for (int32 Index = 0; Index < Pending.Before.Num(); ++Index)
		{
			const FEnhancedActionKeyMapping& Mapping = Pending.Before[Index];
			Pending.Actions.Add(static_cast<const UInputAction*>(Mapping.Action));
			if (Mapping.Action && Going.Contains(Mapping.Action->GetOutermost())) Pending.Removed.Add(Index);
			for (UInputTrigger* Sub : Mapping.Triggers) Pending.Held.Add(MakeShared<TStrongObjectPtr<UObject>>(Sub));
			for (UInputModifier* Sub : Mapping.Modifiers) Pending.Held.Add(MakeShared<TStrongObjectPtr<UObject>>(Sub));
		}
		if (Pending.Removed.Num() == 0) continue;
		// Rebuilt without the deleted actions' mappings, so the others keep their order (UnmapKey swaps the last one in).
		Context->Modify();
		Rebuild(*Context, Pending, [&Pending](int32 Index) { return !Pending.Removed.Contains(Index); });
		Removed += Pending.Removed.Num();
		UE_LOG(LogMcpSafeOperations, Log, TEXT("McpRemoveMappingsOfDeleted: removed %d mapping(s) of deleted actions from '%s'"), Pending.Removed.Num(), *Context->GetPathName());
		GPending.Add(MoveTemp(Pending));
	}
	return Removed;
}

int32 McpSettleMappingsOfDeleted()
{
	int32 PutBack = 0;
	TArray<FPending> Pending = MoveTemp(GPending);
	GPending.Reset();
	for (const FPending& Each : Pending)
	{
		UInputMappingContext* Context = Each.Context.Get();
		if (!Context) continue;
		int32 Back = 0;
		for (const int32 Index : Each.Removed)
		{
			Back += Each.Actions[Index].IsValid() ? 1 : 0;
		}
		if (Back > 0)
		{
			// The delete left these actions: their mappings go back where they were.
			Rebuild(*Context, Each, [&Each](int32 Index) { return !Each.Removed.Contains(Index) || Each.Actions[Index].IsValid(); });
			PutBack += Back;
			UE_LOG(LogMcpSafeOperations, Log, TEXT("McpSettleMappingsOfDeleted: put back %d mapping(s) in '%s' whose action was not deleted"), Back, *Context->GetPathName());
		}
		if (Back < Each.Removed.Num())
		{
			McpSafeOperations::McpSafeAssetSave(Context);  // it lost mappings for good: saved, so the change is not left only in memory
		}
	}
	return PutBack;
}
