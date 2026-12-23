// Copyright (c) 2025 EngineWire Contributors
// compile_volumetric_lighting and audit_volumetric_lighting (build_environment). Compile makes the height fog a
// volumetric medium of the asked visibility, anisotropy, albedo and height, gives the key light volumetric shadows,
// keeps the shadowed local lights over any surface point in view within the budget (MegaLights when the renderer can,
// else the least needed shadows off), makes Lumen the volume's GI and reflections, solves the key's volumetric
// scattering to the asked shaft share, keeps the targets on the fog and proves the result with the audit.
#include "Domains/Lighting/Volumetric/McpVolumetricLighting.h"
#include "Domains/Lighting/Mood/McpLightingMood.h"
#include "Domains/Inspect/Look/McpLook.h"
#include "Domains/Play/Tests/McpPlayTests.h"
#include "Core/Routing/McpConsolidatedActionRouting.h"
#include "EngineWireSubsystem.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/McpScopedEditorTransaction.h"

#include "Components/ExponentialHeightFogComponent.h"
#include "Components/LightComponent.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Editor.h"
#include "Engine/ExponentialHeightFog.h"
#include "Engine/Light.h"
#include "Engine/PostProcessVolume.h"
#include "EngineUtils.h"
#include "Misc/App.h"

namespace McpVolumetricLighting {
namespace {
// The key's volumetric scattering for the asked share: the in-scatter is linear in it, so with r = share / (1 - share)
// (in-scatter over the rest of the frame) the next intensity is the last times r_target / r_measured.
double SolveShafts(UWorld &World, ALight &Key, const McpLightingMood::FView &V, double Target, double &OutShare, TArray<FString> &Notes) {
  ULightComponent &C = *Key.GetLightComponent();
  // No shafts asked: the key scatters nothing in the air, set outright rather than solved down to it.
  if (Target <= 0) {
    C.SetVolumetricScatteringIntensity(0.f);
    OutShare = 0;
    return 0;
  }
  if (C.VolumetricScatteringIntensity <= 0) {
    C.SetVolumetricScatteringIntensity(1.f);
  }
  OutShare = 0;
  for (int32 Round = 0; Round < 3; ++Round) {
    OutShare = ShaftShare(World, Key, V.Location, V.Rotation, V.Fov);
    if (OutShare <= 1e-5) {
      Notes.Add(TEXT("the key scatters no light in the air in view (no volumetric fog drawn there): the shafts were not solved"));
      return C.VolumetricScatteringIntensity;
    }
    if (FMath::Abs(OutShare - Target) <= FMath::Max(0.1 * Target, 0.005)) {
      break;
    }
    const double Ratio = (Target / (1 - Target)) / (OutShare / (1 - FMath::Min(OutShare, 0.999)));
    const double Next = FMath::Clamp(C.VolumetricScatteringIntensity * Ratio, 0.0, 50.0);
    C.SetVolumetricScatteringIntensity(Next);
    if (Next >= 50.0) {
      Notes.Add(TEXT("the key's volumetric scattering reached its limit of 50: thicken the medium (a lower visibility) for stronger shafts"));
      OutShare = ShaftShare(World, Key, V.Location, V.Rotation, V.Fov);
      break;
    }
  }
  return C.VolumetricScatteringIntensity;
}

TArray<TSharedPtr<FJsonValue>> Names(const TArray<ALight *> &Lights) {
  TArray<TSharedPtr<FJsonValue>> Out;
  for (const ALight *L : Lights) {
    Out.Add(MakeShared<FJsonValueString>(L->GetActorNameOrLabel()));
  }
  return Out;
}
} // namespace
} // namespace McpVolumetricLighting

bool McpLightingHandlers::HandleVolumetricLighting(UEngineWireSubsystem &Bridge, const FString &RequestId, const TSharedPtr<FJsonObject> &Payload, TSharedPtr<FMcpBridgeWebSocket> Socket) {
  using namespace McpVolumetricLighting;
  const auto Fail = [&](const FString &Why, const FString &Code) {
    Bridge.SendAutomationError(Socket, RequestId, Why, Code);
    return true;
  };
  const bool bCompile = McpConsolidatedActions::GetPayloadSubAction(Payload) == TEXT("compile_volumetric_lighting");
  UWorld *World = McpHandlerUtils::GetEditorWorld();
  if (!World) {
    return Fail(TEXT("No level is open."), TEXT("NO_WORLD"));
  }
  if (McpHandlerUtils::IsPlaySessionRunning() && !GEditor->bIsSimulatingInEditor) {
    return Fail(TEXT("Volumetric lighting is measured in the edited level: stop Play In Editor first."), TEXT("PIE_ACTIVE"));
  }
  FString Why, Code;
  if (!bCompile) {
    const TSharedPtr<FJsonObject> Audit = McpVolumetricLighting::Audit(*World, Payload, Why, Code);
    if (Audit) {
      McpHandlerUtils::MarkNoAssetsChanged(Audit);
    }
    Bridge.SendAutomationResponse(Socket, RequestId, Audit.IsValid(), Audit ? FString::Printf(TEXT("Volumetric lighting audited: %s"), *Audit->GetStringField(TEXT("verdict"))) : Why, Audit, Audit ? FString() : Code);
    return true;
  }
  FSpec Spec;
  if (!ReadSpec(Payload, Spec, Why)) {
    return Fail(Why, TEXT("INVALID_ARGUMENT"));
  }
  FString KeepAs;
  if (Payload->TryGetStringField(TEXT("keepLook"), KeepAs) && !McpLook::ValidName(KeepAs, Why)) {
    return Fail(FString::Printf(TEXT("keepLook: %s"), *Why), TEXT("INVALID_ARGUMENT"));
  }
  if (!FApp::CanEverRender()) {
    return Fail(TEXT("This editor does not render (-nullrhi): the lights in view and the shafts are measured from renders. Run with rendering."), TEXT("NO_RENDERER"));
  }
  McpLightingMood::FSpec ViewSpec;
  McpLightingMood::FView View;
  if (!McpLightingMood::ReadView(Payload, ViewSpec, Why) || !McpLightingMood::ResolveView(ViewSpec, View, Why)) {
    return Fail(Why, TEXT("INVALID_ARGUMENT"));
  }
  ALight *Key = FindKey(*World, Spec.KeyName);
  if (!Key) {
    return Fail(Spec.KeyName.IsEmpty() ? FString(TEXT("The level has no directional light to be the key: add a sun, or name keyLight.")) : FString::Printf(TEXT("No light `%s` in the level."), *Spec.KeyName),
                TEXT("KEY_NOT_FOUND"));
  }
  AExponentialHeightFog *Fog = FindFog(*World);
  APostProcessVolume *Post = FindPost(*World);
  TArray<UObject *> Touched = {World->PersistentLevel, Key};
  for (TActorIterator<ALight> It(World); It; ++It) {
    Touched.AddUnique(*It);
  }
  for (AActor *A : TArray<AActor *>{Fog, Post}) {
    if (A) {
      Touched.Add(A);
    }
  }
  const FMcpScopedEditorTransaction Transaction(FText::FromString(TEXT("Compile Volumetric Lighting")), EMcpMutationDurability::EditorStateOnly, Touched);
  if (!Transaction.IsRecordingUndo()) {
    return Fail(Transaction.GetRefusalDetail(), Transaction.GetRefusalCode());
  }
  TArray<FString> Made, Notes;
  AExponentialHeightFog *NewFog = Fog ? nullptr : World->SpawnActor<AExponentialHeightFog>();
  APostProcessVolume *NewPost = Post ? nullptr : World->SpawnActor<APostProcessVolume>();
  if ((!Fog && !NewFog) || (!Post && !NewPost) || !(Fog ? Fog : NewFog)->GetComponent()) {
    // Nothing is set until both stand: one that was spawned goes again, so the level is as it was.
    for (AActor *Spawned : TArray<AActor *>{NewFog, NewPost}) {
      if (Spawned) {
        World->EditorDestroyActor(Spawned, true);
      }
    }
    return Fail(TEXT("The height fog or post-process volume could not be spawned; nothing was changed."), TEXT("SPAWN_FAILED"));
  }
  if (NewFog) {
    Fog = NewFog;
    Fog->SetActorLabel(TEXT("VolumetricFog"));
    Made.Add(TEXT("VolumetricFog"));
  }
  if (NewPost) {
    Post = NewPost;
    Post->SetActorLabel(TEXT("VolumetricLighting"));
    Post->bUnbound = true;
    Made.Add(TEXT("VolumetricLighting"));
  }
  const FMedium &M = Spec.Medium;
  UExponentialHeightFogComponent &F = *Fog->GetComponent();
  Fog->Modify();
  F.Modify();
  F.SetVolumetricFog(true);
  F.SetFogDensity(FogDensityFor(M.Visibility, F.VolumetricFogExtinctionScale));
  F.SetFogHeightFalloff(FalloffFor(M.HalfHeight));
  F.SetVolumetricFogScatteringDistribution(M.Anisotropy);
  F.SetVolumetricFogAlbedo(M.Albedo.ToFColor(true));
  ULightComponent &K = *Key->GetLightComponent();
  K.Modify();
  K.bCastVolumetricShadow = true;
  K.MarkRenderStateDirty();
  Post->Modify();
  if (Spec.bLumen) {
    Post->Settings.bOverride_DynamicGlobalIlluminationMethod = true;
    Post->Settings.DynamicGlobalIlluminationMethod = EDynamicGlobalIlluminationMethod::Lumen;
    Post->Settings.bOverride_ReflectionMethod = true;
    Post->Settings.ReflectionMethod = EReflectionMethod::Lumen;
    FString LumenWhy;
    if (!LumenOn(Post, LumenWhy)) {
      Notes.Add(LumenWhy + TEXT(": turn on Generate Mesh Distance Fields (or hardware ray tracing) in the project's rendering settings and restart the editor"));
    }
  }
  World->SendAllEndOfFrameUpdates();

  const FPoints Points = SurfacePoints(*World, View.Location, View.Rotation, View.Fov, FIntPoint(128, 72));
  FOverlap O = Overlap(*World, Points, Spec.ShadowBudget);
  const int32 MaxBefore = O.Max;
  TArray<ALight *> Culled;
  const bool bMega = Spec.MegaLights == TEXT("on") || (Spec.MegaLights == TEXT("auto") && O.Over > 0 && CanMegaLights());
  if (Spec.MegaLights != TEXT("auto") || bMega) {
    SetMegaLights(*Post, bMega);
  }
  if (bMega && !CanMegaLights()) {
    Notes.Add(TEXT("MegaLights was turned on as asked, but this renderer has no hardware ray tracing: the audit fails it until it does"));
  }
  if (!bMega && O.Over > 0) {
    Culled = CullShadows(O, Spec.ShadowBudget);
    for (ALight *L : Culled) {
      L->GetLightComponent()->Modify();
      L->GetLightComponent()->SetCastShadows(false);
    }
  }
  double Share = 0, Scattering = K.VolumetricScatteringIntensity;
  if (Spec.bSolveShafts) {
    Scattering = SolveShafts(*World, *Key, View, M.Shafts, Share, Notes);
  }
  WriteTargets(*Fog, Spec);

  const TSharedPtr<FJsonObject> Asked = MakeShared<FJsonObject>();
  Asked->Values = Payload->Values;
  Asked->RemoveField(TEXT("medium"));
  if (McpLightingMood::AsksToKeepLook(Payload)) {
    Asked->SetBoolField(TEXT("looks"), false); // the look about to be kept replaces the one it would be judged against
  }
  const TSharedPtr<FJsonObject> Proof = McpVolumetricLighting::Audit(*World, Asked, Why, Code);
  const TSharedPtr<FJsonObject> Report = MakeShared<FJsonObject>();
  Transaction.DescribeInto(Report);
  const FString Verdict = Proof ? Proof->GetStringField(TEXT("verdict")) : TEXT("inconclusive");
  Report->SetStringField(TEXT("medium"), M.Name);
  Report->SetNumberField(TEXT("visibility"), M.Visibility);
  Report->SetNumberField(TEXT("fogDensity"), F.FogDensity);
  Report->SetNumberField(TEXT("fogHeightFalloff"), F.FogHeightFalloff);
  Report->SetNumberField(TEXT("anisotropy"), M.Anisotropy);
  Report->SetStringField(TEXT("keyLight"), Key->GetActorNameOrLabel());
  Report->SetNumberField(TEXT("volumetricScattering"), Scattering);
  Report->SetNumberField(TEXT("shaftShare"), Share);
  Report->SetNumberField(TEXT("maxOverlapBefore"), MaxBefore);
  Report->SetNumberField(TEXT("maxOverlap"), O.Max);
  Report->SetArrayField(TEXT("shadowsOff"), Names(Culled));
  Report->SetBoolField(TEXT("megaLights"), bMega);
  TArray<TSharedPtr<FJsonValue>> MadeValues, NoteValues;
  for (const FString &S : Made) {
    MadeValues.Add(MakeShared<FJsonValueString>(S));
  }
  for (const FString &S : Notes) {
    NoteValues.Add(MakeShared<FJsonValueString>(S));
  }
  Report->SetArrayField(TEXT("made"), MadeValues);
  Report->SetArrayField(TEXT("notes"), NoteValues);
  Report->SetStringField(TEXT("verdict"), Verdict);
  if (Proof) {
    Report->SetObjectField(TEXT("proof"), Proof);
  }
  // keepLook: the view as now lit kept as a look (later audits judge it with FLIP), and kept as a Play test too.
  FString LookWhy, LookCode;
  if (const TSharedPtr<FJsonObject> Look = McpLightingMood::KeepLook(*World, View, Payload, LookName(M), LookWhy, LookCode)) {
    Report->SetObjectField(TEXT("look"), Look);
    McpPlayTests::KeepCompiledInto(*Report, Payload, TEXT("build_environment.compile_volumetric_lighting"),
                                   Look->GetBoolField(TEXT("kept")) ? TArray<FString>{FString::Printf(TEXT("inPlay pose looksLike %s"), *Look->GetStringField(TEXT("name")))} : TArray<FString>(),
                                   1.5);
  } else if (!LookWhy.IsEmpty()) {
    Report->SetStringField(TEXT("lookError"), FString::Printf(TEXT("%s: %s"), *LookCode, *LookWhy));
  }
  Bridge.SendAutomationResponse(Socket, RequestId, true,
                                FString::Printf(TEXT("The air is %s (%.0f m visibility), the key's shafts %.1f%% of the frame, %d shadows turned off%s; proof %s."), *M.Name, M.Visibility,
                                                100 * Share, Culled.Num(), bMega ? TEXT(", MegaLights on") : TEXT(""), *Verdict),
                                Report);
  return true;
}
