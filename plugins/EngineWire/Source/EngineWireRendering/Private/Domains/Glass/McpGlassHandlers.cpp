// Copyright (c) 2025 EngineWire Contributors
// compile_glass and audit_glass (build_environment). Compile traces the caustics of a glass actor under the level's
// sun, gives the actor its glass instance, writes the caustic texture and its three lights, puts the surfaces the light
// lands on onto lighting channel 1, and proves the result with the audit (McpGlass.h).
#include "Domains/Glass/McpGlass.h"
#include "Domains/Lighting/Mood/McpLightingMood.h"
#include "Domains/Inspect/Look/McpLook.h"
#include "Domains/Play/Tests/McpPlayTests.h"
#include "EngineWireSubsystem.h"
#include "Core/Routing/McpConsolidatedActionRouting.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Foundation/McpScopedEditorTransaction.h"

#include "Components/StaticMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Editor.h"
#include "Engine/DirectionalLight.h"
#include "Engine/Texture2D.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Misc/App.h"

bool McpGlassHandlers::HandleGlass(UEngineWireSubsystem &Bridge, const FString &RequestId, const TSharedPtr<FJsonObject> &Payload, TSharedPtr<FMcpBridgeWebSocket> Socket) {
  using namespace McpGlass;
  const auto Fail = [&](const FString &Why, const FString &Code) {
    Bridge.SendAutomationError(Socket, RequestId, Why, Code);
    return true;
  };
  UWorld *World = McpHandlerUtils::GetEditorWorld();
  if (!World) {
    return Fail(TEXT("No level is open."), TEXT("NO_WORLD"));
  }
  if (McpHandlerUtils::IsPlaySessionRunning() && !GEditor->bIsSimulatingInEditor) {
    return Fail(TEXT("Glass is traced in the edited level: stop Play In Editor first."), TEXT("PIE_ACTIVE"));
  }
  FString Why, Code;
  if (McpConsolidatedActions::GetPayloadSubAction(Payload) != TEXT("compile_glass")) {
    const TSharedPtr<FJsonObject> Report = Audit(*World, Payload, Why, Code);
    if (Report) {
      McpHandlerUtils::MarkNoAssetsChanged(Report);
    }
    Bridge.SendAutomationResponse(Socket, RequestId, Report.IsValid(), Report ? FString::Printf(TEXT("Glass audited: %s"), *Report->GetStringField(TEXT("verdict"))) : Why, Report,
                                  Report ? FString() : Code);
    return true;
  }
  // Everything the call reads from the request is checked before anything is traced or written: the glass, its name, the
  // proof's bars and view, and the look's name, width and source.
  FSpec Spec;
  FBars Bars;
  McpLightingMood::FSpec ViewSpec;
  if (!ReadSpec(Payload, Spec, Why) || !ReadBars(Payload, Bars, Why) || !McpLightingMood::ReadView(Payload, ViewSpec, Why) || !ReadLook(Payload, Why)) {
    return Fail(Why, TEXT("INVALID_ARGUMENT"));
  }
  AActor *Glass = FindGlass(*World, Spec.Actor, Why, Code);
  if (!Glass) {
    return Fail(Why, Code);
  }
  Spec.Name = GlassName(Payload, *Glass);
  if (!McpLook::ValidName(Spec.Name, Why)) {
    return Fail(FString::Printf(TEXT("name (the actor's label unless given): %s"), *Why), TEXT("INVALID_ARGUMENT"));
  }
  // A name is one glass's in a level: its instance, texture and lights stay that glass's.
  const FString Dir = GlassFolder(*World);
  if (const AActor *Holder = OtherGlass(*World, *Glass, Dir, Spec.Name)) {
    return Fail(FString::Printf(TEXT("glass name %s is %s's (it wears MI_Glass_%s): give this glass a name of its own. Nothing was changed."), *Spec.Name,
                                *Holder->GetActorNameOrLabel(), *Spec.Name),
                TEXT("NAME_TAKEN"));
  }
  FSun Sun;
  FCaustic Caustic;
  if (!FindSun(*World, Sun, Why)) {
    return Fail(Why, TEXT("NO_SUN"));
  }
  if (!Trace(*World, *Glass, Sun, Spec, Caustic, Why)) {
    return Fail(Why, Caustic.OnGlass == 0 && Caustic.Shaded > 0 ? TEXT("GLASS_IN_SHADE") : TEXT("TRACE_FAILED"));
  }
  TArray<UStaticMeshComponent *> Meshes;
  Glass->GetComponents(Meshes);
  TArray<UObject *> Touched = {World->PersistentLevel, Glass};
  for (UStaticMeshComponent *M : Meshes) {
    Touched.Add(M);
  }
  for (const TWeakObjectPtr<UPrimitiveComponent> &P : Caustic.Receivers) {
    if (P.IsValid()) {
      Touched.Add(P.Get());
    }
  }
  // The parts that shade the glass leave the caustic lights' channel (a glass compiled before may have lit them): their
  // shade is in the trace, and on channel 1 they would shadow the light through the glass a second time. Only those
  // parts: their actors' other parts may take the caustic.
  TArray<UPrimitiveComponent *> OffChannel;
  for (const TWeakObjectPtr<UPrimitiveComponent> &P : Caustic.ShadeParts) {
    if (P.IsValid() && P->GetOwner() != Glass && P->LightingChannels.bChannel1) {
      OffChannel.Add(P.Get());
      Touched.Add(P.Get());
    }
  }
  // The receivers and shades come from the trace, not the request, so the gate never saw their levels: a path-restricted
  // caller changes none of them, the glass, its level (where the lights go), the lights it has, or the glass's assets
  // and their shared parents (default folders), outside its paths.
  TArray<ADirectionalLight *> Had;
  FString Ambiguous;
  CausticLights(*World, Spec.Name, false, Had, Ambiguous);
  if (!Ambiguous.IsEmpty()) {
    return Fail(Ambiguous, TEXT("ACTOR_AMBIGUOUS"));
  }
  TArray<UObject *> Checked = Touched;
  Checked.Append(Had);
  TArray<FString> Outside = OutsideCaller(Checked);
  for (const FString &Package : AssetPackages(Dir, Spec.Name)) {
    if (!McpCapabilityPrincipal::ActiveRequestPermitsPath(Package)) {
      Outside.AddUnique(Package);
    }
  }
  if (!Outside.IsEmpty()) {
    TSharedPtr<FJsonObject> Refused = McpHandlerUtils::CreateResultObject();
    Refused->SetArrayField(TEXT("outside"), McpHandlerUtils::ToJsonStringArray(Outside));
    Bridge.SendAutomationResponse(Socket, RequestId, false, FString::Printf(TEXT("Compiling glass %s would change %d actor(s), level(s) or asset(s) outside your "
                                  "allowed paths (outside[] names them). Nothing was changed."), *Spec.Name, Outside.Num()), Refused, TEXT("PATH_NOT_PERMITTED"));
    return true;
  }
  if (!CheckOwnAssets(Dir, Spec.Name, Why, Code)) {
    return Fail(Why, Code);
  }
  UMaterial *GlassMaterial = GlassParent(Why);
  UMaterial *Function = GlassMaterial ? CausticParent(Why) : nullptr;
  if (!Function) {
    return Fail(Why, TEXT("MATERIAL_FAILED"));
  }
  // Beer-Lambert over the mean chord: what the engine's single transmittance colour stands for across the whole glass.
  FLinearColor Transmittance;
  for (int32 C = 0; C < 3; ++C) {
    const double Sigma = McpGlassOptics::Absorption((&Spec.Tint.R)[C], Spec.ThicknessCm);
    (&Transmittance.R)[C] = float(FMath::Exp(-Sigma * Caustic.MeanChordCm));
  }
  Transmittance.A = 1;
  // The glass's assets first, written and saved before the level's step opens, so that step holds no save and undo
  // takes it back whole. Any refusal from here puts every asset back as it was (saved again where it had a file) and
  // deletes those this call made.
  FGlassAssets Assets;
  const auto PutBack = [&Assets](const FString &RefusedWhy) {
    const TArray<FString> NotBack = Assets.Restore();
    return NotBack.IsEmpty() ? RefusedWhy + TEXT("; the glass's assets are as they were")
                             : FString::Printf(TEXT("%s; the glass's assets were put back except %s"), *RefusedWhy, *FString::Join(NotBack, TEXT(", ")));
  };
  if (!Assets.Write(Dir, Spec.Name, *GlassMaterial, *Function, Caustic, Transmittance, Why)) {
    return Fail(PutBack(Why), TEXT("SPAWN_FAILED"));
  }
  if (!Assets.Save(Why)) {
    return Fail(PutBack(Why) + TEXT(", and the level was not changed"), TEXT("SAVE_FAILED"));
  }
  FMcpScopedEditorTransaction Transaction(FText::FromString(TEXT("Compile Glass")), EMcpMutationDurability::EditorStateOnly, Touched);
  if (!Transaction.IsRecordingUndo()) {
    return Fail(PutBack(Transaction.GetRefusalDetail()), Transaction.GetRefusalCode());
  }
  TArray<ADirectionalLight *> Lights;
  if (!CausticLights(*World, Spec.Name, true, Lights, Ambiguous)) {
    Transaction.TakeBack(); // any light made goes
    return Fail(PutBack(TEXT("the glass's caustic lights could not be made")), TEXT("SPAWN_FAILED"));
  }
  UMaterialInstanceConstant *Mi = Assets.Glass;
  for (UStaticMeshComponent *M : Meshes) {
    M->Modify();
    for (int32 S = 0; S < FMath::Max(1, M->GetNumMaterials()); ++S) {
      M->SetMaterial(S, Mi);
    }
    M->SetLightingChannels(true, false, false);
    M->SetCastShadow(true);
  }
  TArray<TSharedPtr<FJsonValue>> OffNames;
  for (UPrimitiveComponent *P : OffChannel) {
    P->Modify();
    P->SetLightingChannels(P->LightingChannels.bChannel0, false, P->LightingChannels.bChannel2);
    OffNames.Add(MakeShared<FJsonValueString>(FString::Printf(TEXT("%s.%s"), *P->GetOwner()->GetActorNameOrLabel(), *P->GetName())));
  }
  int32 Receivers = 0;
  for (const TWeakObjectPtr<UPrimitiveComponent> &P : Caustic.Receivers) {
    if (P.IsValid() && P->GetOwner() != Glass) {
      P->Modify();
      P->SetLightingChannels(P->LightingChannels.bChannel0, true, P->LightingChannels.bChannel2);
      ++Receivers;
    }
  }
  AimCausticLights(Lights, Sun, Caustic, Assets.Functions);
  World->MarkPackageDirty();
  World->SendAllEndOfFrameUpdates();

  const TSharedPtr<FJsonObject> Asked = MakeShared<FJsonObject>();
  Asked->Values = Payload->Values;
  const TSharedPtr<FJsonValue> Keep = Payload->TryGetField(TEXT("keepLook"));
  if (Keep && (Keep->Type == EJson::String || (Keep->Type == EJson::Boolean && Keep->AsBool()))) {
    Asked->SetBoolField(TEXT("looks"), false); // the look about to be kept replaces the one it would be judged against
  }
  const TSharedPtr<FJsonObject> Proof = Audit(*World, Asked, Why, Code);
  const TSharedPtr<FJsonObject> Report = MakeShared<FJsonObject>();
  Transaction.DescribeInto(Report);
  McpLightingMood::FView View;
  FString LookWhy, LookCode;
  if (McpLightingMood::ResolveView(ViewSpec, View, LookWhy)) {
    if (const TSharedPtr<FJsonObject> Kept = McpLightingMood::KeepLook(*World, View, Payload, LookNameFor(Spec.Name), LookWhy, LookCode)) {
      Report->SetObjectField(TEXT("look"), Kept);
      McpPlayTests::KeepCompiledInto(*Report, Payload, TEXT("build_environment.compile_glass"),
                                     Kept->GetBoolField(TEXT("kept")) ? TArray<FString>{FString::Printf(TEXT("inPlay pose looksLike %s"), *Kept->GetStringField(TEXT("name")))} : TArray<FString>(),
                                     1.5);
    } else if (!LookWhy.IsEmpty()) {
      Report->SetStringField(TEXT("lookError"), FString::Printf(TEXT("%s: %s"), *LookCode, *LookWhy));
    }
  }
  Report->SetObjectField(TEXT("caustics"), DescribeCaustic(Spec, Caustic));
  Report->GetObjectField(TEXT("caustics"))->SetArrayField(TEXT("offCausticChannel"), OffNames);
  Report->SetStringField(TEXT("instance"), Mi->GetPathName());
  Report->SetStringField(TEXT("texture"), Assets.Texture->GetPathName());
  TArray<TSharedPtr<FJsonValue>> LightNames;
  for (ADirectionalLight *L : Lights) {
    LightNames.Add(MakeShared<FJsonValueString>(L->GetActorNameOrLabel()));
  }
  Report->SetArrayField(TEXT("lights"), LightNames);
  Report->SetField(TEXT("transmittance"), Json3(FVector3d(Transmittance.R, Transmittance.G, Transmittance.B)));
  const FString Verdict = Proof ? Proof->GetStringField(TEXT("verdict")) : TEXT("inconclusive");
  Report->SetStringField(TEXT("verdict"), Verdict);
  if (Proof) {
    Report->SetObjectField(TEXT("proof"), Proof);
  } else {
    Report->SetStringField(TEXT("proofError"), FString::Printf(TEXT("%s: %s"), *Code, *Why));
  }
  const FString Shade = Caustic.Shaded > 0 ? FString::Printf(TEXT(", %.0f%% of its silhouette in the shade of %s"), 100.0 * Caustic.Shaded / (Caustic.Shaded + Caustic.OnGlass),
                                                             *Caustic.ShadedBy[0].Key)
                                            : FString();
  Bridge.SendAutomationResponse(Socket, RequestId, true,
                                FString::Printf(TEXT("Glass %s (%s): %d of %d photons on the glass landed, on %d surfaces, %.0f%% of its light through it%s; proof %s."),
                                                *Spec.Name, *Spec.Glass, Caustic.LandedPhotons, Caustic.OnGlass, Receivers, 100 * Caustic.Transmitted.Y, *Shade, *Verdict),
                                Report);
  return true;
}
