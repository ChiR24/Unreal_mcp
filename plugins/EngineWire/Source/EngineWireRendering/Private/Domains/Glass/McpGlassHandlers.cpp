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
#include "Safety/McpSafeOperationsAssetSave.h"

#include "Components/StaticMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Editor.h"
#include "Engine/DirectionalLight.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Misc/App.h"

using McpSafeOperations::McpSafeAssetSave;

namespace McpGlass {
namespace {
TSharedPtr<FJsonValue> Json3(const FVector3d &V) {
  return MakeShared<FJsonValueArray>(TArray<TSharedPtr<FJsonValue>>{MakeShared<FJsonValueNumber>(V.X), MakeShared<FJsonValueNumber>(V.Y), MakeShared<FJsonValueNumber>(V.Z)});
}

TSharedPtr<FJsonObject> Describe(const FSpec &Spec, const FCaustic &C) {
  McpGlassOptics::FGlass Kind;
  McpGlassOptics::FindGlass(Spec.Glass, Kind);
  const TSharedPtr<FJsonObject> O = MakeShared<FJsonObject>();
  O->SetStringField(TEXT("glass"), Kind.Name);
  O->SetStringField(TEXT("source"), Kind.Source);
  O->SetField(TEXT("indexRgb"), Json3(C.Index));
  O->SetNumberField(TEXT("indexD"), McpGlassOptics::Index(Kind, 0.58756));
  O->SetNumberField(TEXT("abbe"), McpGlassOptics::Abbe(Kind));
  O->SetNumberField(TEXT("f0"), McpGlassOptics::F0(C.Index.Y));
  O->SetNumberField(TEXT("meanChordCm"), C.MeanChordCm);
  O->SetNumberField(TEXT("photons"), C.Emitted);
  O->SetNumberField(TEXT("onGlass"), C.OnGlass);
  O->SetNumberField(TEXT("shaded"), C.Shaded);
  TArray<TSharedPtr<FJsonValue>> Shade;
  for (const TPair<FString, int32> &S : C.ShadedBy) {
    const TSharedPtr<FJsonObject> By = MakeShared<FJsonObject>();
    By->SetStringField(TEXT("actor"), S.Key);
    By->SetNumberField(TEXT("photons"), S.Value);
    Shade.Add(MakeShared<FJsonValueObject>(By));
  }
  O->SetArrayField(TEXT("shadedBy"), Shade);
  O->SetNumberField(TEXT("landed"), C.Landed);
  O->SetNumberField(TEXT("lost"), C.Lost);
  O->SetField(TEXT("transmitted"), Json3(C.Transmitted));
  O->SetField(TEXT("outsideGrid"), Json3(C.Outside));
  O->SetField(TEXT("undrawn"), Json3(C.Undrawn));
  O->SetField(TEXT("peakShare"), Json3(C.Max));
  O->SetNumberField(TEXT("texels"), C.Texels);
  O->SetNumberField(TEXT("gridCm"), C.Size);
  O->SetNumberField(TEXT("neighbours"), Spec.Neighbours);
  O->SetNumberField(TEXT("seconds"), C.Seconds);
  TArray<TSharedPtr<FJsonValue>> Names;
  for (const TWeakObjectPtr<UPrimitiveComponent> &P : C.Receivers) {
    if (P.IsValid()) {
      Names.Add(MakeShared<FJsonValueString>(FString::Printf(TEXT("%s.%s"), *P->GetOwner()->GetActorNameOrLabel(), *P->GetName())));
    }
  }
  O->SetArrayField(TEXT("receivers"), Names);
  return O;
}
} // namespace
} // namespace McpGlass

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
  if (GEditor && McpHandlerUtils::IsPlaySessionRunning() && !GEditor->bIsSimulatingInEditor) {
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
  FSpec Spec;
  FString KeepAs;
  if (!ReadSpec(Payload, Spec, Why)) {
    return Fail(Why, TEXT("INVALID_ARGUMENT"));
  }
  if (Payload->TryGetStringField(TEXT("keepLook"), KeepAs) && !McpLook::ValidName(KeepAs, Why)) {
    return Fail(FString::Printf(TEXT("keepLook: %s"), *Why), TEXT("INVALID_ARGUMENT"));
  }
  AActor *Glass = FindGlass(*World, Spec.Actor);
  if (!Glass) {
    return Fail(FString::Printf(TEXT("no actor '%s' in the level"), *Spec.Actor), TEXT("ACTOR_NOT_FOUND"));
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
  // What shades the glass leaves the caustic lights' channel (a glass compiled before may have lit it): its shade is in
  // the trace, and on channel 1 it would shadow the light through the glass a second time.
  TArray<UPrimitiveComponent *> OffChannel;
  for (const TWeakObjectPtr<AActor> &A : Caustic.ShadeActors) {
    TArray<UPrimitiveComponent *> Parts;
    if (A.IsValid() && A.Get() != Glass) {
      A->GetComponents(Parts);
    }
    for (UPrimitiveComponent *P : Parts) {
      if (P->LightingChannels.bChannel1) {
        OffChannel.Add(P);
        Touched.Add(P);
      }
    }
  }
  // The receivers and shades come from the trace, not the request, so the gate never saw their levels: a path-restricted
  // caller changes none of them, the glass, its level (where the lights go) or the lights it has, outside its paths.
  TArray<ADirectionalLight *> Had;
  CausticLights(*World, Spec.Name, false, Had);
  TArray<UObject *> Checked = Touched;
  Checked.Append(Had);
  if (const TArray<FString> Outside = OutsideCaller(Checked); !Outside.IsEmpty()) {
    TSharedPtr<FJsonObject> Refused = McpHandlerUtils::CreateResultObject();
    Refused->SetArrayField(TEXT("outside"), McpHandlerUtils::ToJsonStringArray(Outside));
    Bridge.SendAutomationResponse(Socket, RequestId, false, FString::Printf(TEXT("Compiling glass %s would change %d actor(s) or level(s) outside your allowed "
                                  "paths (outside[] names them). Nothing was changed."), *Spec.Name, Outside.Num()), Refused, TEXT("PATH_NOT_PERMITTED"));
    return true;
  }
  const TArray<FString> AssetPaths = {
      FString(Folder) / TEXT("M_Glass"), FString(Folder) / TEXT("M_GlassCaustic"), FString(Folder) / TEXT("T_Caustic_None"),
      FString(Folder) / (TEXT("MI_Glass_") + Spec.Name), FString(Folder) / (TEXT("T_Caustic_") + Spec.Name),
      FString(Folder) / (TEXT("MI_GlassCaustic_") + Spec.Name + TEXT("_R")), FString(Folder) / (TEXT("MI_GlassCaustic_") + Spec.Name + TEXT("_G")),
      FString(Folder) / (TEXT("MI_GlassCaustic_") + Spec.Name + TEXT("_B"))};
  for (const FString &AssetPath : AssetPaths) {
    if (!McpCapabilityPrincipal::ActiveRequestPermitsPath(AssetPath)) {
      return Fail(FString::Printf(TEXT("Compiling glass would change %s, outside your allowed paths. Nothing was changed."), *AssetPath), TEXT("PATH_NOT_PERMITTED"));
    }
  }
  UMaterial *GlassMaterial = GlassParent(Why);
  UMaterial *Function = GlassMaterial ? CausticParent(Why) : nullptr;
  if (!Function) {
    return Fail(Why, TEXT("MATERIAL_FAILED"));
  }
  FMcpScopedEditorTransaction Transaction(FText::FromString(TEXT("Compile Glass")), EMcpMutationDurability::EditorStateOnly, Touched);
  if (!Transaction.IsRecordingUndo()) {
    return Fail(Transaction.GetRefusalDetail(), Transaction.GetRefusalCode());
  }
  UMaterialInstanceConstant *Mi = Instance(TEXT("MI_Glass_") + Spec.Name, *GlassMaterial, Why);
  UTexture2D *Texture = Mi ? WriteTexture(Spec.Name, Caustic, Why) : nullptr;
  TArray<UMaterialInstanceConstant *> Functions;
  for (const TCHAR *C : {TEXT("R"), TEXT("G"), TEXT("B")}) {
    Functions.Add(Texture ? Instance(FString::Printf(TEXT("MI_GlassCaustic_%s_%s"), *Spec.Name, C), *Function, Why) : nullptr);
  }
  TArray<ADirectionalLight *> Lights;
  if (!Mi || !Texture || Functions.Contains(nullptr) || !CausticLights(*World, Spec.Name, true, Lights)) {
    Transaction.TakeBack(); // a texture or light already changed in memory goes back too; saved asset files stay assets
    return Fail(Why.IsEmpty() ? FString(TEXT("the glass's assets or lights could not be made")) : Why, TEXT("SPAWN_FAILED"));
  }
  // Beer-Lambert over the mean chord: what the engine's single transmittance colour stands for across the whole glass.
  FLinearColor Transmittance;
  for (int32 C = 0; C < 3; ++C) {
    const double Sigma = McpGlassOptics::Absorption((&Spec.Tint.R)[C], Spec.ThicknessCm);
    (&Transmittance.R)[C] = float(FMath::Exp(-Sigma * Caustic.MeanChordCm));
  }
  Transmittance.A = 1;
  Mi->Modify();
  WriteGlassParams(*Mi, Caustic.Index, Transmittance);
  Mi->PostEditChange();
  for (int32 C = 0; C < 3; ++C) {
    Functions[C]->Modify();
    WriteCausticParams(*Functions[C], Caustic, *Texture, C);
    Functions[C]->PostEditChange();
  }
  for (UMaterialInstanceConstant *Asset : {Mi, Functions[0], Functions[1], Functions[2]}) {
    if (!McpSafeAssetSave(Asset)) {
      Transaction.TakeBack(); // the instances' new numbers and any light made: an earlier glass keeps the look it had
      return Fail(FString::Printf(TEXT("%s could not be saved"), *Asset->GetPathName()), TEXT("SAVE_FAILED"));
    }
  }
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
  AimCausticLights(Lights, Sun, Caustic, Functions);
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
  McpLightingMood::FSpec ViewSpec;
  McpLightingMood::FView View;
  FString LookWhy, LookCode;
  if (McpLightingMood::ReadView(Payload, ViewSpec, LookWhy) && McpLightingMood::ResolveView(ViewSpec, View, LookWhy)) {
    if (const TSharedPtr<FJsonObject> Kept = McpLightingMood::KeepLook(*World, View, Payload, LookNameFor(Spec.Name), LookWhy, LookCode)) {
      Report->SetObjectField(TEXT("look"), Kept);
      McpPlayTests::KeepCompiledInto(*Report, Payload, TEXT("build_environment.compile_glass"),
                                     Kept->GetBoolField(TEXT("kept")) ? TArray<FString>{FString::Printf(TEXT("inPlay pose looksLike %s"), *Kept->GetStringField(TEXT("name")))} : TArray<FString>(),
                                     1.5);
    } else if (!LookWhy.IsEmpty()) {
      Report->SetStringField(TEXT("lookError"), FString::Printf(TEXT("%s: %s"), *LookCode, *LookWhy));
    }
  }
  Report->SetObjectField(TEXT("caustics"), Describe(Spec, Caustic));
  Report->GetObjectField(TEXT("caustics"))->SetArrayField(TEXT("offCausticChannel"), OffNames);
  Report->SetStringField(TEXT("instance"), Mi->GetPathName());
  Report->SetStringField(TEXT("texture"), Texture->GetPathName());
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
                                FString::Printf(TEXT("Glass %s (%s): %d of %d photons on the glass landed on %d surfaces, %.0f%% of its light through%s; proof %s."), *Spec.Name,
                                                *Spec.Glass, Caustic.Landed / 3, Caustic.OnGlass, Receivers, 100 * Caustic.Transmitted.Y, *Shade, *Verdict),
                                Report);
  return true;
}
