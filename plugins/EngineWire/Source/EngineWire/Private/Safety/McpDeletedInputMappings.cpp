// Copyright (c) 2025 EngineWire Contributors
#include "Safety/McpDeletedInputMappings.h"

#include "InputAction.h"
#include "InputMappingContext.h"
#include "Safety/McpSafeOperationsLog.h"
#include "UObject/Package.h"
#include "UObject/UObjectIterator.h"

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
        TArray<TPair<const UInputAction*, FKey>> Gone;
        for (const FEnhancedActionKeyMapping& Mapping : Context->GetMappings())
        {
            if (Mapping.Action && Going.Contains(Mapping.Action->GetOutermost())) Gone.Emplace(Mapping.Action, Mapping.Key);
        }
        if (Gone.Num() == 0) continue;
        Context->Modify();
        for (const TPair<const UInputAction*, FKey>& Each : Gone) Context->UnmapKey(Each.Key, Each.Value);
        Removed += Gone.Num();
        UE_LOG(LogMcpSafeOperations, Log, TEXT("McpRemoveMappingsOfDeleted: removed %d mapping(s) of deleted actions from '%s'"), Gone.Num(), *Context->GetPathName());
    }
    return Removed;
}
