// Copyright (c) 2025 EngineWire Contributors
// compile_ui_theme and audit_ui_theme (manage_blueprint). Compile solves the theme from the request (or, when the
// request names no colour, contrast or scale and the theme Blueprint exists, takes the tokens it holds), writes the
// theme Blueprint, applies the theme to each Widget Blueprint named, saves them, and proves the result with the audit.
#include "Domains/WidgetAuthoring/McpWidgetActions.h"
#include "Domains/WidgetAuthoring/Support/McpWidgetBPLoading.h"
#include "Domains/Play/Tests/McpPlayTests.h"
#include "Domains/WidgetAuthoring/Theme/McpUiTheme.h"
#include "Foundation/BridgeHelpers/Security/McpProjectPaths.h"
#include "Foundation/McpCapabilityAuthorization.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPAssetLoad.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/BridgeHelpers/Security/McpAssetPathCanonical.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"

#include "Algo/AnyOf.h"
#include "Engine/Blueprint.h"
#include "WidgetBlueprint.h"

namespace McpUiTheme {
namespace {
constexpr int32 MaxWidgets = 24;
const TCHAR *const SpecFields[] = {TEXT("primaryColor"), TEXT("accentColor"), TEXT("backgroundColor"), TEXT("mode"),          TEXT("minContrast"), TEXT("bodyContrast"),
                                   TEXT("uiContrast"),   TEXT("baseFontSize"), TEXT("scaleRatio"),     TEXT("minFontSize"), TEXT("spacingUnit")};

// widgetPaths as Widget Blueprints; false with OutWhy naming the first that is not one.
bool LoadWidgets(const TSharedPtr<FJsonObject> &Payload, TArray<UWidgetBlueprint *> &Out, FString &OutWhy) {
  const TArray<TSharedPtr<FJsonValue>> *Paths = nullptr;
  Payload->TryGetArrayField(TEXT("widgetPaths"), Paths);
  if (Paths && Paths->Num() > MaxWidgets) {
    OutWhy = FString::Printf(TEXT("widgetPaths takes at most %d Widget Blueprints; got %d"), MaxWidgets, Paths->Num());
    return false;
  }
  for (const TSharedPtr<FJsonValue> &Each : Paths ? *Paths : TArray<TSharedPtr<FJsonValue>>()) {
    const FString Path = Each.IsValid() && Each->Type == EJson::String ? Each->AsString() : FString();
    UWidgetBlueprint *Widget = Path.IsEmpty() ? nullptr : WidgetAuthoringHelpers::LoadWidgetBlueprint(Path);
    if (!Widget) {
      OutWhy = FString::Printf(TEXT("widgetPaths: '%s' is not a Widget Blueprint"), *Path);
      return false;
    }
    Out.AddUnique(Widget);
  }
  return true;
}
} // namespace

TSharedPtr<FJsonObject> ThemeJson(const FSpec &Spec, const FTheme &T) {
  const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>(), Roles = MakeShared<FJsonObject>();
  for (int32 R = 0; R < RoleCount; ++R) {
    Roles->SetStringField(RoleName(static_cast<ERole>(R)), Hex(T.Colors[R]));
  }
  Out->SetObjectField(TEXT("colors"), Roles);
  Out->SetStringField(TEXT("mode"), Spec.bDark ? TEXT("dark") : TEXT("light"));
  TArray<TSharedPtr<FJsonValue>> Type, Space, Pairs;
  for (int32 I = 0; I < T.TypeScale.Num(); ++I) {
    const TSharedPtr<FJsonObject> Step = MakeShared<FJsonObject>();
    Step->SetStringField(TEXT("name"), TypeName(I));
    Step->SetNumberField(TEXT("points"), T.TypeScale[I]);
    Type.Add(MakeShared<FJsonValueObject>(Step));
  }
  for (const double S : T.SpacingScale) {
    Space.Add(MakeShared<FJsonValueNumber>(S));
  }
  for (const FPair &P : McpUiTheme::Pairs(Spec, T.bBodyAchieved)) {
    const TSharedPtr<FJsonObject> Pair = MakeShared<FJsonObject>();
    Pair->SetStringField(TEXT("fore"), RoleName(P.Fore));
    Pair->SetStringField(TEXT("back"), RoleName(P.Back));
    Pair->SetNumberField(TEXT("ratio"), FMath::RoundToDouble(Contrast(T[P.Fore], T[P.Back]) * 100.0) / 100.0);
    Pair->SetNumberField(TEXT("min"), P.Min);
    Pairs.Add(MakeShared<FJsonValueObject>(Pair));
  }
  Out->SetArrayField(TEXT("typeScale"), Type);
  Out->SetArrayField(TEXT("spacing"), Space);
  Out->SetArrayField(TEXT("pairs"), Pairs);
  Out->SetBoolField(TEXT("bodyContrastAchieved"), T.bBodyAchieved);
  return Out;
}
} // namespace McpUiTheme

namespace WidgetAuthoringHandlers {
bool HandleWidgetAuthoringTheme(UEngineWireSubsystem &Bridge, const FString &RequestId, const FString &SubAction, const TSharedPtr<FJsonObject> &Payload,
                                TSharedPtr<FMcpBridgeWebSocket> Socket, TSharedPtr<FJsonObject> ResultJson) {
  using namespace McpUiTheme;
  const bool bCompile = SubAction.Equals(TEXT("compile_ui_theme"), ESearchCase::IgnoreCase);
  if (!bCompile && !SubAction.Equals(TEXT("audit_ui_theme"), ESearchCase::IgnoreCase)) {
    return false;
  }
  const auto Fail = [&](const FString &Why, const TCHAR *Code) {
    Bridge.SendAutomationError(Socket, RequestId, Why, Code);
    return true;
  };
  const FString ThemeGiven = GetJsonStringField(Payload, TEXT("themePath"), TEXT("/Game/UI/BP_UITheme"));
  const FString ThemePath = McpRootedContentPath(ThemeGiven);
  if (ThemePath.IsEmpty()) {
    return Fail(McpPathRefusalMessage(TEXT("themePath"), ThemeGiven), McpAuthorizationCodes::PathNotPermitted);
  }
  TArray<UWidgetBlueprint *> Widgets;
  FString Why, Code, Normalized;
  if (!LoadWidgets(Payload, Widgets, Why)) {
    return Fail(Why, TEXT("INVALID_ARGUMENT"));
  }
  UBlueprint *Asset = LoadBlueprintAsset(ThemePath, Normalized, Why);
  if (!bCompile) {
    const TSharedPtr<FJsonObject> Audit = Asset ? McpUiTheme::Audit(*Asset, Widgets, Payload, Why, Code) : nullptr;
    if (!Audit) {
      return Fail(Asset ? Why : FString::Printf(TEXT("No theme Blueprint at %s: compile_ui_theme writes it"), *ThemePath), Asset ? *Code : TEXT("NOT_FOUND"));
    }
    McpHandlerUtils::MarkNoAssetsChanged(Audit);
    Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("UI theme audited: %s"), *GetJsonStringField(Audit, TEXT("verdict"))), Audit);
    return true;
  }
  FSpec Spec;
  FTheme Theme;
  bool bReused = false, bDerived = false;
  if (Asset && !Algo::AnyOf(SpecFields, [&Payload](const TCHAR *Field) { return Payload->HasField(Field); })) {
    bReused = ReadAsset(*Asset, Spec, Theme, &bDerived);
    // Its scales are applied as they stand: one edited by hand off the shape it was written with is refused, not read.
    if (bReused && (Theme.TypeScale.Num() != 7 || Theme.SpacingScale.Num() == 0)) {
      return Fail(FString::Printf(TEXT("The theme Blueprint %s has %d type steps and %d spacing steps where compile_ui_theme writes 7 and 9: "
                                       "pass the theme's fields to solve it again, or fix ThemeTypeScale and ThemeSpacing. Nothing was changed."),
                                  *ThemePath, Theme.TypeScale.Num(), Theme.SpacingScale.Num()),
                  TEXT("INVALID_THEME"));
    }
  }
  if (!bReused && !ReadSpec(Payload, Spec, Why)) {
    return Fail(Why, TEXT("INVALID_ARGUMENT"));
  }
  if (!bReused && !Solve(Spec, Theme, Why)) {
    return Fail(FString::Printf(TEXT("No theme meets the contrast asked: %s"), *Why), TEXT("THEME_IMPOSSIBLE"));
  }
  // A reused theme read with a family it lacked is written back whole, so widget graphs can read that family too.
  Asset = bReused && !bDerived ? Asset : WriteAsset(Bridge, RequestId, ThemePath, Spec, Theme, Why);
  if (!Asset) {
    return Fail(FString::Printf(TEXT("The theme was solved but its Blueprint could not be written: %s"), *Why), TEXT("WRITE_FAILED"));
  }
  TArray<TSharedPtr<FJsonValue>> Applied;
  for (UWidgetBlueprint *Widget : Widgets) {
    const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
    Row->SetStringField(TEXT("widgetPath"), WidgetAuthoringHelpers::WidgetBlueprintPackagePath(Widget));
    Apply(*Widget, Theme, Row);
    const bool bSaved = WidgetAuthoringHelpers::CompileAndSaveWidgetBlueprint(Widget, Row);
    Applied.Add(MakeShared<FJsonValueObject>(Row));
    if (!bSaved) {
      ResultJson->SetStringField(TEXT("themePath"), FPackageName::ObjectPathToPackageName(Asset->GetPathName()));
      ResultJson->SetArrayField(TEXT("widgets"), Applied);
      Bridge.SendAutomationResponse(Socket, RequestId, false, TEXT("Theme application stopped at the first widget that could not be saved. Inspect widgets before retrying."),
                                    ResultJson, TEXT("PARTIAL_FAILURE"));
      return true;
    }
  }
  const TSharedPtr<FJsonObject> Proof = McpUiTheme::Audit(*Asset, Widgets, Payload, Why, Code);
  if (!Proof) {
    return Fail(FString::Printf(TEXT("The theme was written, but the proof could not run: %s"), *Why), *Code);
  }
  const FString Verdict = GetJsonStringField(Proof, TEXT("verdict"));
  ResultJson->SetStringField(TEXT("themePath"), FPackageName::ObjectPathToPackageName(Asset->GetPathName()));
  ResultJson->SetBoolField(TEXT("reused"), bReused);
  ResultJson->SetObjectField(TEXT("theme"), ThemeJson(Spec, Theme));
  ResultJson->SetArrayField(TEXT("widgets"), Applied);
  ResultJson->SetStringField(TEXT("verdict"), Verdict);
  Proof->RemoveField(TEXT("theme"));
  ResultJson->SetObjectField(TEXT("proof"), Proof);
  TArray<McpPlayTests::FSpawn> Screens;
  int32 FactsOmitted = 0;
  const TArray<FString> Facts = PlayFacts(Widgets, Screens, FactsOmitted);
  McpPlayTests::KeepCompiledInto(*ResultJson, Payload, TEXT("manage_blueprint.compile_ui_theme"), Facts, 2.0, Screens);
  if (FactsOmitted > 0) {
    ResultJson->SetNumberField(TEXT("playTestFactsOmitted"), FactsOmitted);
  }
  Bridge.SendAutomationResponse(Socket, RequestId, true,
                                FString::Printf(TEXT("UI theme %s %s (%s, text %s on %s), applied to %d Widget Blueprint(s); proof %s."), *Asset->GetName(),
                                                bReused ? TEXT("reused") : TEXT("solved"), Spec.bDark ? TEXT("dark") : TEXT("light"), *Hex(Theme[ERole::Text]),
                                                *Hex(Theme[ERole::Background]), Widgets.Num(), *Verdict),
                                ResultJson);
  return true;
}
} // namespace WidgetAuthoringHandlers
