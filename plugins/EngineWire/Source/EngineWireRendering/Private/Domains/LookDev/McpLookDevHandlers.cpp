// Copyright (c) 2025 EngineWire Contributors
// compile_measured_material and audit_measured_material (build_environment). Compile reads a MERL measurement, fits the
// Substrate slab to it at the training light elevations, writes the kept instance and proves it with the audit: the
// engine's sphere against the measurement under each held-out light (McpLookDev.h).
#include "Domains/LookDev/McpLookDev.h"
#include "EngineWireSubsystem.h"
#include "Core/Routing/McpConsolidatedActionRouting.h"
#include "Foundation/BridgeHelpers/Security/McpProjectPaths.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Foundation/McpScopedEditorTransaction.h"
#include "Safety/McpSafeOperationsAssetSave.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Editor.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Misc/Paths.h"

using McpSafeOperations::McpSafeAssetSave;

namespace McpLookDev {
// The audit: the instance's slab against the measurement under each held-out light, and the fit's own error there.
TSharedPtr<FJsonObject> Audit(const TSharedPtr<FJsonObject> &Payload, FString &OutWhy, FString &OutCode) {
  using namespace McpLookDev::Request;
  if (!SlabAvailable(OutWhy)) {
    OutCode = TEXT("SUBSTRATE_UNAVAILABLE");
    return nullptr;
  }
  FMerl Merl;
  if (!LoadMeasurement(Payload, Merl, OutWhy, OutCode)) {
    return nullptr;
  }
  FString Path;
  Payload->TryGetStringField(TEXT("material"), Path);
  if (Path.IsEmpty()) {
    Path = FString(Folder) / (TEXT("MI_Measured_") + Merl.Name());
  }
  if (!Path.Contains(TEXT("."))) {
    Path += TEXT(".") + FPaths::GetBaseFilename(Path);
  }
  UMaterialInstanceConstant *Mi = LoadObject<UMaterialInstanceConstant>(nullptr, *Path, nullptr, LOAD_NoWarn | LOAD_Quiet);
  if (Mi && !McpCapabilityPrincipal::ActiveRequestPermitsObject(Mi)) {
    OutWhy = FString::Printf(TEXT("material: %s is outside your allowed paths"), *Mi->GetPathName());
    OutCode = TEXT("PATH_NOT_PERMITTED");
    return nullptr;
  }
  FSlab Slab;
  if (!Mi || !ReadSlab(*Mi, Slab)) {
    OutWhy = FString::Printf(TEXT("material: no look-dev slab instance at %s"), *Path);
    OutCode = TEXT("MATERIAL_NOT_FOUND");
    return nullptr;
  }
  FFitOptions Options;
  Options.Shading = PlatformShading();
  double Threshold = -1, Tolerance = 0.1, Size = 256;
  FString FramesDir;
  Payload->TryGetStringField(TEXT("framesDir"), FramesDir);
  if (!FramesDir.IsEmpty()) {
    FString ProjectDir = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
    FPaths::NormalizeDirectoryName(ProjectDir);
    FramesDir.ReplaceInline(TEXT("{project_dir}"), *ProjectDir, ESearchCase::IgnoreCase);
    FString ResolvedFramesDir, PathError;
    if (!McpResolveProjectFilePath(FramesDir, ResolvedFramesDir, PathError)) {
      OutWhy = FString::Printf(TEXT("framesDir: %s"), *PathError);
      OutCode = TEXT("SECURITY_VIOLATION");
      return nullptr;
    }
    FramesDir = ResolvedFramesDir;
  }
  Payload->TryGetNumberField(TEXT("flipThreshold"), Threshold);
  Payload->TryGetNumberField(TEXT("exposureTolerance"), Tolerance);
  if (Tolerance < 0.001 || Tolerance > 4) {
    OutWhy = TEXT("exposureTolerance: 0.001 to 4");
    OutCode = TEXT("INVALID_ARGUMENT");
    return nullptr;
  }
  Payload->TryGetNumberField(TEXT("frameSize"), Size);
  Payload->TryGetNumberField(TEXT("tau"), Options.Tau);
  if (Options.Tau <= 0) {
    OutWhy = TEXT("tau: above 0");
    OutCode = TEXT("INVALID_ARGUMENT");
    return nullptr;
  }
  if (!ReadAngles(Payload, TEXT("heldOutLightAngles"), Options.HeldOutAngles, OutWhy)) {
    OutCode = TEXT("INVALID_ARGUMENT");
    return nullptr;
  }
  const TSharedPtr<FJsonObject> Report = MakeShared<FJsonObject>();
  Report->SetStringField(TEXT("material"), Mi->GetPathName());
  Report->SetStringField(TEXT("measurement"), Merl.Name());
  Report->SetObjectField(TEXT("slab"), DescribeSlab(Slab));
  DescribeShading(*Report, Options.Shading);
  int32 Samples = 0;
  Report->SetNumberField(TEXT("heldOutError"), Error(Merl, Slab, Options.HeldOutAngles, Options.Tau, Options.Shading, &Samples));
  Report->SetNumberField(TEXT("heldOutSamples"), Samples);
  TArray<TSharedPtr<FJsonValue>> Frames;
  double Worst = 0, WorstEngine = 0;
  int32 Failed = 0;
  FString FailedWhy;
  for (const double E : Options.HeldOutAngles) {
    FFrameJudge J;
    if (!Judge(*Mi, Merl, Slab, Options.Shading, E, Tolerance, FMath::Clamp(int32(Size), 64, 1024), FramesDir, J, OutWhy)) {
      OutCode = TEXT("RENDER_FAILED");
      return nullptr;
    }
    const TSharedPtr<FJsonObject> F = MakeShared<FJsonObject>();
    F->SetNumberField(TEXT("lightAngle"), J.Angle);
    F->SetNumberField(TEXT("flipTolerance"), J.FlipTolerance);
    F->SetNumberField(TEXT("flipMeasured"), J.FlipMeasured);
    F->SetNumberField(TEXT("flipModel"), J.FlipModel);
    F->SetNumberField(TEXT("flipFit"), J.FlipModelVsMeasured);
    F->SetNumberField(TEXT("radianceRatio"), J.Ratio);
    F->SetNumberField(TEXT("pixels"), J.Pixels);
    Frames.Add(MakeShared<FJsonValueObject>(F));
    const double Limit = Threshold >= 0 ? Threshold : J.FlipTolerance;
    F->SetNumberField(TEXT("limit"), Limit);
    F->SetBoolField(TEXT("passed"), J.FlipMeasured <= Limit);
    if (J.FlipMeasured > Limit) {
      ++Failed;
      FailedWhy = FString::Printf(TEXT("under the light %g degrees from the view the engine's sphere differs from the measurement by mean HDR-FLIP %.4f, above %.4f"), E, J.FlipMeasured, Limit);
    }
    Worst = FMath::Max(Worst, J.FlipMeasured);
    WorstEngine = FMath::Max(WorstEngine, J.FlipModel);
  }
  Report->SetArrayField(TEXT("frames"), Frames);
  if (Threshold >= 0) {
    Report->SetNumberField(TEXT("flipThreshold"), Threshold);
  }
  Report->SetNumberField(TEXT("exposureTolerance"), Tolerance);
  Report->SetNumberField(TEXT("worstFlipMeasured"), Worst);
  Report->SetNumberField(TEXT("worstFlipModel"), WorstEngine);
  Report->SetNumberField(TEXT("failed"), Failed);
  Report->SetStringField(TEXT("verdict"), Failed == 0 ? TEXT("pass") : TEXT("fail"));
  if (Failed > 0) {
    Report->SetStringField(TEXT("why"), FailedWhy);
  }
  return Report;
}
} // namespace McpLookDev

bool McpLookDevHandlers::HandleLookDev(UEngineWireSubsystem &Bridge, const FString &RequestId, const TSharedPtr<FJsonObject> &Payload, TSharedPtr<FMcpBridgeWebSocket> Socket) {
  using namespace McpLookDev;
  using namespace McpLookDev::Request;
  const auto Fail = [&](const FString &Why, const FString &Code) {
    Bridge.SendAutomationError(Socket, RequestId, Why, Code);
    return true;
  };
  if (GEditor && McpHandlerUtils::IsPlaySessionRunning() && !GEditor->bIsSimulatingInEditor) {
    return Fail(TEXT("Measured materials are compiled in the editor: stop Play In Editor first."), TEXT("PIE_ACTIVE"));
  }
  FString Why, Code;
  if (McpConsolidatedActions::GetPayloadSubAction(Payload) != TEXT("compile_measured_material")) {
    const TSharedPtr<FJsonObject> Report = Audit(Payload, Why, Code);
    if (Report) {
      McpHandlerUtils::MarkNoAssetsChanged(Report);
    }
    Bridge.SendAutomationResponse(Socket, RequestId, Report.IsValid(), Report ? FString::Printf(TEXT("Measured material audited: %s"), *Report->GetStringField(TEXT("verdict"))) : Why,
                                  Report, Report ? FString() : Code);
    return true;
  }
  if (!SlabAvailable(Why)) {
    return Fail(Why, TEXT("SUBSTRATE_UNAVAILABLE"));
  }
  FMerl Merl;
  if (!LoadMeasurement(Payload, Merl, Why, Code)) {
    return Fail(Why, Code);
  }
  FString Name = Merl.Name();
  Payload->TryGetStringField(TEXT("name"), Name);
  Name = Name.Replace(TEXT("-"), TEXT("_"));
  if (!ValidName(Name)) {
    return Fail(TEXT("name: letters, digits, '_' and '-', at most 64"), TEXT("INVALID_ARGUMENT"));
  }
  FFitOptions Options;
  Options.Shading = PlatformShading();
  double Iterations = Options.MaxIterations;
  Payload->TryGetNumberField(TEXT("tau"), Options.Tau);
  Payload->TryGetNumberField(TEXT("maxIterations"), Iterations);
  Options.MaxIterations = FMath::Clamp(int32(Iterations), 1, 500);
  if (!ReadAngles(Payload, TEXT("trainLightAngles"), Options.TrainAngles, Why) || !ReadAngles(Payload, TEXT("heldOutLightAngles"), Options.HeldOutAngles, Why)) {
    return Fail(Why, TEXT("INVALID_ARGUMENT"));
  }
  // Held out means unseen: a held-out frame reading a theta_d bin a training frame reads (5 and 5.1 degrees share one)
  // would be scored on data the fit saw.
  for (const double E : Options.HeldOutAngles) {
    const FIntPoint Held = FMerl::ThetaDBins(E);
    for (const double T : Options.TrainAngles) {
      const FIntPoint Seen = FMerl::ThetaDBins(T);
      if (Held.X <= Seen.Y && Seen.X <= Held.Y) {
        return Fail(FString::Printf(TEXT("heldOutLightAngles: %g reads the measurement's theta_d bins %d-%d, as the training light angle %g does (%d-%d); "
                                         "a frame at an angle is the theta_d = angle / 2 slice, in 1-degree bins, so hold out angles whose slices share no bin with a training one"),
                                    E, Held.X, Held.Y, T, Seen.X, Seen.Y),
                    TEXT("INVALID_ARGUMENT"));
      }
    }
  }
  FFitReport Fitted;
  if (!Fit(Merl, Options, Fitted, Why)) {
    return Fail(Why, TEXT("FIT_FAILED"));
  }
  for (const FString &AssetPath : {FString(Folder) / TEXT("M_LookDevSlab"), FString(Folder) / (TEXT("MI_Measured_") + Name)}) {
    if (!McpCapabilityPrincipal::ActiveRequestPermitsPath(AssetPath)) {
      return Fail(FString::Printf(TEXT("Compiling the measurement would change %s, outside your allowed paths. Nothing was changed."), *AssetPath), TEXT("PATH_NOT_PERMITTED"));
    }
  }
  UMaterialInstanceConstant *Mi = SlabInstance(Name, Why);
  if (!Mi) {
    return Fail(Why, TEXT("MATERIAL_FAILED"));
  }
  // The instance is saved to disk, which editor undo cannot take back: declared so, and said so in the answer.
  const FMcpScopedEditorTransaction Transaction(FText::FromString(TEXT("Compile Measured Material")), EMcpMutationDurability::DurablePackageWrite, {Mi});
  FSlab Before;
  const bool bHadSlab = ReadSlab(*Mi, Before); // a durable write opens no undo: the values a failed save strands in memory go back by hand
  UMaterialInterface *const BeforeParent = Mi->Parent;
  WriteSlab(*Mi, Fitted.Slab);
  if (!McpSafeAssetSave(Mi)) {
    if (bHadSlab) {
      WriteSlab(*Mi, Before);
    }
    if (BeforeParent && Mi->Parent != BeforeParent) {
      Mi->SetParentEditorOnly(BeforeParent);
    }
    return Fail(FString::Printf(TEXT("%s could not be saved; its previous values were kept in memory"), *Mi->GetPathName()), TEXT("SAVE_FAILED"));
  }
  const TSharedPtr<FJsonObject> Asked = MakeShared<FJsonObject>();
  Asked->Values = Payload->Values;
  Asked->SetStringField(TEXT("material"), Mi->GetPathName());
  const TSharedPtr<FJsonObject> Proof = Audit(Asked, Why, Code);
  const TSharedPtr<FJsonObject> Report = MakeShared<FJsonObject>();
  Transaction.DescribeInto(Report);
  Report->SetStringField(TEXT("instance"), Mi->GetPathName());
  Report->SetObjectField(TEXT("slab"), DescribeSlab(Fitted.Slab));
  const TSharedPtr<FJsonObject> FitJson = MakeShared<FJsonObject>();
  FitJson->SetNumberField(TEXT("trainError"), Fitted.TrainError);
  FitJson->SetNumberField(TEXT("heldOutError"), Fitted.HeldOutError);
  FitJson->SetNumberField(TEXT("samples"), Fitted.Samples);
  FitJson->SetNumberField(TEXT("iterations"), Fitted.Iterations);
  FitJson->SetNumberField(TEXT("starts"), Fitted.Starts);
  FitJson->SetNumberField(TEXT("seconds"), Fitted.Seconds);
  FitJson->SetNumberField(TEXT("tau"), Options.Tau);
  DescribeShading(*FitJson, Options.Shading);
  Report->SetObjectField(TEXT("fit"), FitJson);
  const FString Verdict = Proof ? Proof->GetStringField(TEXT("verdict")) : TEXT("inconclusive");
  Report->SetStringField(TEXT("verdict"), Verdict);
  if (Proof) {
    Report->SetObjectField(TEXT("proof"), Proof);
  } else {
    Report->SetStringField(TEXT("proofError"), FString::Printf(TEXT("%s: %s"), *Code, *Why));
  }
  Bridge.SendAutomationResponse(Socket, RequestId, true,
                                FString::Printf(TEXT("Measured material %s: slab fitted to %d samples (held-out error %.4f), proof %s."), *Name, Fitted.Samples, Fitted.HeldOutError, *Verdict),
                                Report);
  return true;
}
