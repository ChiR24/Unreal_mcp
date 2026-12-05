#pragma once

#include "CoreMinimal.h"

class UObject;

// Deleting an Input Action means its key mappings go with it (McpDeletedInputMappings.cpp): every loaded Input Mapping
// Context outside the objects being deleted has its mappings of those actions removed, and is marked dirty. A context
// kept across many Blueprints (a project's one default context) would otherwise keep mappings whose action the force
// delete nulled, for good.
// Returns the mappings removed.
ENGINEWIRE_API int32 McpRemoveMappingsOfDeleted(const TArray<UObject*>& BatchObjects);
