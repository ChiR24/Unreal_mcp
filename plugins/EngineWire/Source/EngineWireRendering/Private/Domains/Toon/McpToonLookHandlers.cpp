// Copyright (c) 2025 EngineWire Contributors
// compile_toon_look and audit_toon_look (build_environment). Compile probes the view as the look's shader reads it,
// solves the bands (Lloyd-Max), their light colours and the depth threshold (Otsu, in log space) from it, keeps them on
// an instance of the shared look material drawn by an unbound volume, and proves the result with the audit
// (McpToonLook.h).
#include "Domains/Toon/McpToonLook.h"
#include "Domains/Lighting/Mood/McpLightingMood.h"
#include "Domains/Inspect/Look/McpLook.h"
#include "Domains/Play/Tests/McpPlayTests.h"
#include "EngineWireSubsystem.h"
#include "Core/Routing/McpConsolidatedActionRouting.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/McpScopedEditorTransaction.h"
#include "Safety/McpSafeOperations.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Editor.h"
#include "Engine/PostProcessVolume.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Misc/App.h"
#include "UObject/Package.h"

using McpSafeOperations::McpSafeAssetSave;

namespace McpToonLook {
namespace {
TSharedPtr<FJsonValue> Numbers(const TArray<double> &Values) {
  TArray<TSharedPtr<FJsonValue>> A;
  for (const double V : Values) {
    A.Add(MakeShared<FJsonValueNumber>(V));
  }
  return MakeShared<FJsonValueArray>(A);
}
} // namespace
} // namespace McpToonLook

bool McpToonHandlers::HandleToonLook(UEngineWireSubsystem &Bridge, const FString &RequestId, const TSharedPtr<FJsonObject> &Payload, TSharedPtr<FMcpBridgeWebSocket> Socket) {
  using namespace McpToonLook;
  const auto Fail = [&](const FString &Why, const FString &Code) {
    Bridge.SendAutomationError(Socket, RequestId, Why, Code);
    return true;
  };
  UWorld *World = McpHandlerUtils::GetEditorWorld();
  if (!World) {
    return Fail(TEXT("No level is open."), TEXT("NO_WORLD"));
  }
  if (McpHandlerUtils::IsPlaySessionRunning() && !GEditor->bIsSimulatingInEditor) {
    return Fail(TEXT("A toon look is measured in the edited level: stop Play In Editor first."), TEXT("PIE_ACTIVE"));
  }
  FString Why, Code;
  const auto RefuseOutside = [&](const TArray<FString> &Outside, const FString &RefusedWhy) {
    const TSharedPtr<FJsonObject> Refused = McpHandlerUtils::CreateResultObject();
    Refused->SetArrayField(TEXT("outside"), McpHandlerUtils::ToJsonStringArray(Outside));
    Bridge.SendAutomationResponse(Socket, RequestId, false, RefusedWhy, Refused, TEXT("PATH_NOT_PERMITTED"));
    return true;
  };
  if (McpConsolidatedActions::GetPayloadSubAction(Payload) != TEXT("compile_toon_look")) {
    TArray<FString> Outside;
    const TSharedPtr<FJsonObject> Report = Audit(*World, Payload, Why, Code, &Outside);
    if (!Outside.IsEmpty()) {
      return RefuseOutside(Outside, Why + TEXT(" Nothing was drawn."));
    }
    if (Report) {
      McpHandlerUtils::MarkNoAssetsChanged(Report);
    }
    Bridge.SendAutomationResponse(Socket, RequestId, Report.IsValid(), Report ? FString::Printf(TEXT("Toon look audited: %s"), *Report->GetStringField(TEXT("verdict"))) : Why, Report,
                                  Report ? FString() : Code);
    return true;
  }
  FSpec Spec;
  FView View;
  FAuditLimits ProofLimits;
  // The whole request, the proof's and the kept look's fields too, is checked before anything is made or changed.
  if (!ReadSpec(Payload, Spec, Why) || !ResolveView(Spec, View, Why) || !ReadKeep(Payload, Why) || !ReadAuditLimits(Payload, ProofLimits, Why)) {
    return Fail(Why, TEXT("INVALID_ARGUMENT"));
  }
  if (!FApp::CanEverRender()) {
    return Fail(TEXT("This editor does not render (-nullrhi): a toon look is solved from the frame the view draws. Run with rendering."), TEXT("NO_RENDERER"));
  }
  bool bMade = false;
  APostProcessVolume *Found = FindVolume(*World, false, bMade);
  // The request names no level or asset, so the gate saw none: a path-restricted caller changes the look's volume (or
  // makes one in the open level), the shared materials and the look's instance only inside its paths.
  const TArray<FString> Outside = OutsideCaller(*World, Found, LookPackages(Spec.Name), View);
  if (!Outside.IsEmpty()) {
    return RefuseOutside(Outside, FString::Printf(TEXT("Compiling toon look %s would change %d level(s), actor(s) or asset(s) outside your allowed paths "
                                                       "(outside[] names them). Nothing was changed."), *Spec.Name, Outside.Num()));
  }
  // The look's instance is compile's own or nothing yet: anything else at its name is refused before anything is written.
  if (!KeptInstanceFree(Spec.Name, Why, Code)) {
    return Fail(Why, Code);
  }
  UMaterial *Look = LookMaterial(Why);
  if (!Look || !ProbeMaterial(Why)) {
    return Fail(Why, TEXT("MATERIAL_FAILED"));
  }
  TArray<UObject *> Touched = {World->PersistentLevel};
  if (Found) {
    Touched.Add(Found);
  }
  FMcpScopedEditorTransaction Transaction(FText::FromString(TEXT("Compile Toon Look")), EMcpMutationDurability::EditorStateOnly, Touched);
  if (!Transaction.IsRecordingUndo()) {
    return Fail(Transaction.GetRefusalDetail(), Transaction.GetRefusalCode());
  }
  // Every refusal from here takes the step back: a volume made, the tag, the probe's and the look's changes to it.
  const auto Refuse = [&](const FString &RefusedWhy, const TCHAR *RefusedCode) {
    Transaction.TakeBack();
    return Fail(RefusedWhy, RefusedCode);
  };
  APostProcessVolume *Volume = FindVolume(*World, true, bMade);
  if (!Volume) {
    return Refuse(TEXT("the look's volume could not be made"), TEXT("SPAWN_FAILED"));
  }
  Volume->Modify();
  Volume->Tags.AddUnique(VolumeTag);
  // Probe with no edges drawn and one band: the terms are written raw whatever the thresholds.
  FParams P;
  P.Width = Spec.OutlineWidth;
  P.Softness = Spec.Softness;
  P.OutlineColor = Spec.OutlineColor;
  P.Bands.Levels = {0};
  P.DepthThreshold = P.NormalThreshold = 1e10;
  FProbe Probe;
  if (!McpToonLook::Probe(*World, *Volume, View, P, false, Probe, Why)) {
    return Refuse(Why, TEXT("CAPTURE_FAILED"));
  }
  TArray<float> Lit;
  for (int32 I = 0; I < Probe.S.Num(); ++I) {
    if (Probe.Surface[I]) {
      Lit.Add(Probe.S[I]);
    }
  }
  P.Bands = LloydMax(Lit, Spec.Bands);
  P.Tints = BandTints(Probe, P.Bands);
  P.bOutline = Spec.OutlineWidth > 0 && (Spec.bDepthEdges || Spec.bNormalEdges);
  // Depth: Otsu's split, the jumps' scale being the scene's. Normals: the fold asked for, 1 - cos of its angle, since the
  // normal term is exactly that across a crease, and small steps of the stored normals (seams, encoding) must stay out.
  const bool bOtsuDepth = Spec.DepthThreshold < 0, bCrease = Spec.NormalThreshold < 0;
  P.DepthThreshold = !Spec.bDepthEdges ? 1e10 : bOtsuDepth ? EdgeThreshold(Probe, Probe.DepthTerm) : Spec.DepthThreshold;
  P.NormalThreshold = !Spec.bNormalEdges ? 1e10 : bCrease ? 1 - FMath::Cos(FMath::DegreesToRadians(Spec.CreaseDegrees)) : Spec.NormalThreshold;
  // Made once the probe has drawn, so a view that shows only sky leaves no instance behind.
  bool bNew = false;
  UMaterialInstanceConstant *Mi = KeptInstance(Spec.Name, *Look, bNew, Why);
  if (!Mi) {
    return Refuse(Why.IsEmpty() ? FString(TEXT("the look's instance could not be made")) : Why, TEXT("SPAWN_FAILED"));
  }
  {
    const TGuardValue<ITransaction *> Step(GUndo, bNew ? nullptr : GUndo); // a new one stays out of the step (KeptInstance)
    Mi->Modify();
    WriteParams(*Mi, P);
    Mi->PostEditChange();
  }
  KeepOnlyLook(Volume->Settings.WeightedBlendables, Mi);
  Volume->bUnbound = true;
#if MCP_HAS_LOCAL_EXPOSURE_CONTRAST_SCALES
  // Local exposure (in the tone mapper, after the look) brightens shadows and dims highlights by the scene's light as it
  // was before the look, which would put the light back inside the flat bands: kept neutral on the look's volume.
  FPostProcessSettings &Post = Volume->Settings;
  Post.bOverride_LocalExposureHighlightContrastScale = true;
  Post.bOverride_LocalExposureShadowContrastScale = true;
  Post.bOverride_LocalExposureDetailStrength = true;
  Post.LocalExposureHighlightContrastScale = 1.f;
  Post.LocalExposureShadowContrastScale = 1.f;
  Post.LocalExposureDetailStrength = 1.f;
#endif
  // Written before the save, which no undo takes back: the step holds the volume and an instance that was there, whose file
  // keeps the look.
  const TSharedPtr<FJsonObject> Report = MakeShared<FJsonObject>();
  Transaction.DescribeInto(Report);
  if (!McpSafeAssetSave(Mi)) {
    // Undone: the instance's numbers (one already drawn keeps its look), the volume's blendables and settings, a volume made.
    const FString Path = Mi->GetPathName();
    Refuse(FString::Printf(TEXT("%s could not be saved"), *Path), TEXT("SAVE_FAILED"));
    if (bNew) {
      McpSafeOperations::McpDeleteAssetAndFile(Path);
    }
    return true;
  }
  World->SendAllEndOfFrameUpdates();

  const TSharedPtr<FJsonObject> Asked = MakeShared<FJsonObject>();
  Asked->Values = Payload->Values;
  // The look about to be kept (keepLook true or a name) replaces the one it would be judged against; keepLook false keeps
  // none, so the kept look is judged as it would be without the field.
  if (McpLightingMood::AsksToKeepLook(Payload)) {
    Asked->SetBoolField(TEXT("looks"), false);
  }
  const TSharedPtr<FJsonObject> Proof = Audit(*World, Asked, Why, Code);
  McpLightingMood::FView Lv;
  Lv.Location = View.Location;
  Lv.Rotation = View.Rotation;
  Lv.Fov = View.Fov;
  Lv.Size = View.Size;
  FString LookWhy, LookCode;
  if (const TSharedPtr<FJsonObject> Kept = McpLightingMood::KeepLook(*World, Lv, Payload, LookNameFor(Spec.Name), LookWhy, LookCode)) {
    Report->SetObjectField(TEXT("look"), Kept);
    McpPlayTests::KeepCompiledInto(*Report, Payload, TEXT("build_environment.compile_toon_look"),
                                   Kept->GetBoolField(TEXT("kept")) ? TArray<FString>{FString::Printf(TEXT("inPlay pose looksLike %s"), *Kept->GetStringField(TEXT("name")))} : TArray<FString>(),
                                   1.5);
  } else if (!LookWhy.IsEmpty()) {
    Report->SetStringField(TEXT("lookError"), FString::Printf(TEXT("%s: %s"), *LookCode, *LookWhy));
  }
  const TSharedPtr<FJsonObject> Bands = MakeShared<FJsonObject>();
  Bands->SetField(TEXT("thresholds"), Numbers(P.Bands.Thresholds));
  Bands->SetField(TEXT("levels"), Numbers(P.Bands.Levels));
  Bands->SetField(TEXT("shares"), Numbers(P.Bands.Shares));
  TArray<TSharedPtr<FJsonValue>> Tints;
  for (const FLinearColor &T : P.Tints) {
    Tints.Add(MakeShared<FJsonValueArray>(TArray<TSharedPtr<FJsonValue>>{MakeShared<FJsonValueNumber>(T.R), MakeShared<FJsonValueNumber>(T.G), MakeShared<FJsonValueNumber>(T.B)}));
  }
  Bands->SetArrayField(TEXT("tints"), Tints);
  Bands->SetNumberField(TEXT("distortion"), P.Bands.Distortion);
  Bands->SetNumberField(TEXT("meanIn"), P.Bands.MeanIn);
  Bands->SetNumberField(TEXT("meanOut"), P.Bands.MeanOut);
  Bands->SetNumberField(TEXT("iterations"), P.Bands.Iterations);
  Bands->SetNumberField(TEXT("distinct"), P.Bands.Distinct);
  Bands->SetNumberField(TEXT("pixels"), Lit.Num());
  Report->SetObjectField(TEXT("bands"), Bands);
  const TSharedPtr<FJsonObject> Edges = MakeShared<FJsonObject>();
  Edges->SetNumberField(TEXT("depthThreshold"), P.DepthThreshold);
  Edges->SetNumberField(TEXT("normalThreshold"), P.NormalThreshold);
  Edges->SetBoolField(TEXT("depthFromOtsu"), Spec.bDepthEdges && bOtsuDepth);
  Edges->SetBoolField(TEXT("normalFromCrease"), Spec.bNormalEdges && bCrease);
  Edges->SetNumberField(TEXT("creaseDegrees"), Spec.CreaseDegrees);
  Edges->SetNumberField(TEXT("width"), P.bOutline ? P.Width : 0);
  Report->SetObjectField(TEXT("edges"), Edges);
  Report->SetStringField(TEXT("instance"), Mi->GetPathName());
  Report->SetStringField(TEXT("material"), Look->GetPathName());
  Report->SetStringField(TEXT("volume"), Volume->GetActorNameOrLabel());
  Report->SetBoolField(TEXT("volumeMade"), bMade);
  const FString Verdict = Proof ? Proof->GetStringField(TEXT("verdict")) : TEXT("inconclusive");
  Report->SetStringField(TEXT("verdict"), Verdict);
  if (Proof) {
    Report->SetObjectField(TEXT("proof"), Proof);
  } else {
    Report->SetStringField(TEXT("proofError"), FString::Printf(TEXT("%s: %s"), *Code, *Why));
  }
  Bridge.SendAutomationResponse(Socket, RequestId, true,
                                FString::Printf(TEXT("Toon look %s: %d bands from %d lit pixels, outline %.1f px; proof %s."), *Spec.Name, P.Bands.Levels.Num(), Lit.Num(),
                                                P.bOutline ? P.Width : 0.0, *Verdict),
                                Report);
  return true;
}
