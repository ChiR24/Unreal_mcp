// Copyright (c) 2025 EngineWire Contributors
// compile_measured_material and audit_measured_material (build_environment). Compile reads a MERL measurement, fits the
// Substrate slab to it at the training light elevations, writes the kept instance and proves it with the audit: the
// engine's sphere against the measurement under each held-out light (McpLookDev.h).
#include "Domains/LookDev/McpLookDev.h"
#include "EngineWireSubsystem.h"
#include "Core/Routing/McpConsolidatedActionRouting.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Foundation/McpScopedEditorTransaction.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Editor.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"

namespace McpLookDev {
// The audit: the instance's slab against the measurement under each held-out light, and the fit's own error there.
TSharedPtr<FJsonObject> AuditAgainst(const FMerl &Merl, const TSharedPtr<FJsonObject> &Payload, FString &OutWhy, FString &OutCode) {
  using namespace McpLookDev::Request;
  FJudgeOptions Options;
  if (!ReadJudge(Payload, Options, OutWhy, OutCode)) {
    return nullptr;
  }
  if (!FramesMeasured(Merl, Options.Angles, Options.Tau, TEXT("heldOutLightAngles"), OutWhy)) {
    OutCode = TEXT("INVALID_ARGUMENT");
    return nullptr;
  }
  FString Path;
  Payload->TryGetStringField(TEXT("material"), Path);
  if (Path.IsEmpty()) {
    Path = SlabInstancePackage(Merl.Name()); // as compile names it
  }
  if (!Path.Contains(TEXT("."))) {
    Path += TEXT(".") + FPaths::GetBaseFilename(Path);
  }
  // The default instance is the handler's choice, after the gate checked what the request named: held to the caller's
  // paths as well, and asked before it is loaded.
  if (!McpCapabilityPrincipal::ActiveRequestPermitsPath(FPackageName::ObjectPathToPackageName(Path))) {
    OutWhy = FString::Printf(TEXT("material: %s is outside the paths this caller may use"), *Path);
    OutCode = TEXT("PATH_NOT_PERMITTED");
    return nullptr;
  }
  UMaterialInstanceConstant *Mi = LoadObject<UMaterialInstanceConstant>(nullptr, *Path, nullptr, LOAD_NoWarn | LOAD_Quiet);
  // The slab is read through the instance's parents (a value it does not set is its parent's): each held to the caller.
  for (const UMaterialInterface *Up = Mi ? Mi->Parent.Get() : nullptr; Up; Up = Cast<UMaterialInstance>(Up) ? Cast<UMaterialInstance>(Up)->Parent.Get() : nullptr) {
    if (!McpCapabilityPrincipal::ActiveRequestPermitsReferenceTo(Up)) {
      OutWhy = FString::Printf(TEXT("material: %s is an instance of a material outside the paths this caller may use"), *Path);
      OutCode = TEXT("PATH_NOT_PERMITTED");
      return nullptr;
    }
  }
  FSlab Slab;
  if (!Mi || !ReadSlab(*Mi, Slab)) {
    OutWhy = FString::Printf(TEXT("material: no look-dev slab instance at %s"), *Path);
    OutCode = TEXT("MATERIAL_NOT_FOUND");
    return nullptr;
  }
  const FShading Shading = PlatformShading();
  const TSharedPtr<FJsonObject> Report = MakeShared<FJsonObject>();
  Report->SetStringField(TEXT("material"), Mi->GetPathName());
  Report->SetStringField(TEXT("measurement"), Merl.Name());
  Report->SetObjectField(TEXT("slab"), DescribeSlab(Slab));
  DescribeShading(*Report, Shading);
  int32 Samples = 0;
  Report->SetNumberField(TEXT("heldOutError"), Error(Merl, Slab, Options.Angles, Options.Tau, Shading, &Samples));
  Report->SetNumberField(TEXT("heldOutSamples"), Samples);
  TArray<TSharedPtr<FJsonValue>> Frames;
  double Worst = 0, WorstEngine = 0;
  int32 Failed = 0;
  FString FailedWhy;
  for (int32 Index = 0; Index < Options.Angles.Num(); ++Index) {
    FFrameJudge J;
    if (!Judge(*Mi, Merl, Slab, Shading, Index, Options, J, OutWhy)) {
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
    if (!J.Files.IsEmpty()) {
      F->SetArrayField(TEXT("files"), McpHandlerUtils::ToJsonStringArray(J.Files));
    }
    Frames.Add(MakeShared<FJsonValueObject>(F));
    const double Limit = Options.Threshold >= 0 ? Options.Threshold : J.FlipTolerance;
    F->SetNumberField(TEXT("limit"), Limit);
    F->SetBoolField(TEXT("passed"), J.FlipMeasured <= Limit);
    if (J.FlipMeasured > Limit) {
      ++Failed;
      FailedWhy = FString::Printf(TEXT("under the light %g degrees from the view the engine's sphere differs from the measurement by mean HDR-FLIP %.4f, above %.4f"), J.Angle,
                                  J.FlipMeasured, Limit);
    }
    Worst = FMath::Max(Worst, J.FlipMeasured);
    WorstEngine = FMath::Max(WorstEngine, J.FlipModel);
  }
  Report->SetArrayField(TEXT("frames"), Frames);
  if (Options.Threshold >= 0) {
    Report->SetNumberField(TEXT("flipThreshold"), Options.Threshold);
  }
  Report->SetNumberField(TEXT("exposureTolerance"), Options.Tolerance);
  Report->SetNumberField(TEXT("worstFlipMeasured"), Worst);
  Report->SetNumberField(TEXT("worstFlipModel"), WorstEngine);
  Report->SetNumberField(TEXT("failed"), Failed);
  Report->SetStringField(TEXT("verdict"), Failed == 0 ? TEXT("pass") : TEXT("fail"));
  if (Failed > 0) {
    Report->SetStringField(TEXT("why"), FailedWhy);
  }
  return Report;
}

TSharedPtr<FJsonObject> Audit(const TSharedPtr<FJsonObject> &Payload, FString &OutWhy, FString &OutCode) {
  if (!SlabAvailable(OutWhy)) {
    OutCode = TEXT("SUBSTRATE_UNAVAILABLE");
    return nullptr;
  }
  FMerl Merl;
  return Request::LoadMeasurement(Payload, Merl, OutWhy, OutCode) ? AuditAgainst(Merl, Payload, OutWhy, OutCode) : nullptr;
}
} // namespace McpLookDev

bool McpLookDevHandlers::HandleLookDev(UEngineWireSubsystem &Bridge, const FString &RequestId, const TSharedPtr<FJsonObject> &Payload, TSharedPtr<FMcpBridgeWebSocket> Socket) {
  using namespace McpLookDev;
  using namespace McpLookDev::Request;
  const auto Fail = [&](const FString &Why, const FString &Code) {
    Bridge.SendAutomationError(Socket, RequestId, Why, Code);
    return true;
  };
  if (McpHandlerUtils::IsPlaySessionRunning() && !GEditor->bIsSimulatingInEditor) {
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
  // Everything the fit and its proof take is checked here, so a bad request refuses before anything is fitted or written.
  FFitOptions Options;
  Options.Shading = PlatformShading();
  FJudgeOptions Proof;
  if (!ReadWhole(Payload, TEXT("maxIterations"), 1, 500, Options.MaxIterations, Why) || !ReadAngles(Payload, TEXT("trainLightAngles"), Options.TrainAngles, Why)) {
    return Fail(Why, TEXT("INVALID_ARGUMENT"));
  }
  if (!ReadJudge(Payload, Proof, Why, Code)) {
    return Fail(Why, Code);
  }
  Options.Tau = Proof.Tau;
  Options.HeldOutAngles = Proof.Angles;
  // Held out means unseen: a proof frame reading a theta_d bin a training frame reads (5 and 5.1 degrees share one)
  // would be scored on data the fit saw. A training frame is one slice; the proof's sphere, seen in perspective, reads
  // theta_d over its angle +- ProofSpread() / 2.
  for (const double E : Options.HeldOutAngles) {
    const FIntPoint Held = FMerl::ThetaDBins(E, ProofSpread());
    for (const double T : Options.TrainAngles) {
      const FIntPoint Seen = FMerl::ThetaDBins(T);
      if (Held.X <= Seen.Y && Seen.X <= Held.Y) {
        return Fail(FString::Printf(TEXT("heldOutLightAngles: the proof frame at %g reads the measurement's theta_d bins %d-%d, and the training light angle %g reads %d-%d; "
                                         "a training frame is the theta_d = angle / 2 slice and a proof frame every slice within %.2f degrees of its angle, over 2, in 1-degree "
                                         "bins, so hold out angles whose bins share none with a training one"),
                                    E, Held.X, Held.Y, T, Seen.X, Seen.Y, ProofSpread()),
                    TEXT("INVALID_ARGUMENT"));
      }
    }
  }
  if (!FramesMeasured(Merl, Options.TrainAngles, Options.Tau, TEXT("trainLightAngles"), Why) ||
      !FramesMeasured(Merl, Options.HeldOutAngles, Options.Tau, TEXT("heldOutLightAngles"), Why)) {
    return Fail(Why, TEXT("INVALID_ARGUMENT"));
  }
  // The shared parent and the instance lie in a default folder the gate never saw: a path-restricted caller changes
  // neither outside its paths, refused before either is made, rebuilt or written; nor is an asset compile did not keep
  // there written over.
  for (const FString &Package : {SlabParentPackage(), SlabInstancePackage(Name)}) {
    if (!McpCapabilityPrincipal::ActiveRequestPermitsPath(Package)) {
      return Fail(FString::Printf(TEXT("%s is outside the paths this caller may use. Nothing was changed."), *Package), TEXT("PATH_NOT_PERMITTED"));
    }
  }
  if (!SlabInstanceFree(Name, Why, Code)) {
    return Fail(Why, Code);
  }
  FFitReport Fitted;
  if (!Fit(Merl, Options, Fitted, Why)) {
    return Fail(Why, TEXT("FIT_FAILED"));
  }
  UMaterial *Parent = SlabParent(Why);
  bool bMade = false;
  UMaterialInstanceConstant *Mi = Parent ? SlabInstance(Name, bMade, Why) : nullptr;
  if (!Mi) {
    return Fail(Why, TEXT("MATERIAL_FAILED"));
  }
  // The instance is saved to disk, which editor undo cannot take back: declared so, and said so in the answer.
  const FMcpScopedEditorTransaction Transaction(FText::FromString(TEXT("Compile Measured Material")), EMcpMutationDurability::DurablePackageWrite, {Mi});
  const FString InstancePath = Mi->GetPathName();
  if (!KeepSlab(*Mi, bMade, *Parent, Fitted.Slab)) {
    return Fail(FString::Printf(TEXT("%s could not be saved; the instance was put back as it was"), *InstancePath), TEXT("SAVE_FAILED"));
  }
  const TSharedPtr<FJsonObject> Asked = MakeShared<FJsonObject>();
  Asked->Values = Payload->Values;
  Asked->SetStringField(TEXT("material"), Mi->GetPathName());
  const TSharedPtr<FJsonObject> Judged = AuditAgainst(Merl, Asked, Why, Code); // the measurement the fit was made to
  const TSharedPtr<FJsonObject> Report = MakeShared<FJsonObject>();
  Transaction.DescribeInto(Report);
  Report->SetStringField(TEXT("instance"), Mi->GetPathName());
  Report->SetObjectField(TEXT("slab"), DescribeSlab(Fitted.Slab));
  const TSharedPtr<FJsonObject> FitJson = MakeShared<FJsonObject>();
  FitJson->SetNumberField(TEXT("trainError"), Fitted.TrainError);
  FitJson->SetNumberField(TEXT("heldOutError"), Fitted.HeldOutError);
  FitJson->SetNumberField(TEXT("samples"), Fitted.Samples);
  FitJson->SetNumberField(TEXT("heldOutSamples"), Fitted.HeldOutSamples);
  FitJson->SetNumberField(TEXT("iterations"), Fitted.Iterations);
  FitJson->SetNumberField(TEXT("starts"), Fitted.Starts);
  FitJson->SetNumberField(TEXT("seconds"), Fitted.Seconds);
  FitJson->SetNumberField(TEXT("tau"), Options.Tau);
  DescribeShading(*FitJson, Options.Shading);
  Report->SetObjectField(TEXT("fit"), FitJson);
  const FString Verdict = Judged ? Judged->GetStringField(TEXT("verdict")) : TEXT("inconclusive");
  Report->SetStringField(TEXT("verdict"), Verdict);
  if (Judged) {
    Report->SetObjectField(TEXT("proof"), Judged);
  } else {
    Report->SetStringField(TEXT("proofError"), FString::Printf(TEXT("%s: %s"), *Code, *Why));
  }
  Bridge.SendAutomationResponse(Socket, RequestId, true,
                                FString::Printf(TEXT("Measured material %s: slab fitted to %d samples (held-out error %.4f), proof %s."), *Name, Fitted.Samples, Fitted.HeldOutError, *Verdict),
                                Report);
  return true;
}
