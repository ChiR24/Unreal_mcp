#include "Domains/ControlEditor/Checkpoint/McpEditorCheckpoint.h"

#include "Core/Requests/McpUndoLedger.h"
#include "Editor/Transactor.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "UObject/Package.h"

namespace McpEditorCheckpoint
{
EStepAccess StepAccess(const FTransaction* Step, int32* OutOutside)
{
    const FMcpCapabilityPrincipal* Caller = McpCapabilityPrincipal::ActiveRequestPrincipal();
    if (OutOutside)
    {
        *OutOutside = 0;
    }
    if (!Step || !Caller || !Caller->IsPathRestricted())
    {
        return EStepAccess::Allowed;
    }
    // Who made it, before what it holds: another caller's step is not looked into, so nothing of it is said.
    if (!McpUndoLedger::IsCallersStep(Step->GetContext().TransactionId, McpCapabilityPrincipal::CallOwner(*Caller)))
    {
        return EStepAccess::NotCallers;
    }
    TArray<UObject*> Objects;
    Step->GetTransactionObjects(Objects);
    int32 Outside = 0;
    for (const UObject* Object : Objects)
    {
        Outside += Object && Object->GetOutermost() != GetTransientPackage() && !McpCapabilityPrincipal::ActiveRequestPermitsObject(Object) ? 1 : 0;
    }
    if (OutOutside)
    {
        *OutOutside = Outside;
    }
    return Outside > 0 ? EStepAccess::Outside : EStepAccess::Allowed;
}
} // namespace McpEditorCheckpoint
