#include "Domains/NiagaraAuthoring/McpNiagaraContext.h"
#include "Domains/NiagaraAuthoring/Assets/McpNiagaraCreatePackage.h"
#include "Domains/NiagaraAuthoring/Assets/McpNiagaraEmitterName.h"
#include "Domains/NiagaraAuthoring/Assets/McpNiagaraNewSystem.h"

namespace McpNiagaraAuthoringHandlers
{
// The package a new system or emitter goes in: its name given, its path checked, nothing there yet. Null once the
// refusal is sent.
UPackage* NewNiagaraAssetPackage(FActionContext& Context)
{
    if (Context.Name.IsEmpty())
    {
        Context.SendError(TEXT("Missing 'name' parameter."), TEXT("INVALID_ARGUMENT"));
        return nullptr;
    }
    FString PathError;
    const FString PackageName = McpNiagaraCreatePackageName(Context.Path, Context.Name, PathError);
    if (PackageName.IsEmpty())
    {
        Context.SendError(PathError, TEXT("INVALID_ARGUMENT"));
        return nullptr;
    }
    // CreatePackage hands back a package already there, and NewObject under a taken name rebuilt the asset in place
    // (a system's emitters gone) or, for another class, stopped the editor with a fatal error: refuse it instead.
    FString CreateError, CreateCode;
    UPackage* Package = McpCreatePackageForNewAsset(PackageName, CreateError, CreateCode);
    if (!Package)
    {
        Context.SendError(CreateError, CreateCode);
        return nullptr;
    }
    Context.NewPackageName = PackageName;
    return Package;
}

static bool CreateNiagaraSystem(FActionContext& Context)
{
    UPackage* Package = NewNiagaraAssetPackage(Context);
    if (!Package)
    {
        return true;
    }
    UNiagaraSystem* NewSystem = McpNewNiagaraSystem(*Package, FName(*Context.Name));
    if (!NewSystem)
    {
        Context.SendError(TEXT("The editor's Niagara module could not make a system."), TEXT("CREATE_FAILED"));
        return true;
    }
    FAssetRegistryModule::AssetCreated(NewSystem);
    // save false leaves nothing on disk by design.
    if (Context.bSave && !McpSafeAssetSave(NewSystem))
    {
        Context.SendError(TEXT("Created system package does not exist on disk."), TEXT("CREATE_FAILED"));
        return true;
    }
    McpHandlerUtils::AddVerification(Context.Result, NewSystem);
    Context.Result->SetStringField(TEXT("systemPath"), NewSystem->GetPathName());
    Context.Result->SetStringField(TEXT("message"), FString::Printf(TEXT("Created Niagara System: %s"), *Context.Name));
    Context.SendSuccess(true, TEXT("System created."));
    return true;
}

static bool CreateNiagaraEmitter(FActionContext& Context)
{
    UPackage* Package = NewNiagaraAssetPackage(Context);
    if (!Package)
    {
        return true;
    }
    const EObjectFlags EmitterFlags = RF_Public | RF_Standalone | RF_Transactional;
#if !MCP_HAS_NIAGARA_INITIALIZE_EMITTER_EXPORTED
    // Where InitializeEmitter is not exported (5.1, 5.2) or not there (5.0), go through the factory: its virtual
    // FactoryCreateNew makes the emitter with its default modules and renderers inside NiagaraEditor. NewObject alone
    // made an emitter with no script source.
    FModuleManager::Get().LoadModule(TEXT("NiagaraEditor"));
    UNiagaraEmitterFactoryNew* Factory = NewObject<UNiagaraEmitterFactoryNew>();
    Factory->bAddDefaultModulesAndRenderersToEmptyEmitter = true;
    UNiagaraEmitter* NewEmitter = Cast<UNiagaraEmitter>(static_cast<UFactory*>(Factory)->FactoryCreateNew(
        UNiagaraEmitter::StaticClass(), Package, FName(*Context.Name), EmitterFlags, nullptr, GWarn));
    if (NewEmitter) { McpNameNewEmitterAsset(*NewEmitter); }
#else
    UNiagaraEmitter* NewEmitter = NewObject<UNiagaraEmitter>(Package, FName(*Context.Name), EmitterFlags);
#endif
    if (!NewEmitter)
    {
        Context.SendError(TEXT("Failed to create Niagara Emitter."), TEXT("CREATE_FAILED"));
        return true;
    }
#if MCP_HAS_NIAGARA_INITIALIZE_EMITTER_EXPORTED
    FModuleManager::Get().LoadModule(TEXT("NiagaraEditor"));
    UNiagaraEmitterFactoryNew::InitializeEmitter(NewEmitter, true);
    McpNameNewEmitterAsset(*NewEmitter);
#endif
    FAssetRegistryModule::AssetCreated(NewEmitter);
    if (Context.bSave && !McpSafeAssetSave(NewEmitter))
    {
        Context.SendError(TEXT("Created emitter package does not exist on disk."), TEXT("CREATE_FAILED"));
        return true;
    }
    McpHandlerUtils::AddVerification(Context.Result, NewEmitter);
    Context.Result->SetStringField(TEXT("message"), FString::Printf(TEXT("Created Niagara Emitter: %s"), *Context.Name));
    Context.SendSuccess(true, TEXT("Emitter created."));
    return true;
}

static bool AddEmitterToSystem(FActionContext& Context)
{
    if (Context.Payload->HasField(TEXT("sourceSystemPath")))
    {
        return CopyEmitterFromSystem(Context);
    }
    // Naming both fields when only one is absent sends the caller looking at the
    // one they already supplied. Name the missing one, and say what emitterPath
    // is for: this instances an EXISTING emitter asset, it does not create one.
    if (Context.SystemPath.IsEmpty() || Context.EmitterPath.IsEmpty())
    {
        const bool bNoSystem = Context.SystemPath.IsEmpty();
        const bool bNoEmitter = Context.EmitterPath.IsEmpty();
        FString Missing;
        if (bNoSystem && bNoEmitter) { Missing = TEXT("'systemPath' and 'emitterPath'"); }
        else if (bNoSystem) { Missing = TEXT("'systemPath'"); }
        else { Missing = TEXT("'emitterPath'"); }
        Context.SendError(
            FString::Printf(TEXT("Missing %s. add_emitter instances an existing Niagara emitter "
                                 "asset into a system: emitterPath must point at a UNiagaraEmitter "
                                 "asset (create one with create_effect kind=niagara_emitter), or "
                                 "sourceSystemPath + sourceEmitterName copy another system's emitter."),
                            *Missing),
            TEXT("INVALID_ARGUMENT"));
        return true;
    }
    UNiagaraSystem* System = LoadSystemOrError(Context);
    if (!System) return true;
    UNiagaraEmitter* Emitter = LoadObject<UNiagaraEmitter>(nullptr, *Context.EmitterPath);
    if (!IsValid(Emitter))
    {
        Context.SendError(TEXT("Could not load Niagara Emitter."), TEXT("ASSET_NOT_FOUND"));
        return true;
    }
    FString AddedEmitterName;
#if MCP_HAS_NIAGARA_VERSIONED_EMITTER
    FModuleManager::Get().LoadModule(TEXT("NiagaraEditor"));
    Emitter->CheckVersionDataAvailable();
    const FGuid EmitterVersion = Emitter->GetExposedVersion().VersionGuid;
    FVersionedNiagaraEmitterData* EmitterData = Emitter->GetEmitterData(EmitterVersion);
#else
    UNiagaraEmitter* EmitterData = Emitter;
#endif
    if (!HasEmitterSources(EmitterData))
    {
        Context.SendError(TEXT("Emitter graph source is not initialized or a script it calls has no source."), TEXT("NIAGARA_EMITTER_INIT_FAILED"));
        return true;
    }
    System->Modify();
#if MCP_HAS_NIAGARA_VERSIONED_EMITTER
    const FGuid NewEmitterHandleId = FNiagaraEditorUtilities::AddEmitterToSystem(*System, *Emitter, EmitterVersion, false);
    FNiagaraEmitterHandle* AddedHandle = nullptr;
    for (const FNiagaraEmitterHandle& Handle : System->GetEmitterHandles())
    {
        if (Handle.GetId() == NewEmitterHandleId)
        {
            AddedHandle = const_cast<FNiagaraEmitterHandle*>(&Handle);
            break;
        }
    }
    if (!AddedHandle)
    {
        Context.SendError(TEXT("Failed to add emitter to Niagara system."), TEXT("CREATE_FAILED"));
        return true;
    }
    // Honor a caller-supplied 'emitterName' for the handle. Upstream derives the handle name
    // from the source emitter asset, silently ignoring the requested name; renaming here also
    // keeps the handle name consistent with the 'emitterName' that module actions resolve
    // against.
    if (!Context.EmitterName.IsEmpty())
    {
        AddedHandle->SetName(FName(*Context.EmitterName), *System);
    }
    AddedEmitterName = AddedHandle->GetName().ToString();
#else
    // The new emitter is an object of that name in the system: a name already there made NewObject replace that emitter,
    // so two handles shared one emitter and its scripts, and the next compile left one script's DDC task without a
    // request (DerivedDataCache asserted AsyncTask). The name is made unique, as the editor's add does.
    TSet<FName> Taken;
    for (const FNiagaraEmitterHandle& Each : System->GetEmitterHandles())
    {
        Taken.Add(Each.GetName());
    }
    FName Wanted = FNiagaraUtilities::GetUniqueName(Context.EmitterName.IsEmpty() ? FName(*Emitter->GetName()) : FName(*Context.EmitterName), Taken);
    while (StaticFindObjectFast(nullptr, System, Wanted))
    {
        Taken.Add(Wanted);
        Wanted = FNiagaraUtilities::GetUniqueName(Wanted, Taken);
    }
    AddedEmitterName = System->AddEmitterHandle(*Emitter, Wanted).GetName().ToString();
#endif
    // The engine's add leaves the system uncompiled: MarkDirtyAndVerify compiles it, as for the other stack edits.
    MarkDirtyAndVerify(Context, System);
    Context.Result->SetStringField(TEXT("emitterName"), AddedEmitterName);
    Context.Result->SetStringField(TEXT("message"), FString::Printf(TEXT("Added emitter '%s' to system."), *AddedEmitterName));
    Context.SendSuccess(true, TEXT("Emitter added to system."));
    return true;
}

static bool SetEmitterProperties(FActionContext& Context)
{
    UNiagaraSystem* System = nullptr;
    FNiagaraEmitterHandle* Handle = nullptr;
    if (!LoadSystemAndEmitter(Context, System, Handle))
    {
        return true;
    }
    // enabled turns the emitter on or off; moduleEnabled {Module: bool} turns stack modules on or off by the names
    // get_niagara_info lists, so a template module that fights the values set (a size-over-life curve, wind) can go.
    // Any other key used to be ignored under an "updated" reply.
    const TSharedPtr<FJsonObject>* PropsObj = nullptr;
    const TSharedPtr<FJsonObject>* ModulesObj = nullptr;
    bool bEnabled = false;
    const bool bHasProps = Context.Payload->TryGetObjectField(TEXT("emitterProperties"), PropsObj) && PropsObj->IsValid();
    const bool bHasEnabled = bHasProps && (*PropsObj)->TryGetBoolField(TEXT("enabled"), bEnabled);
    const bool bHasModules = bHasProps && (*PropsObj)->TryGetObjectField(TEXT("moduleEnabled"), ModulesObj) && ModulesObj->IsValid();
    if ((!bHasEnabled && !bHasModules) || (*PropsObj)->Values.Num() != int32(bHasEnabled) + int32(bHasModules))
    {
        Context.SendError(TEXT("emitterProperties takes enabled (a boolean) and/or moduleEnabled ({ModuleName: boolean}, names as get_niagara_info lists them). Set module inputs with set_parameter_value."), TEXT("UNSUPPORTED_PROPERTY"));
        return true;
    }
    UNiagaraScriptSource* Source = bHasModules ? GetEmitterScriptSource(Handle) : nullptr;
    UNiagaraGraph* Graph = Source ? Source->NodeGraph : nullptr;
    TArray<FString> Missing;
    TArray<TPair<UNiagaraNodeFunctionCall*, bool>> Switches;
    if (bHasModules)
    {
        for (const auto& Pair : (*ModulesObj)->Values)
        {
            const FString ModuleName(*Pair.Key);
            bool bOn = true;
            int32 Matched = 0;
            if (Graph && Pair.Value.IsValid() && Pair.Value->TryGetBool(bOn))
            {
                for (UEdGraphNode* GraphNode : Graph->Nodes)
                {
                    UNiagaraNodeFunctionCall* Module = Cast<UNiagaraNodeFunctionCall>(GraphNode);
                    if (Module && Module->GetCalledUsage() == ENiagaraScriptUsage::Module &&
                        Module->GetFunctionName().Equals(ModuleName, ESearchCase::IgnoreCase))
                    {
                        Switches.Emplace(Module, bOn);
                        ++Matched;
                    }
                }
            }
            if (Matched == 0)
            {
                Missing.Add(ModuleName);
            }
        }
    }
    if (Missing.Num() > 0)
    {
        Context.SendError(FString::Printf(TEXT("No module named %s on emitter '%s' (or its value is not a boolean); get_niagara_info lists each emitter's modules."), *FString::Join(Missing, TEXT(", ")), *Context.EmitterName), TEXT("MODULE_NOT_FOUND"));
        return true;
    }
    // Switched only once every name matched: a refusal left the ones found switched, uncompiled and clean.
    for (const TPair<UNiagaraNodeFunctionCall*, bool>& Switch : Switches)
    {
        Switch.Key->Modify();
        Switch.Key->SetEnabledState(Switch.Value ? ENodeEnabledState::Enabled : ENodeEnabledState::Disabled, false);
        Switch.Key->MarkNodeRequiresSynchronization(TEXT("Module enabled state changed"), true);
    }
    if (bHasEnabled)
    {
        Handle->SetIsEnabled(bEnabled, *System, false);
    }
    MarkDirtyAndVerify(Context, System); // compiles the system: a module switched runs only once it is
    Context.Result->SetStringField(TEXT("message"), FString::Printf(TEXT("Updated properties for emitter '%s'."), *Context.EmitterName));
    Context.SendSuccess(true, TEXT("Emitter properties updated."));
    return true;
}

bool HandleSystemEmitterAction(FActionContext& Context, const FString& SubAction)
{
    if (SubAction == TEXT("create_niagara_system")) return CreateNiagaraSystem(Context);
    if (SubAction == TEXT("create_niagara_emitter")) return CreateNiagaraEmitter(Context);
    if (SubAction == TEXT("create_niagara_hlsl_module")) return CreateNiagaraHlslModule(Context);
    if (SubAction == TEXT("add_emitter_to_system")) return AddEmitterToSystem(Context);
    if (SubAction == TEXT("set_emitter_properties")) return SetEmitterProperties(Context);
    return false;
}
}
