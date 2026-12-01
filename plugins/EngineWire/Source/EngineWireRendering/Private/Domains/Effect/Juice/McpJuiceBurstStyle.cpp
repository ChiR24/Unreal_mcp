// Copyright (c) 2025 EngineWire Contributors
// The stack each burst style takes (McpJuiceBurstStack.h). Every style shares the burst's life and kinematics:
//   emitter update: Emitter State (its own life cycle, once, as long as a particle lives), Spawn Burst Instantaneous;
//   particle spawn: Initialize Particle (lifetime, colour and the size the style draws: a sprite's side, or a mesh's);
//   the throw: Add Velocity in Cone (User.JuiceSpeed out of a User.JuiceSpread degree cone about +Z), or for a ring
//     Shape Location on a small ring in the ground plane and Add Velocity from Point (User.JuiceSpeed straight out);
//   particle update: Particle State, Gravity Force, Drag, Solve Forces and Velocity.
// and adds what it draws: streaks Scale Sprite Size (User.JuiceStretch) under velocity-aligned sprites; debris Update
// Mesh Orientation (User.JuiceSpin turns a second about User.JuiceSpinAxis) under a mesh renderer scaled so a mesh scale of 1 is one centimetre; trails
// Generate Location Event, which a second emitter receives (AddTrail).
#include "Domains/Effect/Juice/McpJuiceBurstStack.h"

#if MCP_JUICE_AUTHORS_BURST
#include "Engine/StaticMesh.h"
#include "NiagaraMeshRendererProperties.h"
#include "NiagaraRibbonRendererProperties.h"
#include "NiagaraSpriteRendererProperties.h"

namespace McpJuice {
namespace {
using U = ENiagaraScriptUsage;
const TCHAR *const EmitterState = TEXT("/Niagara/Modules/Emitter/EmitterState.EmitterState");
const TCHAR *const InitializeParticle = TEXT("/Niagara/Modules/Spawn/Initialization/V2/InitializeParticle.InitializeParticle");
const TCHAR *const ParticleState = TEXT("/Niagara/Modules/Update/Lifetime/ParticleState.ParticleState");
} // namespace

TArray<FStackStep> HeadStack(const FLook &Look) {
  const bool bMesh = Look.Style == EStyle::Debris;
  TArray<FStackStep> Out{
      {EmitterState, U::EmitterUpdateScript, {{TEXT("Loop Duration"), TEXT("JuiceLifetime")}},
       {{TEXT("Life Cycle Mode"), TEXT("Self")}, {TEXT("Loop Behavior"), TEXT("Once")}}},
      {TEXT("/Niagara/Modules/Emitter/SpawnBurst_Instantaneous.SpawnBurst_Instantaneous"), U::EmitterUpdateScript, {{TEXT("Spawn Count"), TEXT("JuiceCount")}}, {}},
      {InitializeParticle, U::ParticleSpawnScript,
       {{TEXT("Lifetime"), TEXT("JuiceLifetime")}, {TEXT("Color"), TEXT("JuiceColor")}, {bMesh ? TEXT("Mesh Uniform Scale") : TEXT("Uniform Sprite Size"), TEXT("JuiceSize")}},
       {{TEXT("Lifetime Mode"), TEXT("Direct Set")}, {TEXT("Color Mode"), TEXT("Direct Set")},
        {bMesh ? TEXT("Mesh Scale Mode") : TEXT("Sprite Size Mode"), TEXT("Uniform")}}},
  };
  if (Look.Style == EStyle::Ring) {
    Out.Add({TEXT("/Niagara/Modules/Spawn/Location/V2/ShapeLocation.ShapeLocation"), U::ParticleSpawnScript, {{TEXT("Ring Radius"), TEXT("JuiceRingRadius")}},
             {{TEXT("Shape Primitive"), TEXT("Ring / Disc")}}});
    Out.Add({TEXT("/Niagara/Modules/Spawn/Velocity/AddVelocityFromPoint.AddVelocityFromPoint"), U::ParticleSpawnScript, {{TEXT("Velocity Strength"), TEXT("JuiceSpeed")}}, {}});
  } else {
    Out.Add({TEXT("/Niagara/Modules/Spawn/Velocity/AddVelocityInCone.AddVelocityInCone"), U::ParticleSpawnScript,
             {{TEXT("Velocity Strength"), TEXT("JuiceSpeed")}, {TEXT("Cone Angle"), TEXT("JuiceSpread")}, {TEXT("Cone Axis"), TEXT("JuiceAxis")}}, {}});
  }
  Out.Append({
      {ParticleState, U::ParticleUpdateScript, {}, {}},
      {TEXT("/Niagara/Modules/Update/Forces/GravityForce.GravityForce"), U::ParticleUpdateScript, {{TEXT("Gravity"), TEXT("JuiceGravity")}}, {}},
      {TEXT("/Niagara/Modules/Update/Forces/Drag.Drag"), U::ParticleUpdateScript, {{TEXT("Drag"), TEXT("JuiceDrag")}}, {}},
      {TEXT("/Niagara/Modules/Solvers/SolveForcesAndVelocity.SolveForcesAndVelocity"), U::ParticleUpdateScript, {}, {}},
  });
  if (Look.Style == EStyle::Streaks) {
    Out.Add({TEXT("/Niagara/Modules/Update/Size/ScaleSpriteSize.ScaleSpriteSize"), U::ParticleUpdateScript, {{TEXT("Scale Factor"), TEXT("JuiceStretch")}},
             {{TEXT("Scale Sprite Size Mode"), TEXT("Non-Uniform")}}});
  } else if (bMesh) {
    Out.Add({TEXT("/Niagara/Modules/Update/Orientation/V3/UpdateMeshOrientation.UpdateMeshOrientation"), U::ParticleUpdateScript,
             {{TEXT("Rotation Rate"), TEXT("JuiceSpin")}, {TEXT("Rotation Vector"), TEXT("JuiceSpinAxis")}}, {}});
  } else if (Look.Style == EStyle::Trails) {
    Out.Add({TEXT("/Niagara/Modules/Events/GenerateLocationEvent.GenerateLocationEvent"), U::ParticleUpdateScript, {}, {}});
  }
  return Out;
}

bool AddHeadRenderer(FNiagaraEmitterHandle &Head, const FLook &Look, FString &OutWhy) {
  UNiagaraEmitter *Emitter = Head.GetInstance().Emitter;
  const FGuid Version = Head.GetInstance().Version;
  // A spark's location events carry its ID, which the trail's ribbon is named by: the IDs must persist.
  if (Look.Style == EStyle::Trails && Head.GetEmitterData()) {
    Head.GetEmitterData()->bRequiresPersistentIDs = true;
  }
  if (Look.Style != EStyle::Debris) {
    UNiagaraSpriteRendererProperties *Sprites = NewObject<UNiagaraSpriteRendererProperties>(Emitter, TEXT("Sprites"));
    // Streaks lie along their motion: the sprite's long side is its velocity.
    Sprites->Alignment = Look.Style == EStyle::Streaks ? ENiagaraSpriteAlignment::VelocityAligned : ENiagaraSpriteAlignment::Unaligned;
    Emitter->AddRenderer(Sprites, Version);
    return true;
  }
  UStaticMesh *Mesh = LoadObject<UStaticMesh>(nullptr, *Look.Mesh);
  if (!Mesh) {
    OutWhy = FString::Printf(TEXT("the debris mesh %s is not a static mesh"), *Look.Mesh);
    return false;
  }
  // A mesh scale of 1 draws the mesh one centimetre across its widest side, so User.JuiceSize is a piece's size in cm.
  const double Widest = FMath::Max(2.0 * Mesh->GetBounds().BoxExtent.GetMax(), 1e-3);
  UNiagaraMeshRendererProperties *Meshes = NewObject<UNiagaraMeshRendererProperties>(Emitter, TEXT("Debris"));
  Meshes->Meshes.SetNum(1);
  Meshes->Meshes[0].Mesh = Mesh;
  Meshes->Meshes[0].Scale = FVector(1.0 / Widest);
  Emitter->AddRenderer(Meshes, Version);
  return true;
}

bool AddTrail(UNiagaraSystem &System, FNiagaraEmitterHandle &Head, const FEvent &Event, const FLookParams &Look, FString &OutWhy) {
  // The head's location events, as its compiled update script generates them.
  const FVersionedNiagaraEmitterData *HeadData = Head.GetEmitterData();
  if (!HeadData || HeadData->UpdateScriptProps.EventGenerators.Num() == 0) {
    OutWhy = TEXT("the burst's sparks generate no location event for their trails");
    return false;
  }
  const FName EventName = HeadData->UpdateScriptProps.EventGenerators[0].ID;
  const FGuid HeadId = Head.GetId();
  FNiagaraEmitterHandle *Trail = AddEmptyEmitter(System, Event.Name + TrailSuffix, OutWhy);
  if (!Trail) {
    return false;
  }
  UNiagaraEmitter *Emitter = Trail->GetInstance().Emitter;
  UNiagaraScriptSource *Source = McpNiagaraAuthoringHandlers::GetEmitterScriptSource(Trail);
  if (!Source || !Source->NodeGraph) {
    OutWhy = TEXT("the trail emitter has no script graph");
    return false;
  }
  // Its event handler: one ribbon particle spawned at each event the head's particles send.
  FNiagaraEventScriptProperties Handler;
  Handler.Script = NewObject<UNiagaraScript>(Emitter, MakeUniqueObjectName(Emitter, UNiagaraScript::StaticClass(), TEXT("EventScript")), RF_Transactional);
  Handler.Script->SetUsage(ENiagaraScriptUsage::ParticleEventScript);
  Handler.Script->SetUsageId(FGuid::NewGuid());
  Handler.Script->SetLatestSource(Source);
  Handler.ExecutionMode = EScriptExecutionMode::SpawnedParticles;
  Handler.SpawnNumber = 1;
  Handler.MaxEventsPerFrame = 0;
  Handler.SourceEmitterID = HeadId;
  Handler.SourceEventName = EventName;
  Emitter->AddEventHandler(Handler, Trail->GetInstance().Version);
  if (!McpNiagaraAuthoringHandlers::EnsureScriptOutputGraph(Source, ENiagaraScriptUsage::ParticleEventScript, Handler.Script->GetUsageId())) {
    OutWhy = TEXT("the trail emitter's event script graph could not be made");
    return false;
  }
  Emitter->AddRenderer(NewObject<UNiagaraRibbonRendererProperties>(Emitter, TEXT("Ribbon")), Trail->GetInstance().Version);
  const TArray<FStackStep> Steps{
      {EmitterState, U::EmitterUpdateScript, {{TEXT("Loop Duration"), TEXT("JuiceTrailSpan")}},
       {{TEXT("Life Cycle Mode"), TEXT("Self")}, {TEXT("Loop Behavior"), TEXT("Once")}}},
      {InitializeParticle, U::ParticleSpawnScript, {{TEXT("Lifetime"), TEXT("JuiceTrailLife")}, {TEXT("Color"), TEXT("JuiceColor")}, {TEXT("Ribbon Width"), TEXT("JuiceSize")}},
       {{TEXT("Lifetime Mode"), TEXT("Direct Set")}, {TEXT("Color Mode"), TEXT("Direct Set")}}},
      {ParticleState, U::ParticleUpdateScript, {}, {}},
  };
  if (!ApplySteps(System, *Trail, Steps, Look, OutWhy)) {
    return false;
  }
  return ApplySteps(System, *Trail, {{TEXT("/Niagara/Modules/Events/ReceiveLocationEvent.ReceiveLocationEvent"), U::ParticleEventScript, {}, {}}}, Look, OutWhy,
                    Handler.Script->GetUsageId());
}
} // namespace McpJuice
#endif
