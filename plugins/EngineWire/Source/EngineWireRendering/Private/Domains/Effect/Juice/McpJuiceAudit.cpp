// Copyright (c) 2025 EngineWire Contributors
// audit_juice: a compiled juice bundle judged as the class holds it now (edited defaults included). Rules:
//   tuning: a hit pause of at most 200 ms at full magnitude (past that it reads as a stall, not an impact), a pause
//     dilation of at most 0.25 (slower than that does not read as a stop), pitch jitter of at most 3 semitones (variety,
//     not detuning), a burst of some size where a burst is set;
//   wiring: PlayJuice, JuiceRestore and every Juice_<Name> compiled;
//   shake: the shake class played from C++ moves the view, finishes, ends near rest (its last tenth of a second under
//     half its peak), grows in proportion to its scale, and plays one instance at a time;
//   conformance: a probe of the class, placed out of the level's way, has each Juice_<Name> called at magnitudes 0
//     to 1 and is held to the model each time: the receipt (burst scale, shake scale, hit pause, volume, a pitch inside
//     its band), the burst (spawned only when it should be, of its system, at the location, at its scale), the sound
//     (its volume and pitch), the world's dilation while paused, the restore timer, and the dilation put back by
//     JuiceRestore;
//   immediate: at full magnitude the burst is active and the pause in force when the call returns;
//   burst: each event's burst, advanced six frames, has live particles (CPU emitters; GPU ones are not read back);
//   flight: an authored burst's particles, read back then, number what the call commanded and fly the look's throw
//     through its drag and gravity, inside its cone (McpJuiceBurstCheck.cpp);
//   stacking: a light hit during a heavy hit's pause neither compounds the dilation nor cuts the pause short;
//   variety: an event with jitter, played 24 times at one magnitude, spreads its pitch over at least half its band;
//   restored: the probe gone, no burst left active, the world's dilation as it was, the level's dirty flag kept.
#include "Domains/Effect/Juice/McpJuice.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Domains/BlueprintGraph/Behaviour/McpBPRecipeWriter.h"
#include "Foundation/BridgeHelpers/Responses/McpRuleJudge.h"
#include "Foundation/Reflection/McpReflectedInvoke.h"

#include "Camera/CameraShakeBase.h"
#include "Components/AudioComponent.h"
#include "Engine/Blueprint.h"
#include "Engine/Level.h"
#include "Engine/LevelBounds.h"
#include "Engine/World.h"
#include "GameFramework/WorldSettings.h"
#include "Kismet/KismetSystemLibrary.h"
#include "NiagaraComponent.h"
#include "NiagaraEmitterInstance.h"
#include "NiagaraSystem.h"
#include "NiagaraSystemInstance.h"
#include "NiagaraSystemInstanceController.h"
#include "UObject/Package.h"
#include "UObject/Script.h"

namespace McpJuice {
namespace {
const TCHAR *const RestoreFn = TEXT("JuiceRestore");

bool Near(double A, double B, double Tolerance = 1e-4) { return FMath::Abs(A - B) <= Tolerance * FMath::Max(1.0, FMath::Abs(B)); }

bool Call(AActor &Probe, const FString &Name, double Magnitude, const FVector &At) {
  UFunction *Fn = Probe.FindFunction(*Name);
  if (!Fn) {
    return false;
  }
  FMcpScopedParamBlock Params(Fn);
  if (const FDoubleProperty *M = CastField<FDoubleProperty>(Fn->FindPropertyByName(TEXT("Magnitude")))) {
    M->SetPropertyValue_InContainer(Params.Data(), Magnitude);
  }
  if (const FStructProperty *L = CastField<FStructProperty>(Fn->FindPropertyByName(TEXT("Location"))); L && L->Struct == TBaseStructure<FVector>::Get()) {
    *L->ContainerPtrToValuePtr<FVector>(Params.Data()) = At;
  }
  FEditorScriptExecutionGuard Guard;
  Probe.ProcessEvent(Fn, Params.Data());
  return true;
}

double Number(const AActor &Probe, const TCHAR *Name) {
  double V = 0;
  McpRecipeSteps::FVars(*Probe.GetClass(), &Probe).Scalar(Name, V);
  return V;
}
template <typename T> T *Object(const AActor &Probe, const TCHAR *Name) {
  const FObjectPropertyBase *P = CastField<FObjectPropertyBase>(Probe.GetClass()->FindPropertyByName(Name));
  return P ? Cast<T>(P->GetObjectPropertyValue_InContainer(&Probe)) : nullptr;
}

struct FProbe {
  const FSpec &Spec;
  AActor &Actor;
  UWorld &World;
  FMcpRuleJudge &Judge;
  const FVector At;
  const float Before; // the world's dilation
  TArray<TWeakObjectPtr<UNiagaraComponent>> Bursts;
  int32 Calls = 0;

  float Dilation() const { return World.GetWorldSettings() ? World.GetWorldSettings()->TimeDilation : 1.0f; }
  double TimerLeft() { return UKismetSystemLibrary::K2_GetTimerRemainingTime(&Actor, RestoreFn); }
  void Restore() { Call(Actor, RestoreFn, 0, FVector::ZeroVector); }

  // One call, held to the model; false when it could not run.
  bool Play(int32 Event, double M, bool bRestore) {
    const FEvent &E = Spec.Events[Event];
    const FOut Want = Model(Spec, E, M);
    const FString Where = FString::Printf(TEXT("%s at magnitude %.2f"), *FunctionOf(E), M);
    if (!Call(Actor, FunctionOf(E), M, At)) {
      Judge(TEXT("conformance"), false, Where + TEXT(": the function did not run"));
      return false;
    }
    ++Calls;
    TArray<FString> Off;
    auto Hold = [&Off](const TCHAR *What, double Is, double Should) {
      if (!Near(Is, Should)) {
        Off.Add(FString::Printf(TEXT("%s %g (the model %g)"), What, Is, Should));
      }
    };
    Hold(TEXT("burst scale"), Number(Actor, Vars::LastBurstScale), Want.BurstScale);
    Hold(TEXT("shake scale"), Number(Actor, Vars::LastShakeScale), Want.ShakeScale);
    Hold(TEXT("hit pause"), Number(Actor, Vars::LastHitstop), Want.Hitstop);
    Hold(TEXT("volume"), Number(Actor, Vars::LastVolume), Want.Volume);
    const double Pitch = Number(Actor, Vars::LastPitch);
    if (Pitch < Want.PitchLow * (1 - 1e-6) || Pitch > Want.PitchHigh * (1 + 1e-6)) {
      Off.Add(FString::Printf(TEXT("pitch %g outside [%g, %g]"), Pitch, Want.PitchLow, Want.PitchHigh));
    }
    UNiagaraComponent *Burst = Object<UNiagaraComponent>(Actor, Vars::LastBurst);
    if (!!Burst != Want.bBurst) {
      Off.Add(Want.bBurst ? TEXT("no burst spawned") : TEXT("a burst spawned that should not"));
    } else if (Burst) {
      Bursts.AddUnique(Burst);
      if (!Burst->GetAsset() || Burst->GetAsset()->GetPathName() != E.Burst) {
        Off.Add(FString::Printf(TEXT("the burst plays %s"), Burst->GetAsset() ? *Burst->GetAsset()->GetPathName() : TEXT("nothing")));
      }
      if (!Burst->GetComponentLocation().Equals(At, 0.5) || !Burst->GetComponentScale().Equals(FVector(Want.BurstScale), 1e-3)) {
        Off.Add(FString::Printf(TEXT("the burst sits at %s, scale %s"), *Burst->GetComponentLocation().ToString(), *Burst->GetComponentScale().ToString()));
      }
    }
    if (const UAudioComponent *Sound = Object<UAudioComponent>(Actor, Vars::LastSound)) {
      Hold(TEXT("sound volume"), Sound->VolumeMultiplier, Number(Actor, Vars::LastVolume));
      Hold(TEXT("sound pitch"), Sound->PitchMultiplier, Pitch);
    }
    if (Want.bFreeze) {
      Hold(TEXT("dilation while paused"), Dilation(), Spec.Dilation);
    }
    if (bRestore) {
      if (Want.bFreeze) {
        Hold(TEXT("restore timer, s"), TimerLeft(), Want.Hitstop * Spec.Dilation);
      } else {
        Hold(TEXT("dilation with no pause"), Dilation(), Before);
      }
      if (M >= 1.0) {
        Judge(TEXT("immediate"), (!Want.bBurst || (Burst && Burst->IsActive())) && (!Want.bFreeze || TimerLeft() > 0),
              Where + TEXT(": the burst was not active, or the pause not in force, when the call returned"));
      }
      Restore();
      Hold(TEXT("dilation after JuiceRestore"), Dilation(), Before);
      if (UAudioComponent *Sound = Object<UAudioComponent>(Actor, Vars::LastSound)) {
        Sound->Stop();
      }
    }
    Judge(TEXT("conformance"), Off.IsEmpty(), Where + TEXT(": ") + FString::Join(Off, TEXT("; ")));
    return true;
  }
};

AActor *SpawnAt(UWorld &World, UClass *Class, const FVector &At) {
  FActorSpawnParameters Params;
  Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
  Params.ObjectFlags |= RF_Transient;
  return World.SpawnActor<AActor>(Class, At, FRotator::ZeroRotator, Params);
}

} // namespace

TSharedPtr<FJsonObject> Audit(UWorld &World, UBlueprint &Blueprint, FString &OutWhy, FString &OutCode) {
  UClass *Class = Blueprint.GeneratedClass;
  FSpec Spec;
  if (!Class || !ReadClass(*Class, Spec)) {
    OutCode = TEXT("NOT_A_JUICE_BUNDLE");
    OutWhy = FString::Printf(TEXT("%s holds no juice bundle: compile_juice writes one"), *Blueprint.GetName());
    return nullptr;
  }
  if (!CanProveHere(Spec, OutWhy)) {
    OutCode = TEXT("NO_RENDERER");
    return nullptr;
  }
  FMcpRuleJudge Judge;
  const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
  JudgeTuning(Spec, Judge);
  for (const TCHAR *Fn : {TEXT("PlayJuice"), RestoreFn}) {
    Judge(TEXT("wiring"), Class->FindFunctionByName(Fn) != nullptr, FString::Printf(TEXT("%s is not compiled"), Fn));
  }
  for (const FEvent &E : Spec.Events) {
    Judge(TEXT("wiring"), Class->FindFunctionByName(*FunctionOf(E)) != nullptr, FString::Printf(TEXT("%s is not compiled"), *FunctionOf(E)));
  }
  JudgeShake(Spec.ShakeClass.IsEmpty() ? nullptr : LoadObject<UClass>(nullptr, *Spec.ShakeClass), Judge, Out);

  int32 Calls = 0;
  bool bRan = false;
  TArray<TSharedPtr<FJsonValue>> Flights;
  const TPair<int32, int32> *Wiring = Judge.Rules.Find(TEXT("wiring"));
  if (Wiring && Wiring->Value == 0 && Class->IsChildOf(AActor::StaticClass())) {
    for (const FEvent &E : Spec.Events) {
      if (UNiagaraSystem *System = E.Burst.IsEmpty() ? nullptr : LoadObject<UNiagaraSystem>(nullptr, *E.Burst)) {
        System->WaitForCompilationComplete();
      }
    }
    UPackage *Package = World.PersistentLevel ? World.PersistentLevel->GetOutermost() : nullptr;
    const bool bWasDirty = Package && Package->IsDirty();
    const FBox Bounds = World.PersistentLevel ? ALevelBounds::CalculateLevelBounds(World.PersistentLevel) : FBox(ForceInit);
    const FVector Site = Bounds.IsValid ? FVector(Bounds.GetCenter().X, Bounds.GetCenter().Y, Bounds.Max.Z + 20000.0) : FVector(0, 0, 20000.0);
    AActor *Actor = SpawnAt(World, Class, Site);
    AWorldSettings *Settings = World.GetWorldSettings();
    if (Actor && Settings) {
      bRan = true;
      FProbe P{Spec, *Actor, World, Judge, Site + FVector(150, 0, 0), Settings->TimeDilation};
      for (int32 I = 0; I < Spec.Events.Num(); ++I) {
        for (const double M : {0.0, 0.1, 0.35, 0.7, 1.0}) {
          P.Play(I, M, true);
        }
        const FEvent &E = Spec.Events[I];
        if (!E.Burst.IsEmpty() && E.BurstSize > 0 && P.Play(I, 1.0, false)) {
          bool bReadable = false;
          int32 Live = 0;
          if (UNiagaraComponent *Burst = Object<UNiagaraComponent>(*Actor, Vars::LastBurst)) {
            Burst->AdvanceSimulation(6, static_cast<float>(FrameSeconds));
            Live = LiveParticles(*Burst, bReadable);
          }
          if (bReadable) {
            Judge(TEXT("burst"), Live > 0, FString::Printf(TEXT("%s's burst has no live particles six frames in"), *E.Name));
            const TSharedPtr<FJsonObject> Flight = MakeShared<FJsonObject>();
            UNiagaraComponent *Burst = Object<UNiagaraComponent>(*Actor, Vars::LastBurst);
            if (E.bAuthorBurst && Burst && JudgeFlight(*Burst, Burst->GetComponentLocation(), E.Look.Speed * Number(*Actor, Vars::LastBurstScale), E.Name, Judge, Flight)) {
              Flights.Add(MakeShared<FJsonValueObject>(Flight));
            }
          }
          P.Restore();
        }
        if (E.PitchJitter > 0) {
          double Low = TNumericLimits<double>::Max(), High = TNumericLimits<double>::Lowest();
          for (int32 R = 0; R < 24 && P.Play(I, 0.5, true); ++R) {
            const double Semitones = 12.0 * FMath::Log2(Number(*Actor, Vars::LastPitch));
            Low = FMath::Min(Low, Semitones);
            High = FMath::Max(High, Semitones);
          }
          Judge(TEXT("variety"), High - Low >= E.PitchJitter, FString::Printf(TEXT("%s's pitch spread %.2f semitones over 24 plays, under half its band of %.1f"), *E.Name, High - Low, 2 * E.PitchJitter));
        }
      }
      // A light hit during the heaviest pause.
      int32 Heavy = INDEX_NONE;
      for (int32 I = 0; I < Spec.Events.Num(); ++I) {
        Heavy = Model(Spec, Spec.Events[I], 1).bFreeze && (Heavy == INDEX_NONE || Spec.Events[I].HitstopMs > Spec.Events[Heavy].HitstopMs) ? I : Heavy;
      }
      if (Heavy != INDEX_NONE && P.Play(Heavy, 1.0, false)) {
        const double Long = P.TimerLeft();
        P.Play(Heavy, 0.2, false);
        const double After = P.TimerLeft();
        Judge(TEXT("stacking"), Near(P.Dilation(), Spec.Dilation) && Near(Number(*Actor, Vars::Saved), P.Before) && After >= Long - 1e-6,
              FString::Printf(TEXT("a light hit during the pause left the world at %g (want %g), saved %g (was %g), %g s of pause (was %g)"), P.Dilation(), Spec.Dilation,
                              Number(*Actor, Vars::Saved), P.Before, After, Long));
        P.Restore();
      }
      Calls = P.Calls;
      bool bQuiet = true;
      for (const TWeakObjectPtr<UNiagaraComponent> &Burst : P.Bursts) {
        if (Burst.IsValid()) {
          Burst->DeactivateImmediate();
          bQuiet = bQuiet && !Burst->IsActive();
        }
      }
      P.Restore();
      World.DestroyActor(Actor);
      Settings->TimeDilation = P.Before;
      Judge(TEXT("restored"), !IsValid(Actor) && bQuiet && Settings->TimeDilation == P.Before, TEXT("the probe, a burst or the world's dilation was left changed"));
    } else if (Actor) {
      World.DestroyActor(Actor);
    }
    if (Package) {
      Package->SetDirtyFlag(bWasDirty);
    }
  }
  Out->SetStringField(TEXT("verdict"), Judge.Failed() > 0 ? TEXT("fail") : !bRan ? TEXT("inconclusive") : TEXT("pass"));
  Out->SetNumberField(TEXT("events"), Spec.Events.Num());
  Out->SetNumberField(TEXT("calls"), Calls);
  TArray<TSharedPtr<FJsonValue>> Rows;
  for (const FEvent &E : Spec.Events) {
    const FOut Full = Model(Spec, E, 1.0), Half = Model(Spec, E, 0.5);
    const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
    Row->SetStringField(TEXT("name"), E.Name);
    Row->SetStringField(TEXT("function"), FunctionOf(E));
    Row->SetStringField(TEXT("burst"), E.Burst);
    Row->SetStringField(TEXT("sound"), E.Sound);
    Row->SetNumberField(TEXT("hitstopMs"), E.HitstopMs);
    Row->SetNumberField(TEXT("burstScaleAtHalf"), Half.BurstScale);
    Row->SetNumberField(TEXT("shakeScaleAtHalf"), Half.ShakeScale);
    Row->SetNumberField(TEXT("volumeAtHalf"), Half.Volume);
    Row->SetNumberField(TEXT("volumeAtFull"), Full.Volume);
    Rows.Add(MakeShared<FJsonValueObject>(Row));
  }
  Out->SetArrayField(TEXT("bundle"), Rows);
  Out->SetArrayField(TEXT("flight"), Flights);
  Out->SetNumberField(TEXT("dilation"), Spec.Dilation);
  Out->SetStringField(TEXT("shakeClass"), Spec.ShakeClass);
  Judge.WriteInto(Out, {TEXT("tuning"), TEXT("wiring"), TEXT("shake"), TEXT("conformance"), TEXT("immediate"), TEXT("burst"), TEXT("flight"), TEXT("look"), TEXT("stacking"), TEXT("variety"), TEXT("restored")});
  return Out;
}
} // namespace McpJuice
