// Copyright (c) 2025 EngineWire Contributors
// audit_juice's flight rule (McpJuice.h JudgeFlight): an authored burst's particles read back from its CPU emitter and
// held to the look its system holds. Under linear drag k and gravity g a particle thrown at speed S along u has, at age
// t, velocity S u e^(-kt) + g (1 - e^(-kt)) / k and has moved S u (1 - e^(-kt)) / k + g (t - (1 - e^(-kt)) / k) / k, so
// taking gravity's share away leaves, for every particle whatever its direction, a speed S e^(-kt) and a distance
// S (1 - e^(-kt)) / k: both read back to S, the throw the call commanded, and the direction to the cone. Throw is the
// bundle's model of it (the look's speed times the burst's scale); the call must have set the system's speed to it.
// The look rule holds the burst to its style: the renderer it draws with, and what the particles show of it (streaks
// stretched along their motion by the look's ratio, debris pieces tumbling at the size asked, a ring's throws flat in
// the ground plane, and trails: one ribbon per spark, each fed from its spark's location events).
#include "Domains/Effect/Juice/McpJuice.h"

#include "Core/Compatibility/McpVersionCompatibility.h"

#include "Foundation/BridgeHelpers/Responses/McpRuleJudge.h"

#include "Dom/JsonObject.h"
#include "Domains/Effect/Juice/McpJuiceBurstStack.h"
#include "NiagaraComponent.h"
#include "NiagaraMeshRendererProperties.h"
#include "NiagaraRibbonRendererProperties.h"
#include "NiagaraSpriteRendererProperties.h"
#include "NiagaraDataSetAccessor.h"
#include "NiagaraEmitterInstance.h"
#include "NiagaraSystem.h"
#include "NiagaraSystemInstance.h"
#include "NiagaraSystemInstanceController.h"

namespace McpJuice {
namespace {
template <typename T> bool UserValue(const FNiagaraParameterStore &Store, const FNiagaraTypeDefinition &Type, const TCHAR *Name, T &Out) {
  const FNiagaraVariable Var(Type, FName(*(FString(TEXT("User.")) + Name)));
  if (Store.IndexOf(Var) == INDEX_NONE) {
    return false;
  }
  Out = Store.GetParameterValue<T>(Var);
  return true;
}

// A particle's position in world space: simulation positions are relative to the system's large-world tile.
#if MCP_HAS_NIAGARA_LWC_POSITIONS
using FPositionType = FNiagaraPosition;
FVector WorldOf(const FNiagaraSystemInstance &Instance, const FNiagaraPosition &At) { return Instance.GetLWCConverter(false).ConvertSimulationPositionToWorld(At); }
#else
using FPositionType = FVector3f;
FVector WorldOf(const FNiagaraSystemInstance &, const FVector3f &At) { return FVector(At); }
#endif
// A burst's head emitters: every CPU emitter but a trail's.
bool IsHead(const FNiagaraEmitterInstance &Emitter) {
  return MCP_NIAGARA_EMITTER_SIM_TARGET(Emitter) == ENiagaraSimTarget::CPUSim && !Emitter.GetEmitterHandle().GetName().ToString().EndsWith(TrailSuffix);
}

EStyle StyleOfSystem(const UNiagaraSystem &System) {
  int32 Style = 0;
  UserValue(System.GetExposedParameters(), FNiagaraTypeDefinition::GetIntDef(), TEXT("JuiceStyle"), Style);
  return static_cast<EStyle>(FMath::Clamp(Style, 0, static_cast<int32>(EStyle::Trails)));
}

void JudgeLook(UNiagaraComponent &Burst, FNiagaraSystemInstance &Instance, double FlatDeg, const FString &Name, FMcpRuleJudge &Judge, const TSharedPtr<FJsonObject> &Row);
} // namespace

int32 LiveParticles(UNiagaraComponent &Burst, bool &bOutReadable) {
  int32 Count = 0;
  bOutReadable = false;
  FNiagaraSystemInstanceControllerPtr Controller = Burst.GetSystemInstanceController();
  FNiagaraSystemInstance *Instance = Controller.IsValid() ? Controller->GetSystemInstance_Unsafe() : nullptr;
  if (!Instance) {
    return 0;
  }
  for (const auto &Emitter : Instance->GetEmitters()) {
    if (IsHead(*Emitter)) {
      bOutReadable = true;
      Count += Emitter->GetNumParticles();
    }
  }
  return Count;
}

bool JudgeFlight(UNiagaraComponent &Burst, const FVector &At, double Throw, const FString &Name, FMcpRuleJudge &Judge, const TSharedPtr<FJsonObject> &Row) {
  const UNiagaraSystem *System = Burst.GetAsset();
  float Speed = 0, Spread = 0, Drag = 0;
  int32 Count = 0;
  FVector3f Gravity = FVector3f::ZeroVector;
  const FNiagaraParameterStore &Look = System ? System->GetExposedParameters() : Burst.GetOverrideParameters();
  if (!System || !UserValue(Burst.GetOverrideParameters(), FNiagaraTypeDefinition::GetFloatDef(), TEXT("JuiceSpeed"), Speed) ||
      !UserValue(Look, FNiagaraTypeDefinition::GetFloatDef(), TEXT("JuiceSpread"), Spread) || !UserValue(Look, FNiagaraTypeDefinition::GetFloatDef(), TEXT("JuiceDrag"), Drag) ||
      !UserValue(Look, FNiagaraTypeDefinition::GetVec3Def(), TEXT("JuiceGravity"), Gravity) ||
      !UserValue(Burst.GetOverrideParameters(), FNiagaraTypeDefinition::GetIntDef(), TEXT("JuiceCount"), Count)) {
    return false;
  }
  FNiagaraSystemInstanceControllerPtr Controller = Burst.GetSystemInstanceController();
  FNiagaraSystemInstance *Instance = Controller.IsValid() ? Controller->GetSystemInstance_Unsafe() : nullptr;
  int32 Live = 0;
  double SpeedSum = 0, ReachSum = 0, Cone = 0, Flat = 0;
  bool bReadable = false;
  const FVector G(Gravity), Axis(0, 0, 1);
  const double K = Drag;
  TArray<TSharedRef<FNiagaraEmitterInstance, ESPMode::ThreadSafe>> Emitters;
  for (int32 Index = 0; Instance && Index < Instance->GetEmitters().Num(); ++Index) {
    Emitters.Add(Instance->GetEmitters()[Index]);
  }
  for (const TSharedRef<FNiagaraEmitterInstance, ESPMode::ThreadSafe> &Emitter : Emitters) {
    if (!IsHead(*Emitter)) {
      continue;
    }
    const FNiagaraDataSet &Data = MCP_NIAGARA_EMITTER_PARTICLE_DATA(*Emitter);
    const auto Positions = FNiagaraDataSetAccessor<FPositionType>(Data, TEXT("Position")).GetReader(Data);
    const auto Velocities = FNiagaraDataSetAccessor<FVector3f>(Data, TEXT("Velocity")).GetReader(Data);
    const auto Ages = FNiagaraDataSetAccessor<float>(Data, TEXT("Age")).GetReader(Data);
    if (!Positions.IsValid() || !Velocities.IsValid() || !Ages.IsValid()) {
      continue;
    }
    bReadable = true;
    for (int32 I = 0; I < Emitter->GetNumParticles(); ++I) {
      const double T = Ages.Get(I), Decay = FMath::Exp(-K * T), Out = K > 1e-6 ? (1.0 - Decay) / K : T;
      const FVector Thrown = FVector(Velocities.Get(I)) - G * Out;
      const FVector Moved = WorldOf(*Instance, Positions.Get(I)) - At - (K > 1e-6 ? G * ((T - Out) / K) : G * (0.5 * T * T));
      SpeedSum += Thrown.Size() / Decay;
      ReachSum += Out > 1e-9 ? Moved.Size() / Out : 0.0;
      Cone = FMath::Max(Cone, FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(Thrown.GetSafeNormal() | Axis, -1.0, 1.0))));
      Flat = FMath::Max(Flat, FMath::RadiansToDegrees(FMath::Asin(FMath::Clamp(FMath::Abs(Thrown.GetSafeNormal().Z), 0.0, 1.0))));
      ++Live;
    }
  }
  if (!bReadable) {
    return false;
  }
  const double Measured = Live > 0 ? SpeedSum / Live : 0, Reach = Live > 0 ? ReachSum / Live : 0;
  Judge(TEXT("flight"), Live == Count, FString::Printf(TEXT("%s's burst holds %d particles, the call commanded %d"), *Name, Live, Count));
  Judge(TEXT("flight"), FMath::Abs(Speed - Throw) <= 0.01 * FMath::Max(Throw, 1.0),
        FString::Printf(TEXT("%s's call set its burst's throw to %.0f cm/s, the bundle's model is %.0f"), *Name, Speed, Throw));
  Judge(TEXT("flight"), Throw <= 0 || FMath::Abs(Measured / Throw - 1.0) <= 0.1,
        FString::Printf(TEXT("%s's particles fly at %.0f cm/s once drag and gravity are taken out, the look throws them at %.0f"), *Name, Measured, Throw));
  Judge(TEXT("flight"), Throw <= 0 || FMath::Abs(Reach / Throw - 1.0) <= 0.12,
        FString::Printf(TEXT("%s's particles are as far out as a %.0f cm/s throw, the look throws them at %.0f"), *Name, Reach, Throw));
  Judge(TEXT("flight"), Cone <= Spread + 3.0, FString::Printf(TEXT("%s's particles fly %.1f degrees off the cone's axis, its angle is %.1f"), *Name, Cone, Spread));
  Row->SetStringField(TEXT("event"), Name);
  Row->SetNumberField(TEXT("particles"), Live);
  Row->SetNumberField(TEXT("commanded"), Count);
  Row->SetNumberField(TEXT("throw"), FMath::RoundToDouble(Throw));
  Row->SetNumberField(TEXT("speed"), FMath::RoundToDouble(Measured));
  Row->SetNumberField(TEXT("reach"), FMath::RoundToDouble(Reach));
  Row->SetNumberField(TEXT("coneDeg"), FMath::RoundToDouble(Cone * 10) / 10);
  JudgeLook(Burst, *Instance, Flat, Name, Judge, Row);
  return true;
}
namespace {
void JudgeLook(UNiagaraComponent &Burst, FNiagaraSystemInstance &Instance, double FlatDeg, const FString &Name, FMcpRuleJudge &Judge, const TSharedPtr<FJsonObject> &Row) {
  const UNiagaraSystem &System = *Burst.GetAsset();
  const EStyle Style = StyleOfSystem(System);
  Row->SetStringField(TEXT("style"), StyleName(Style));
  float Size = 0;
  FVector2f Stretch(1, 1);
  UserValue(Burst.GetOverrideParameters(), FNiagaraTypeDefinition::GetFloatDef(), TEXT("JuiceSize"), Size);
  UserValue(System.GetExposedParameters(), FNiagaraTypeDefinition::GetVec2Def(), TEXT("JuiceStretch"), Stretch);
  TSet<FNiagaraID> Heads, Ribbons;
  int32 TrailParticles = 0, Tumbling = 0, Sized = 0, Stretched = 0, Live = 0;
  double RatioSeen = 0, TurnSeen = 0, TurnWanted = 0;
  float Turns = 0;
  UserValue(System.GetExposedParameters(), FNiagaraTypeDefinition::GetFloatDef(), TEXT("JuiceSpin"), Turns);
  const double Spin = 360.0 * Turns;
  bool bRenderer = false, bRibbon = false, bFed = false;
  FGuid HeadId;
  for (const auto &Emitter : Instance.GetEmitters()) {
    if (IsHead(*Emitter)) HeadId = Emitter->GetEmitterHandle().GetId();
  }
  for (const auto &Emitter : Instance.GetEmitters()) {
    const FNiagaraEmitterHandle &Handle = Emitter->GetEmitterHandle();
    const MCP_NIAGARA_EMITTER_DATA_TYPE *Data = MCP_GET_EMITTER_DATA(Handle);
    const FNiagaraDataSet &Set = MCP_NIAGARA_EMITTER_PARTICLE_DATA(*Emitter);
    if (!Data || MCP_NIAGARA_EMITTER_SIM_TARGET(*Emitter) != ENiagaraSimTarget::CPUSim) {
      continue;
    }
    if (!IsHead(*Emitter)) {
      for (const FNiagaraEventScriptProperties &Handler : Data->GetEventHandlers()) bFed |= Handler.SourceEmitterID == HeadId;
      bRibbon |= Data->GetRenderers().ContainsByPredicate([](const UNiagaraRendererProperties *R) { return Cast<UNiagaraRibbonRendererProperties>(R) != nullptr; });
      const auto Ids = FNiagaraDataSetAccessor<FNiagaraID>(Set, TEXT("RibbonID")).GetReader(Set);
      for (int32 I = 0; Ids.IsValid() && I < Emitter->GetNumParticles(); ++I) Ribbons.Add(Ids.Get(I));
      TrailParticles += Emitter->GetNumParticles();
      continue;
    }
    for (const UNiagaraRendererProperties *R : Data->GetRenderers()) {
      const UNiagaraSpriteRendererProperties *Sprites = Cast<UNiagaraSpriteRendererProperties>(R);
      const UNiagaraMeshRendererProperties *Meshes = Cast<UNiagaraMeshRendererProperties>(R);
      bRenderer |= Style == EStyle::Debris ? Meshes && Meshes->Meshes.Num() > 0 && Meshes->Meshes[0].Mesh != nullptr
                                           : Sprites && (Sprites->Alignment == ENiagaraSpriteAlignment::VelocityAligned) == (Style == EStyle::Streaks);
    }
    const auto Ids = FNiagaraDataSetAccessor<FNiagaraID>(Set, TEXT("ID")).GetReader(Set);
    const auto Sprite = FNiagaraDataSetAccessor<FVector2f>(Set, TEXT("SpriteSize")).GetReader(Set);
    const auto Turn = FNiagaraDataSetAccessor<FQuat4f>(Set, TEXT("MeshOrientation")).GetReader(Set);
    const auto Scale = FNiagaraDataSetAccessor<FVector3f>(Set, TEXT("Scale")).GetReader(Set);
    const auto Age = FNiagaraDataSetAccessor<float>(Set, TEXT("Age")).GetReader(Set);
    for (int32 I = 0; I < Emitter->GetNumParticles(); ++I, ++Live) {
      if (Ids.IsValid()) Heads.Add(Ids.Get(I));
      if (Sprite.IsValid()) RatioSeen = Sprite.Get(I).Y / FMath::Max(Sprite.Get(I).X, 1e-4f);
      if (Sprite.IsValid()) Stretched += FMath::Abs(Sprite.Get(I).Y / FMath::Max(Sprite.Get(I).X, 1e-4f) - Stretch.Y / Stretch.X) <= 0.05 * Stretch.Y / Stretch.X ? 1 : 0;
      // A piece spinning at the look's rate has turned through spin times its age, read as the rotation's angle (0 to 180).
      if (Turn.IsValid() && Age.IsValid()) {
        TurnSeen = FMath::RadiansToDegrees(Turn.Get(I).GetAngle());
        const double Due = FMath::Fmod(Spin * Age.Get(I), 360.0);
        TurnWanted = Due > 180.0 ? 360.0 - Due : Due;
        Tumbling += FMath::Abs(TurnSeen - TurnWanted) <= FMath::Max(0.1 * TurnWanted, 2.0) ? 1 : 0;
      }
      if (Scale.IsValid()) Sized += FMath::Abs(Scale.Get(I).X - Size) <= 0.02 * FMath::Max(Size, 1.0f) ? 1 : 0;
    }
  }
  if (Style == EStyle::Trails) bRenderer = bRenderer && bRibbon;
  Judge(TEXT("look"), bRenderer, FString::Printf(TEXT("%s's burst is not drawn as %s (its renderer)"), *Name, StyleName(Style)));
  if (Style == EStyle::Streaks) Judge(TEXT("look"), Live > 0 && Stretched == Live, FString::Printf(TEXT("%d of %s's %d streaks are %.1f times as long as wide (one is %.2f)"), Stretched, *Name, Live, Stretch.Y / Stretch.X, RatioSeen));
  if (Style == EStyle::Debris) {
    Judge(TEXT("look"), Live > 0 && Sized == Live, FString::Printf(TEXT("%d of %s's %d pieces are %.1f cm"), Sized, *Name, Live, Size));
    Judge(TEXT("look"), Live > 0 && Tumbling == Live,
          FString::Printf(TEXT("%d of %s's %d pieces turn at its spin of %.0f degrees a second (one turned %.1f where %.1f was due)"), Tumbling, *Name, Live, Spin, TurnSeen, TurnWanted));
  }
  if (Style == EStyle::Ring) Judge(TEXT("look"), FlatDeg <= 3.0, FString::Printf(TEXT("%s's ring throws a particle %.1f degrees out of the ground plane"), *Name, FlatDeg));
  if (Style == EStyle::Trails) {
    Judge(TEXT("look"), bFed, FString::Printf(TEXT("%s's trails are not fed by its sparks' location events"), *Name));
    Judge(TEXT("look"), Heads.Num() > 0 && Ribbons.Num() == Heads.Num() && Ribbons.Includes(Heads),
          FString::Printf(TEXT("%s's %d sparks draw %d ribbons (one each, named by the spark)"), *Name, Heads.Num(), Ribbons.Num()));
  }
  Row->SetNumberField(TEXT("ribbons"), Ribbons.Num());
  Row->SetNumberField(TEXT("trailParticles"), TrailParticles);
}
} // namespace
} // namespace McpJuice
