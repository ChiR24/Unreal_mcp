#include "Domains/NiagaraAuthoring/McpNiagaraContext.h"

#include "ViewModels/NiagaraSystemViewModel.h"
#include "NiagaraSystemEditorData.h"
#include "ViewModels/NiagaraEmitterHandleViewModel.h"
#include "ViewModels/Stack/NiagaraStackViewModel.h"
#include "ViewModels/Stack/NiagaraStackEntry.h"
#include "NiagaraDataInterface.h"
#include "UObject/UObjectHash.h"

namespace McpNiagaraAuthoringHandlers
{
// Recursively collect Error/Warning issues from a Niagara stack-entry tree. These are the same
// issues the Niagara editor surfaces in the stack panel (unmet module dependencies, deprecated
// modules, compile failures), so harvesting them is the authoritative "is this system broken?".
static void CollectStackIssues(UNiagaraStackEntry* Entry, TArray<TSharedPtr<FJsonValue>>& Errors, TArray<TSharedPtr<FJsonValue>>& Warnings)
{
    if (!Entry)
    {
        return;
    }
    for (const UNiagaraStackEntry::FStackIssue& Issue : Entry->GetIssues())
    {
        // Which entry, what is wrong and the editor's own fixes: "The module has unmet dependencies." alone named
        // neither the module nor the dependency.
        const FString Short = Issue.GetShortDescription().ToString();
        // The engine's text breaks lines and pads with spaces; one line reads cleanly in a reply.
        FString Long = Issue.GetLongDescription().ToString().Replace(TEXT("\r"), TEXT(" ")).Replace(TEXT("\n"), TEXT(" "));
        while (Long.ReplaceInline(TEXT("  "), TEXT(" ")) > 0)
        {
        }
        Long.TrimStartAndEndInline();
        FString Message = Entry->GetDisplayName().ToString() + TEXT(": ") + Short;
        if (!Long.IsEmpty() && Long != Short)
        {
            Message += TEXT(" ") + Long;
        }
        for (const UNiagaraStackEntry::FStackIssueFix& Fix : Issue.GetFixes())
        {
            Message += TEXT(" Fix: ") + Fix.GetDescription().ToString() + TEXT(".");
        }
        if (Issue.GetSeverity() == EStackIssueSeverity::Error)
        {
            Errors.Add(MakeShared<FJsonValueString>(Message));
        }
        else if (Issue.GetSeverity() == EStackIssueSeverity::Warning)
        {
            Warnings.Add(MakeShared<FJsonValueString>(Message));
        }
    }
    TArray<UNiagaraStackEntry*> Children;
    Entry->GetUnfilteredChildren(Children);
    for (UNiagaraStackEntry* Child : Children)
    {
        CollectStackIssues(Child, Errors, Warnings);
    }
}

// On engines whose data interface feedback walks the system with Equals (MCP_HAS_NIAGARA_DI_FEEDBACK_EQUALS_WALK), the
// Equals of these classes CastChecks the other data interface and asserts when it is of another class, which the stack
// refresh below reaches through the feedback of any other data interface. Returns those that would, named.
static TArray<FString> FeedbackWalkAsserts(UNiagaraSystem& System)
{
    TArray<FString> Named;
#if MCP_HAS_NIAGARA_DI_FEEDBACK_EQUALS_WALK
    TArray<UObject*> Objects;
    GetObjectsWithOuter(&System, Objects, MCP_GET_OBJECTS_NESTED);
    TSet<const UClass*> Classes;
    for (const UObject* Each : Objects)
    {
        if (Each->IsA<UNiagaraDataInterface>() && !Each->HasAnyFlags(RF_ClassDefaultObject))
        {
            Classes.Add(Each->GetClass());
        }
    }
    for (const UClass* Each : Classes)
    {
        const FName Name = Each->GetFName();
        if (Classes.Num() > 1 && (Name == TEXT("NiagaraDataInterfaceAudioSpectrum") || Name == TEXT("NiagaraDataInterfaceAudioSubmix") || Name == TEXT("NiagaraDataInterfaceWater")))
        {
            Named.Add(Each->GetName());
        }
    }
#endif
    return Named;
}

// Shared by validate_niagara_system and the add_*_module responses, so an add
// call reports the very same "The module has unmet dependencies" the validator would.
//
// An earlier attempt that inspected each script's ENiagaraScriptCompileStatus missed the common
// failures ("unmet dependencies", deprecated modules) because those are *stack issues*, not VM
// compile-status errors.
//
// We build a throwaway view model in FULL (non-data-processing) mode and let it refresh the
// system + emitter stacks, then collect every Error/Warning stack issue. Full mode is REQUIRED:
// UNiagaraStackModuleItem::RefreshIssues() early-outs to an empty issue list whenever the owning
// system view model GetIsForDataProcessingOnly() is true (NiagaraStackModuleItem.cpp ~L967), so a
// data-processing-only VM can never surface per-module errors - including the dependency check
// that produces "The module has unmet dependencies." We keep the heavy bits off: bCanSimulate is
// false (so SetupPreviewComponentAndInstance() creates no preview UNiagaraComponent) and
// bCanAutoCompile/bCompileForEdit are false. SetupSequencer() still runs but only builds a
// detached transient Sequencer (the same construction the Niagara asset editor performs).
//
// We can't reuse an already-open editor's view model: TNiagaraViewModelManager's lookup
// references a static member not exported to other modules, and FNiagaraSystemToolkit lives in
// NiagaraEditor/Private. So we always spin our own VM. We deliberately do NOT call the unexported
// Cleanup(); letting the shared pointer drop runs ~FNiagaraSystemViewModel -> Cleanup() for us.
void CollectNiagaraSystemStackIssues(
    UNiagaraSystem* System,
    TArray<TSharedPtr<FJsonValue>>& OutErrors,
    TArray<TSharedPtr<FJsonValue>>& OutWarnings)
{
    if (!System)
    {
        return;
    }
    const TArray<FString> Asserting = FeedbackWalkAsserts(*System);
    if (Asserting.Num() > 0)
    {
        OutWarnings.Add(MakeShared<FJsonValueString>(FString::Printf(TEXT("Stack issues were not collected: this engine's data interface feedback compares every data interface of the system with Equals, and %s's Equals asserts on a data interface of another class (engine bug, fixed in later engines). The system itself is unchanged; open it in the Niagara editor only after removing that data interface or the others, or on a later engine."), *FString::Join(Asserting, TEXT(", ")))));
        return;
    }
    TSharedRef<FNiagaraSystemViewModel> SystemViewModel = MakeShared<FNiagaraSystemViewModel>();
    {
        FNiagaraSystemViewModelOptions Options;
        Options.bCanAutoCompile = false;
        Options.bCanModifyEmittersFromTimeline = false;
        Options.bCanSimulate = false;
        // bCompileForEdit landed in 5.6; it is absent on 5.5 (measured 2026-08-04). We set it FALSE,
        // and on 5.5 the concept simply does not exist -- skipping the assignment is the same
        // behavior, not a degradation.
#if MCP_HAS_NIAGARA_SYSTEM_VIEW_MODEL_COMPILE_FOR_EDIT
        Options.bCompileForEdit = false;
#endif
        Options.bIsForDataProcessingOnly = false;
        Options.EditMode = ENiagaraSystemViewModelEditMode::SystemAsset;
        // Initialize() -> RefreshAll() subscribes to the Niagara message manager keyed by this GUID;
        // it asserts on an empty key (NiagaraMessageManager.cpp: "Tried to subscribe to an asset
        // without a set asset key"). A throwaway unique key is fine - we never route messages, and the
        // view model's destructor (~FNiagaraSystemViewModel -> Cleanup()) tears the subscription down.
        Options.MessageLogGuid = FGuid::NewGuid();
        SystemViewModel->Initialize(*System, Options);
    }

    // Initialize() already RefreshAll()'d the stacks, but harvest defensively by refreshing each
    // root's children before walking it, so the per-module issues (the dependency check included)
    // are guaranteed current.
    auto RefreshAndCollect = [&OutErrors, &OutWarnings](UNiagaraStackViewModel* Stack)
    {
        if (!Stack)
        {
            return;
        }
        if (UNiagaraStackEntry* Root = Stack->GetRootEntry())
        {
            Root->RefreshChildren();
            CollectStackIssues(Root, OutErrors, OutWarnings);
        }
    };
    RefreshAndCollect(SystemViewModel->GetSystemStackViewModel());
    for (const TSharedRef<FNiagaraEmitterHandleViewModel>& EmitterHandleViewModel : SystemViewModel->GetEmitterHandleViewModels())
    {
        RefreshAndCollect(EmitterHandleViewModel->GetEmitterStackViewModel());
    }
#if MCP_HAS_NIAGARA_USER_PARAMETERS_HIERARCHY
    // The view model's destructor finalizes its user parameters hierarchy only while the view model can still be
    // pinned, which it no longer can there: the hierarchy's handlers stayed on the system, and the next user parameter
    // added called into a dead view model (checkf, "System view model destroyed before user parameters hierarchy view
    // model"). They are removed here while the view model is alive.
    if (const void* Hierarchy = SystemViewModel->GetUserParametersHierarchyViewModel())
    {
        System->GetExposedParameters().RemoveAllOnChangedHandlers(Hierarchy);
        if (UNiagaraSystemEditorData* EditorData = Cast<UNiagaraSystemEditorData>(System->GetEditorData()))
        {
            EditorData->OnUserParameterScriptVariablesSynced().RemoveAll(Hierarchy);
        }
    }
#endif
}
}
