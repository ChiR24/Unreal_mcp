// Copyright (c) 2025 EngineWire Contributors
// compile_juice's authored burst (McpJuice.h AuthorBurst): a Niagara system of the event's own, built module by module
// as the stack builds one (the stack each style takes is in McpJuiceBurstStyle.cpp), with the event's look as user
// parameters every module input reads through a link. Its emitters are made empty on their own, not inherited from a
// template, and copied into the system without a parent.
#include "Domains/Effect/Juice/McpJuiceBurstStack.h"

#include "Domains/NiagaraAuthoring/McpNiagaraContext.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"
#include "Safety/McpSafeOperations.h"
#include "UObject/UObjectIterator.h"
#include "Editor.h"
#include "Editor/Transactor.h"
#include "ScopedTransaction.h"

namespace McpJuice {
const TCHAR *StyleName(EStyle Style) {
  static const TCHAR *const Names[] = {TEXT("sparks"), TEXT("streaks"), TEXT("debris"), TEXT("ring"), TEXT("trails")};
  return Names[static_cast<uint8>(Style)];
}

bool StyleOf(const FString &Name, EStyle &Out) {
  for (uint8 S = 0; S <= static_cast<uint8>(EStyle::Trails); ++S) {
    if (Name.Equals(StyleName(static_cast<EStyle>(S)), ESearchCase::IgnoreCase)) {
      Out = static_cast<EStyle>(S);
      return true;
    }
  }
  return false;
}

#if MCP_JUICE_AUTHORS_BURST
namespace {
FNiagaraVariable User(const FNiagaraTypeDefinition &Type, const TCHAR *Name) { return FNiagaraVariable(Type, FName(*(FString(TEXT("User.")) + Name))); }

// The look as the system's user parameters, each made or reset to the event's value.
TMap<FString, FNiagaraVariable> WriteLook(UNiagaraSystem &System, const FLook &Look) {
  FNiagaraUserRedirectionParameterStore &Store = System.GetExposedParameters();
  TMap<FString, FNiagaraVariable> Out;
  const auto Add = [&](const TCHAR *Name, const FNiagaraTypeDefinition &Type) -> FNiagaraVariable & {
    FNiagaraVariable &Var = Out.Add(Name, User(Type, Name));
    Store.AddParameter(Var, true, false);
    return Var;
  };
  Store.SetParameterValue<int32>(FMath::Max(1, Look.Particles), Add(TEXT("JuiceCount"), FNiagaraTypeDefinition::GetIntDef()));
  Store.SetParameterValue<float>(Look.Speed, Add(TEXT("JuiceSpeed"), FNiagaraTypeDefinition::GetFloatDef()));
  Store.SetParameterValue<float>(Look.Spread, Add(TEXT("JuiceSpread"), FNiagaraTypeDefinition::GetFloatDef()));
  Store.SetParameterValue<float>(Look.Lifetime, Add(TEXT("JuiceLifetime"), FNiagaraTypeDefinition::GetFloatDef()));
  Store.SetParameterValue<float>(Look.Size, Add(TEXT("JuiceSize"), FNiagaraTypeDefinition::GetFloatDef()));
  Store.SetParameterValue<float>(Look.Drag, Add(TEXT("JuiceDrag"), FNiagaraTypeDefinition::GetFloatDef()));
  Store.SetParameterValue<FVector3f>(FVector3f(0, 0, Look.Gravity), Add(TEXT("JuiceGravity"), FNiagaraTypeDefinition::GetVec3Def()));
  Store.SetParameterValue<FVector3f>(FVector3f(0, 0, 1), Add(TEXT("JuiceAxis"), FNiagaraTypeDefinition::GetVec3Def()));
  Store.SetParameterValue<FLinearColor>(Look.Color, Add(TEXT("JuiceColor"), FNiagaraTypeDefinition::GetColorDef()));
  Store.SetParameterValue<float>(0.0f, Add(TEXT("Magnitude"), FNiagaraTypeDefinition::GetFloatDef()));
  // What the style draws, and the style itself (the audit reads it back).
  Store.SetParameterValue<int32>(static_cast<int32>(Look.Style), Add(TEXT("JuiceStyle"), FNiagaraTypeDefinition::GetIntDef()));
  Store.SetParameterValue<FVector2f>(FVector2f(1.0f, Look.Stretch), Add(TEXT("JuiceStretch"), FNiagaraTypeDefinition::GetVec2Def()));
  // Update Mesh Orientation turns a piece about Rotation Vector at Rotation Rate whole turns a second.
  Store.SetParameterValue<float>(float(Look.Spin / 360.0), Add(TEXT("JuiceSpin"), FNiagaraTypeDefinition::GetFloatDef()));
  Store.SetParameterValue<FVector3f>(FVector3f(1.f, 0.5f, 0.25f).GetSafeNormal(), Add(TEXT("JuiceSpinAxis"), FNiagaraTypeDefinition::GetVec3Def()));
  Store.SetParameterValue<float>(RingRadius, Add(TEXT("JuiceRingRadius"), FNiagaraTypeDefinition::GetFloatDef()));
  Store.SetParameterValue<float>(0.5f * Look.Lifetime, Add(TEXT("JuiceTrailLife"), FNiagaraTypeDefinition::GetFloatDef()));
  Store.SetParameterValue<float>(1.6f * Look.Lifetime, Add(TEXT("JuiceTrailSpan"), FNiagaraTypeDefinition::GetFloatDef()));
  return Out;
}

// The system at PackageName: a new one, or the one an earlier compile_juice authored there (it keeps the look's
// User.JuiceStyle), emptied. Any other asset there is refused, so no one else's system is taken over.
UNiagaraSystem *SystemAt(const FString &PackageName, bool &bOutExisted, FString &OutWhy) {
  const FString Name = FPackageName::GetShortName(PackageName);
  bOutExisted = false;
  if (UObject *Existing = LoadObject<UObject>(nullptr, *(PackageName + TEXT(".") + Name), nullptr, LOAD_NoWarn | LOAD_Quiet)) {
    UNiagaraSystem *System = Cast<UNiagaraSystem>(Existing);
    if (!System || System->GetExposedParameters().IndexOf(User(FNiagaraTypeDefinition::GetIntDef(), TEXT("JuiceStyle"))) == INDEX_NONE) {
      OutWhy = FString::Printf(TEXT("%s is a %s compile_juice did not author, so it is left as it is: give the event a burst, or move that asset"), *PackageName,
                               System ? TEXT("Niagara system") : *Existing->GetClass()->GetName());
      return nullptr;
    }
    bOutExisted = true;
    // Its instances go before its emitters do (what the editor's own emitter removal does).
    for (TObjectIterator<UNiagaraComponent> It; It; ++It) {
      if (It->GetAsset() == System) {
        It->DestroyInstance();
      }
    }
    System->Modify();
    TSet<FGuid> Ids;
    for (const FNiagaraEmitterHandle &Handle : System->GetEmitterHandles()) {
      Ids.Add(Handle.GetId());
    }
    System->RemoveEmitterHandlesById(Ids);
    return System;
  }
  FString Code;
  UPackage *Package = McpCreatePackageForNewAsset(PackageName, OutWhy, Code);
  if (!Package) {
    return nullptr;
  }
  UNiagaraSystem *System = NewObject<UNiagaraSystem>(Package, FName(*Name), RF_Public | RF_Standalone | RF_Transactional);
  FModuleManager::Get().LoadModule(TEXT("NiagaraEditor"));
  UNiagaraSystemFactoryNew::InitializeSystem(System, true);
  FAssetRegistryModule::AssetCreated(System);
  return System;
}

FNiagaraEmitterHandle *HandleOf(UNiagaraSystem &System, const FGuid &Id) {
  for (FNiagaraEmitterHandle &Handle : System.GetEmitterHandles()) {
    if (Handle.GetId() == Id) {
      return &Handle;
    }
  }
  return nullptr;
}
} // namespace

FNiagaraEmitterHandle *AddEmptyEmitter(UNiagaraSystem &System, const FString &Name, FString &OutWhy) {
  UNiagaraEmitter *Source = NewObject<UNiagaraEmitter>(GetTransientPackage(), FName(*Name), RF_Transactional);
  UNiagaraEmitterFactoryNew::InitializeEmitter(Source, false);
  const FGuid Version = Source->GetExposedVersion().VersionGuid;
  FNiagaraEmitterHandle *Handle = HandleOf(System, FNiagaraEditorUtilities::AddEmitterToSystem(System, *Source, Version, true));
  FVersionedNiagaraEmitterData *Data = Handle ? Handle->GetEmitterData() : nullptr;
  if (!Data) {
    OutWhy = FString::Printf(TEXT("the emitter %s could not be added to the burst's system"), *Name);
    return nullptr;
  }
  // The copy keeps no parent: nothing is inherited from the transient emitter it was made from (every engine with
  // versioned emitters removes it the same way; only later ones also have bIsInheritable to say so up front).
  Data->RemoveParent();
  Data->SimTarget = ENiagaraSimTarget::CPUSim;
  Data->bLocalSpace = false;
  return Handle;
}

bool ApplySteps(UNiagaraSystem &System, FNiagaraEmitterHandle &Handle, const TArray<FStackStep> &Steps, const FLookParams &Look, FString &OutWhy, const FGuid &UsageId) {
  const FString EmitterName = Handle.GetName().ToString();
  for (const FStackStep &Step : Steps) {
    UNiagaraNodeFunctionCall *Module = McpNiagaraAuthoringHandlers::AddModuleToEmitterStack(&Handle, Step.Path, Step.Usage, FString(), UsageId);
    if (!Module) {
      OutWhy = FString::Printf(TEXT("the module %s could not be added to %s"), Step.Path, *EmitterName);
      return false;
    }
    for (const TPair<const TCHAR *, const TCHAR *> &Switch : Step.Switches) {
      if (McpNiagaraAuthoringHandlers::SetModuleStaticSwitch(&System, EmitterName, Module->GetFunctionName() + TEXT(".") + Switch.Key, MakeShared<FJsonValueString>(Switch.Value), OutWhy) == 0) {
        OutWhy = OutWhy.IsEmpty() ? FString::Printf(TEXT("%s has no static switch %s"), *Module->GetFunctionName(), Switch.Key) : OutWhy;
        return false;
      }
    }
    for (const TPair<const TCHAR *, const TCHAR *> &Link : Step.Links) {
      const FNiagaraVariable &Var = Look[Link.Value];
      FNiagaraVariable Input;
      if (!McpNiagaraAuthoringHandlers::FindModuleInput(Module, Link.Key, Input)) {
        OutWhy = FString::Printf(TEXT("%s has no input %s (it has %s)"), *Module->GetFunctionName(), Link.Key, *McpNiagaraAuthoringHandlers::ListModuleInputs(Module));
        return false;
      }
      McpNiagaraAuthoringHandlers::LinkInputToParameter(*Module, Link.Key, Input.GetType(), Var);
    }
  }
  return true;
}

namespace {
UNiagaraSystem *BuildBurst(const FString &PackageName, const FEvent &Event, bool &bOutExisted, FString &OutWhy) {
  UNiagaraSystem *System = SystemAt(PackageName, bOutExisted, OutWhy);
  if (!System) {
    return nullptr;
  }
  FNiagaraEmitterHandle *Head = AddEmptyEmitter(*System, Event.Name + TEXT("Burst"), OutWhy);
  const FLookParams Look = WriteLook(*System, Event.Look);
  if (!Head || !AddHeadRenderer(*Head, Event.Look, OutWhy) || !ApplySteps(*System, *Head, HeadStack(Event.Look), Look, OutWhy)) {
    return nullptr;
  }
  System->RequestCompile(false);
  System->WaitForCompilationComplete();
  if (Event.Look.Style == EStyle::Trails) {
    // The trail reads the head's compiled event generator, so it is added once the head compiled.
    FNiagaraEmitterHandle *Compiled = HandleOf(*System, Head->GetId());
    if (!Compiled || !AddTrail(*System, *Compiled, Event, Look, OutWhy)) {
      OutWhy = Compiled ? OutWhy : TEXT("the head emitter was gone once the system compiled");
      return nullptr;
    }
    System->RequestCompile(false);
    System->WaitForCompilationComplete();
  }
  if (!McpSafeAssetSave(System)) {
    OutWhy = FString::Printf(TEXT("the burst system %s could not be saved"), *PackageName);
    return nullptr;
  }
  return System;
}
} // namespace

// One undo step for the rebuild of an earlier burst: when it fails part way, the step is undone (while it is still the
// editor's last one), so the system is as it was, not emptied. A new burst is no part of a step: its caller saves it, and
// undo would leave it dead over its file, with the next compile refused. The step is opened for it all the same, and drops
// out empty: the Niagara editor's own calls would each leave one of theirs.
UNiagaraSystem *AuthorBurst(const FString &PackageName, const FEvent &Event, FString &OutWhy) {
  UTransactor *Trans = nullptr;
  if (GEditor) {
    Trans = GEditor->Trans;
  }
  const bool bOutermost = Trans && !GEditor->IsTransactionActive();
  const FText Title = NSLOCTEXT("EngineWire", "CompileJuiceBurst", "Compile juice burst");
  const UPackage *Before = FindPackage(nullptr, *PackageName);
  const bool bWasDirty = Before && Before->IsDirty();
  bool bExisted = false;
  UNiagaraSystem *System = nullptr;
  {
    const FScopedTransaction Transaction(Title);
    const TGuardValue<ITransaction *> Step(GUndo, McpAssetExists(PackageName) ? GUndo : nullptr);
    System = BuildBurst(PackageName, Event, bExisted, OutWhy);
  }
  if (System || !bExisted) {
    return System;
  }
  const int32 Last = bOutermost ? Trans->GetQueueLength() - 1 : INDEX_NONE;
  const FTransaction *Top = Last >= 0 ? Trans->GetTransaction(Last) : nullptr;
  UNiagaraSystem *Kept = FindObject<UNiagaraSystem>(nullptr, *(PackageName + TEXT(".") + FPackageName::GetShortName(PackageName)));
  if (Top && Trans->GetUndoCount() == 0 && Top->GetTitle().EqualTo(Title) && GEditor->UndoTransaction(false) && Kept) {
    Kept->RequestCompile(false);
    Kept->WaitForCompilationComplete();
    Kept->GetOutermost()->SetDirtyFlag(bWasDirty);
    OutWhy += TEXT("; the earlier burst there was put back as it was");
  } else {
    OutWhy += TEXT("; the earlier burst there could not be put back (another edit is in the same undo step), so it stands part built: undo in the editor, or compile again");
  }
  return nullptr;
}
#else
UNiagaraSystem *AuthorBurst(const FString &PackageName, const FEvent &Event, FString &OutWhy) {
  (void)Event;
  OutWhy = FString::Printf(TEXT("this engine's Niagara editor does not export what authoring a burst at %s takes (versioned emitters, module input links): give the event a burst system"), *PackageName);
  return nullptr;
}
#endif
} // namespace McpJuice
