// Copyright (c) 2025 EngineWire Contributors
//
// What decides how much a Niagara effect costs where it plays, as the editor's asset and system details set it:
// create_niagara_effect_type makes a Niagara Effect Type asset with its system scalability (distance culling, the
// instance caps across all systems of the type and per system); set_system_properties gives a system its effect type
// and its fixed bounds and determinism switches; set_emitter_simulation picks one emitter's simulation target (CPU or
// GPU) and how its bounds are found (dynamic, fixed or programmable). Each saves unless save is false and reads back.

#include "Domains/NiagaraAuthoring/McpNiagaraContext.h"
#include "NiagaraEffectType.h"
#include "NiagaraSystem.h"

namespace McpNiagaraAuthoringHandlers
{
namespace
{
// The effect type's one scalability entry (it applies to every quality level), reached by reflection: the array is
// not public C++ on every engine version.
FNiagaraSystemScalabilitySettings* SystemScalability(UNiagaraEffectType* Type)
{
    FStructProperty* Property = FindFProperty<FStructProperty>(UNiagaraEffectType::StaticClass(), TEXT("SystemScalabilitySettings"));
    FNiagaraSystemScalabilitySettingsArray* Array = Property ? Property->ContainerPtrToValuePtr<FNiagaraSystemScalabilitySettingsArray>(Type) : nullptr;
    if (!Array) return nullptr;
    // An entry is added through the array's reflected property too: the settings struct is not exported on every engine
    // version, so its constructor cannot be called from here.
    const FArrayProperty* Settings = Array->Settings.Num() == 0 ? FindFProperty<FArrayProperty>(Property->Struct, TEXT("Settings")) : nullptr;
    if (Settings) FScriptArrayHelper(Settings, &Array->Settings).AddValue();
    if (Array->Settings.Num() == 0) return nullptr;
    return &Array->Settings[0];
}

TSharedPtr<FJsonObject> ReadScalability(const FNiagaraSystemScalabilitySettings& S)
{
    TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    Out->SetBoolField(TEXT("cullByDistance"), S.bCullByDistance);
    Out->SetNumberField(TEXT("maxDistance"), S.MaxDistance);
    Out->SetBoolField(TEXT("cullMaxInstanceCount"), S.bCullMaxInstanceCount);
    Out->SetNumberField(TEXT("maxInstances"), S.MaxInstances);
    Out->SetBoolField(TEXT("cullPerSystemMaxInstanceCount"), S.bCullPerSystemMaxInstanceCount);
    Out->SetNumberField(TEXT("maxSystemInstances"), S.MaxSystemInstances);
    return Out;
}

bool CreateEffectType(FActionContext& Context)
{
    const TSharedPtr<FJsonObject>* Given = nullptr;
    Context.Payload->TryGetObjectField(TEXT("scalability"), Given);
    UPackage* Package = NewNiagaraAssetPackage(Context);
    if (!Package) return true;
    UNiagaraEffectType* Type = NewObject<UNiagaraEffectType>(Package, FName(*Context.Name), RF_Public | RF_Standalone | RF_Transactional);
    FNiagaraSystemScalabilitySettings* S = SystemScalability(Type);
    if (!S)
    {
        Context.SendError(TEXT("This engine's effect types hold no system scalability settings."), TEXT("UNSUPPORTED"));
        return true;
    }
    const TSharedPtr<FJsonObject> Settings = Given && Given->IsValid() ? *Given : MakeShared<FJsonObject>();
    bool bFlag = false; // the switches are bitfields
    if (Settings->TryGetBoolField(TEXT("cullByDistance"), bFlag)) S->bCullByDistance = bFlag;
    if (Settings->TryGetBoolField(TEXT("cullMaxInstanceCount"), bFlag)) S->bCullMaxInstanceCount = bFlag;
    if (Settings->TryGetBoolField(TEXT("cullPerSystemMaxInstanceCount"), bFlag)) S->bCullPerSystemMaxInstanceCount = bFlag;
    double Number = 0;
    if (Settings->TryGetNumberField(TEXT("maxDistance"), Number)) S->MaxDistance = static_cast<float>(FMath::Max(0.0, Number));
    if (Settings->TryGetNumberField(TEXT("maxInstances"), Number)) S->MaxInstances = FMath::Max(0, static_cast<int32>(Number));
    if (Settings->TryGetNumberField(TEXT("maxSystemInstances"), Number)) S->MaxSystemInstances = FMath::Max(0, static_cast<int32>(Number));
    FAssetRegistryModule::AssetCreated(Type);
    if (Context.bSave && !McpSafeAssetSave(Type))
    {
        Context.SendError(TEXT("The effect type could not be saved."), TEXT("SAVE_FAILED"));
        return true;
    }
    McpHandlerUtils::AddVerification(Context.Result, Type);
    Context.Result->SetStringField(TEXT("effectTypePath"), Type->GetPathName());
    Context.Result->SetObjectField(TEXT("scalability"), ReadScalability(*S));
    Context.SendSuccess(true, FString::Printf(TEXT("Created Niagara effect type %s."), *Context.Name));
    return true;
}

bool SetSystemProperties(FActionContext& Context)
{
    UNiagaraSystem* System = LoadSystemOrError(Context);
    if (!System) return true;
    FString TypePath;
    const bool bType = Context.Payload->TryGetStringField(TEXT("effectTypePath"), TypePath);
    UNiagaraEffectType* Type = nullptr;
    if (bType && !TypePath.IsEmpty() && !TypePath.Equals(TEXT("none"), ESearchCase::IgnoreCase))
    {
        Type = LoadObject<UNiagaraEffectType>(nullptr, *TypePath);
        if (!Type)
        {
            Context.SendError(FString::Printf(TEXT("No Niagara effect type at %s."), *TypePath), TEXT("ASSET_NOT_FOUND"));
            return true;
        }
    }
    System->Modify();
    if (bType)
    {
        System->SetEffectType(Type); // none clears it: the system then has no culling or instance caps of its own
#if MCP_HAS_NIAGARA_SYSTEM_UPDATE_SCALABILITY
        System->UpdateScalability(); // before it, SetEffectType resolves the system's scalability itself
#endif
    }
    for (const TPair<const TCHAR*, const TCHAR*>& Flag : {TPair<const TCHAR*, const TCHAR*>(TEXT("fixedBounds"), TEXT("bFixedBounds")),
                                                          TPair<const TCHAR*, const TCHAR*>(TEXT("determinism"), TEXT("bDeterminism"))})
    {
        const FBoolProperty* Property = FindFProperty<FBoolProperty>(UNiagaraSystem::StaticClass(), Flag.Value);
        bool bValue = false;
        if (Property && Context.Payload->TryGetBoolField(Flag.Key, bValue)) Property->SetPropertyValue_InContainer(System, bValue);
        Context.Result->SetBoolField(Flag.Key, Property && Property->GetPropertyValue_InContainer(System));
    }
    MarkDirtyAndVerify(Context, System);
    Context.Result->SetStringField(TEXT("effectTypePath"), System->GetEffectType() ? System->GetEffectType()->GetPathName() : FString());
    Context.SendSuccess(true, TEXT("System properties set."));
    return true;
}

bool SetEmitterSimulation(FActionContext& Context)
{
    FString Target, Bounds;
    Context.Payload->TryGetStringField(TEXT("simTarget"), Target);
    Context.Payload->TryGetStringField(TEXT("boundsMode"), Bounds);
    Target = Target.ToLower();
    Bounds = Bounds.ToLower();
    if ((Target.IsEmpty() && Bounds.IsEmpty()) || (!Target.IsEmpty() && Target != TEXT("cpu") && Target != TEXT("gpu")) ||
        (!Bounds.IsEmpty() && Bounds != TEXT("dynamic") && Bounds != TEXT("fixed") && Bounds != TEXT("programmable")))
    {
        Context.SendError(TEXT("simTarget (cpu or gpu) and/or boundsMode (dynamic, fixed or programmable) is required."), TEXT("INVALID_ARGUMENT"));
        return true;
    }
#if !MCP_HAS_NIAGARA_EMITTER_BOUNDS_MODE
    if (Bounds == TEXT("programmable"))
    {
        Context.SendError(TEXT("boundsMode programmable needs an engine with programmable emitter bounds; this one has dynamic and fixed."), TEXT("NOT_SUPPORTED"));
        return true;
    }
#endif
    FEmitterTarget Emitter;
    if (!LoadEmitterTarget(Context, Emitter)) return true;
    // The simulation target and bounds live on the emitter: recorded there too, so undo restores them.
    Emitter.System->Modify();
    Emitter.Emitter->Modify();
    if (!Target.IsEmpty()) Emitter.EmitterData->SimTarget = Target == TEXT("gpu") ? ENiagaraSimTarget::GPUComputeSim : ENiagaraSimTarget::CPUSim;
#if MCP_HAS_NIAGARA_EMITTER_BOUNDS_MODE
    if (!Bounds.IsEmpty())
    {
        Emitter.EmitterData->CalculateBoundsMode = Bounds == TEXT("fixed") ? ENiagaraEmitterCalculateBoundMode::Fixed
                                                 : Bounds == TEXT("programmable") ? ENiagaraEmitterCalculateBoundMode::Programmable
                                                                                  : ENiagaraEmitterCalculateBoundMode::Dynamic;
    }
    MarkDirtyAndVerify(Context, Emitter.System);
    const ENiagaraEmitterCalculateBoundMode Mode = Emitter.EmitterData->CalculateBoundsMode;
    const TCHAR* ModeName = Mode == ENiagaraEmitterCalculateBoundMode::Fixed ? TEXT("fixed")
                          : Mode == ENiagaraEmitterCalculateBoundMode::Programmable ? TEXT("programmable") : TEXT("dynamic");
#else
    // Before the bounds mode an emitter's bounds are fixed or dynamic (bFixedBounds).
    if (!Bounds.IsEmpty())
    {
        Emitter.EmitterData->bFixedBounds = Bounds == TEXT("fixed");
    }
    MarkDirtyAndVerify(Context, Emitter.System);
    const TCHAR* ModeName = Emitter.EmitterData->bFixedBounds ? TEXT("fixed") : TEXT("dynamic");
#endif
    Context.Result->SetStringField(TEXT("simTarget"), Emitter.EmitterData->SimTarget == ENiagaraSimTarget::GPUComputeSim ? TEXT("gpu") : TEXT("cpu"));
    Context.Result->SetStringField(TEXT("boundsMode"), ModeName);
    Context.SendSuccess(true, FString::Printf(TEXT("Emitter '%s' simulation set."), *Context.EmitterName));
    return true;
}
} // namespace

bool HandleScalabilityAction(FActionContext& Context, const FString& SubAction)
{
    if (SubAction == TEXT("create_niagara_effect_type")) return CreateEffectType(Context);
    if (SubAction == TEXT("set_niagara_system_properties")) return SetSystemProperties(Context);
    if (SubAction == TEXT("set_emitter_simulation")) return SetEmitterSimulation(Context);
    return false;
}
} // namespace McpNiagaraAuthoringHandlers
