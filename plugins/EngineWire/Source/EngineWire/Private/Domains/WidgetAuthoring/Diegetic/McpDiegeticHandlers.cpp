// Copyright (c) 2025 EngineWire Contributors
// compile_diegetic_hud and audit_diegetic_hud (manage_blueprint). Compile lays the widget out for its size, solves the
// scale its smallest text needs to be read at readDistance on the narrowest screen, writes the Widget Component and its
// recipe onto the Actor Blueprint, and proves the result with the audit.
#include "Domains/BlueprintGraph/Behaviour/McpBPBehaviour.h"
#include "Domains/Play/Tests/McpPlayTests.h"
#include "Domains/WidgetAuthoring/Diegetic/McpDiegetic.h"
#include "Domains/WidgetAuthoring/McpWidgetActions.h"
#include "Domains/WidgetAuthoring/Support/McpWidgetBPLoading.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPAssetLoad.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"

#include "Engine/Blueprint.h"
#include "Misc/App.h"
#include "GameFramework/Actor.h"
#include "WidgetBlueprint.h"

namespace WidgetAuthoringHandlers {
bool HandleWidgetAuthoringDiegetic(UEngineWireSubsystem &Bridge, const FString &RequestId, const FString &SubAction, const TSharedPtr<FJsonObject> &Payload,
                                   TSharedPtr<FMcpBridgeWebSocket> Socket, TSharedPtr<FJsonObject> ResultJson) {
  using namespace McpDiegetic;
  const bool bCompile = SubAction.Equals(TEXT("compile_diegetic_hud"), ESearchCase::IgnoreCase);
  if (!bCompile && !SubAction.Equals(TEXT("audit_diegetic_hud"), ESearchCase::IgnoreCase)) {
    return false;
  }
  const auto Fail = [&](const FString &Why, const FString &Code) {
    Bridge.SendAutomationError(Socket, RequestId, Why, Code);
    return true;
  };
  UWorld *World = McpHandlerUtils::GetEditorWorld();
  if (!World) {
    return Fail(TEXT("No editor world"), TEXT("EDITOR_NOT_READY"));
  }
  FString Normalized, Why, Code;
  UBlueprint *Actor = LoadBlueprintAsset(GetJsonStringField(Payload, TEXT("blueprintPath")), Normalized, Why);
  if (!Actor) {
    return Fail(Why.IsEmpty() ? TEXT("blueprintPath must name the Actor Blueprint that carries the HUD") : Why, TEXT("BLUEPRINT_NOT_FOUND"));
  }
  if (!Actor->ParentClass || !Actor->ParentClass->IsChildOf(AActor::StaticClass()) || !Actor->SimpleConstructionScript) {
    return Fail(FString::Printf(TEXT("%s is not an Actor Blueprint: a diegetic HUD is a component of an actor in the world"), *Actor->GetName()), TEXT("NOT_AN_ACTOR_BLUEPRINT"));
  }
  if (!bCompile) {
    const TSharedPtr<FJsonObject> Audit = McpDiegetic::Audit(*World, *Actor, Payload, Why, Code);
    if (Audit) {
      McpHandlerUtils::MarkNoAssetsChanged(Audit);
    }
    Bridge.SendAutomationResponse(Socket, RequestId, Audit.IsValid(), Audit ? FString::Printf(TEXT("Diegetic HUD audited: %s"), *GetJsonStringField(Audit, TEXT("verdict"))) : Why,
                                  Audit, Audit ? FString() : Code);
    return true;
  }
  UWidgetBlueprint *Widget = WidgetAuthoringHelpers::LoadWidgetBlueprint(GetJsonStringField(Payload, TEXT("widgetPath")));
  if (!Widget) {
    return Fail(TEXT("widgetPath must name the Widget Blueprint to show"), TEXT("NOT_FOUND"));
  }
  FSpec Spec;
  if (!ReadSpec(Payload, Spec, Why)) {
    return Fail(Why, TEXT("INVALID_ARGUMENT"));
  }
  FIntPoint Draw = Spec.DrawSize;
  // The desired size is measured by laying the widget out where it is drawn, which an editor that does not render cannot.
  if (Draw == FIntPoint::ZeroValue && !FApp::CanEverRender()) {
    return Fail(TEXT("This editor does not render (-nullrhi), so the widget's own size cannot be measured: give drawSize, or run it in an editor that renders."),
                TEXT("NO_RENDERER"));
  }
  if (Draw == FIntPoint::ZeroValue && !DesiredSize(*Widget, Draw, Why)) {
    return Fail(Why, TEXT("INVALID_ARGUMENT"));
  }
  const FTextScan Texts = ReadTexts(*Widget);
  FOptics Optics;
  if (!ReadOptics(Spec, Optics, Why)) {
    return Fail(Why, TEXT("INVALID_ARGUMENT"));
  }
  // On the screen the text keeps its size: its points and the DPI scale decide, and a font too small is refused.
  for (const FIntPoint &Screen : Spec.bScreen && Texts.Smallest > 0 ? Spec.Resolutions : TArray<FIntPoint>()) {
    const double Px = ScreenTextPixels(Texts.Smallest, Screen);
    if (Px + 1e-6 < Spec.MinTextPixels) {
      return Fail(FString::Printf(TEXT("%s (%g pt) is %.1f px on a %dx%d screen (the project's DPI scale there is %.2f), under minTextPixels %g: make it at least %g pt"),
                                  *Texts.SmallestName, Texts.Smallest, Px, Screen.X, Screen.Y, DpiScale(Screen), Spec.MinTextPixels,
                                  FMath::CeilToDouble(Spec.MinTextPixels / ScreenTextPixels(1.0, Screen))),
                  TEXT("TEXT_TOO_SMALL"));
    }
  }
  // In the world the screen that shows the text smallest sets the scale, rounded up so the text is never under the size asked.
  double Scale = Texts.Smallest > 0 && !Spec.bScreen ? 0.0 : 1.0;
  FIntPoint Worst = Spec.Resolutions[0];
  for (const FIntPoint &Screen : Texts.Smallest > 0 && !Spec.bScreen ? Spec.Resolutions : TArray<FIntPoint>()) {
    const double Need = FMath::CeilToDouble(ScaleFor(Texts.Smallest, Spec.MinTextPixels, Spec.ReadDistance, Optics, Screen) * 1e4) / 1e4;
    Worst = Need > Scale ? Screen : Worst;
    Scale = FMath::Max(Scale, Need);
  }
  if (!Spec.bScreen && Draw.X * Scale > Spec.MaxWidth) {
    return Fail(FString::Printf(TEXT("To read %s (%g pt) at %g px from %g cm on a %dx%d screen, the panel must be %.0f cm wide, over maxWidth %g: give a shorter "
                                     "readDistance, larger text, a smaller widget or a larger maxWidth"),
                                *Texts.SmallestName, Texts.Smallest, Spec.MinTextPixels, Spec.ReadDistance, Worst.X, Worst.Y, Draw.X * Scale, Spec.MaxWidth),
                TEXT("PANEL_TOO_LARGE"));
  }
  const McpBlueprintBehaviour::FSnapshot Before = McpBlueprintBehaviour::TakeSnapshot(Actor);
  if (!WriteComponent(*Actor, *Widget, Spec, Draw, Scale, Why)) {
    return Fail(Why, TEXT("COMPONENT_FAILED"));
  }
  McpBlueprintBehaviour::FAuthorResult R = McpBlueprintBehaviour::Author(Bridge, RequestId, Socket, Actor->GetPathName(), Recipe(Spec, Optics, Scale), &Before);
  if (!R.bApplied) {
    Bridge.SendAutomationResponse(Socket, RequestId, false, R.Message, R.Report, R.ErrorCode);
    return true;
  }
  const TSharedPtr<FJsonObject> Proof = McpDiegetic::Audit(*World, *Actor, Payload, Why, Code);
  if (!Proof) {
    return Fail(FString::Printf(TEXT("The HUD was written, but the proof could not run: %s"), *Why), Code);
  }
  const TSharedPtr<FJsonObject> Report = R.Report;
  for (const TCHAR *Field : {TEXT("results"), TEXT("nodeIds"), TEXT("stepCount"), TEXT("succeeded")}) {
    Report->RemoveField(Field);
  }
  for (const TCHAR *Field : {TEXT("component"), TEXT("widgetPath"), TEXT("space"), TEXT("facing"), TEXT("scale"), TEXT("drawSize"), TEXT("panelSize"), TEXT("readDistance"), TEXT("fadeDistance"),
                             TEXT("smallestText"), TEXT("smallestPoints"), TEXT("legible"), TEXT("fieldOfView"), TEXT("cameraAspectRatio"),
                             TEXT("keeps")}) {
    if (Proof->HasField(Field)) {
      Report->SetField(Field, Proof->TryGetField(Field));
    }
  }
  const FString Verdict = GetJsonStringField(Proof, TEXT("verdict"));
  Report->SetStringField(TEXT("verdict"), Verdict);
  Report->SetObjectField(TEXT("proof"), Proof);
  McpPlayTests::KeepCompiledInto(*Report, Payload, TEXT("manage_blueprint.compile_diegetic_hud"), Actor->GeneratedClass ? McpDiegetic::PlayFacts(*World, *Actor->GeneratedClass.Get(), Spec) : TArray<FString>(), 3.0);
  const FString Shown = Spec.bScreen ? FString::Printf(TEXT("on the screen, shown to %g cm"), Spec.ReadDistance)
                                      : FString::Printf(TEXT("scaled %g (%.0f x %.0f cm), read to %g cm, %s"), Scale, Draw.X * Scale, Draw.Y * Scale, Spec.ReadDistance, FacingName(Spec.Facing));
  Bridge.SendAutomationResponse(Socket, RequestId, true,
                                FString::Printf(TEXT("Diegetic HUD %s on %s: %s at %dx%d, %s; proof %s."), *Spec.Component, *Actor->GetName(), *Widget->GetName(), Draw.X, Draw.Y, *Shown, *Verdict),
                                Report);
  return true;
}
} // namespace WidgetAuthoringHandlers
