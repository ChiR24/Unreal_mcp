#pragma once

#include "CoreMinimal.h"

class UObject;

// Deleting an Input Action means its key mappings go with it (McpDeletedInputMappings.cpp): every loaded Input Mapping
// Context outside the objects being deleted has its mappings of those actions removed before the delete (a context kept
// across many Blueprints, a project's one default context, would otherwise keep mappings whose action the force delete
// nulled, for good). Each context's mappings are kept as they were until McpSettleMappingsOfDeleted runs after the
// delete: a mapping whose action was not deleted after all (the delete failed) is put back where it was, and a context
// that lost mappings for good is saved.
// Returns the mappings removed.
ENGINEWIRE_API int32 McpRemoveMappingsOfDeleted(const TArray<UObject*>& BatchObjects);

// After the delete that McpRemoveMappingsOfDeleted prepared: puts back the mappings of every action still there, in
// their order, and saves the contexts that lost mappings. Returns the mappings put back.
ENGINEWIRE_API int32 McpSettleMappingsOfDeleted();
