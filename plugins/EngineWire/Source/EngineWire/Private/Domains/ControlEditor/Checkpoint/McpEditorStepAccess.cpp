#include "Domains/ControlEditor/Checkpoint/McpEditorCheckpoint.h"

#include "Core/Requests/McpUndoLedger.h"
#include "Editor/Transactor.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "UObject/Package.h"

namespace McpEditorCheckpoint
{
EStepAccess StepAccess(const FTransaction* Step)
{
    const FMcpCapabilityPrincipal* Caller = McpCapabilityPrincipal::ActiveRequestPrincipal();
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
    // Whether any lies outside, never how many: that number counts another team's objects.
    const bool bOutside = Objects.ContainsByPredicate([](const UObject* Object)
    {
        return Object && Object->GetOutermost() != GetTransientPackage() && !McpCapabilityPrincipal::ActiveRequestPermitsObject(Object);
    });
    return bOutside ? EStepAccess::Outside : EStepAccess::Allowed;
}
} // namespace McpEditorCheckpoint
