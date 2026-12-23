// Copyright (c) 2025 EngineWire Contributors
// A lighting mood's looks (E10, Domains/Inspect/Look/McpLook.h): compile_lighting_mood keeps the frame it lit as a look
// (keepLook), and audit_lighting_mood draws the mood's kept looks again and judges each with FLIP, so a later change
// that alters how the mood renders (a light moved or retinted, a material, the fog, the post) is caught as a visual
// regression and placed on the frame, while one the eye would not see passes.
#include "Domains/Lighting/Mood/McpLightingMood.h"
#include "Domains/Inspect/Look/McpLook.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Misc/App.h"

namespace McpLightingMood {
FString LookName(const FMood &Mood) { return TEXT("Mood_") + Mood.Name; }

bool AsksToKeepLook(const TSharedPtr<FJsonObject> &Payload) {
  const TSharedPtr<FJsonValue> Asked = Payload.IsValid() ? Payload->TryGetField(TEXT("keepLook")) : nullptr;
  return Asked.IsValid() && (Asked->Type == EJson::String || (Asked->Type == EJson::Boolean && Asked->AsBool()));
}

TSharedPtr<FJsonObject> KeepLook(UWorld &World, const FView &Lit, const TSharedPtr<FJsonObject> &Payload, const FString &DefaultName, FString &OutWhy, FString &OutCode) {
  if (!AsksToKeepLook(Payload)) {
    return nullptr;
  }
  const TSharedPtr<FJsonValue> Asked = Payload->TryGetField(TEXT("keepLook"));
  const FString Name = Asked->Type == EJson::String ? Asked->AsString() : DefaultName;
  McpLook::FView View;
  View.Location = Lit.Location;
  View.Rotation = Lit.Rotation;
  View.Fov = float(Lit.Fov);
  // The look at the mood view's aspect, both sides a multiple of 8 (the scene textures are sized in those).
  const int32 Width = FMath::Clamp(GetJsonIntField(Payload, TEXT("lookWidth"), 512), 64, 2048) / 8 * 8;
  View.Size = FIntPoint(Width, FMath::Max(8, FMath::RoundToInt(double(Width) * Lit.Size.Y / FMath::Max(1, Lit.Size.X) / 8.0) * 8));
  double Ppd = 0;
  if (!McpLook::ValidName(Name, OutWhy) || !McpLook::ParseSource(GetJsonStringField(Payload, TEXT("lookSource")), View.Source) ||
      !McpLook::ReadPixelsPerDegree(Payload, View.Size, View.Fov, Ppd, OutWhy)) {
    OutWhy = OutWhy.IsEmpty() ? FString(TEXT("lookSource is ldr or hdr")) : OutWhy;
    OutCode = TEXT("INVALID_ARGUMENT");
    return nullptr;
  }
  const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
  Out->SetStringField(TEXT("name"), Name);
  if (!FApp::CanEverRender()) {
    Out->SetBoolField(TEXT("kept"), false);
    Out->SetStringField(TEXT("why"), TEXT("this editor does not render (-nullrhi), so no look was kept"));
    return Out;
  }
  const McpLook::FSettledCapture Settled = McpLook::CaptureSettled(&World, View, McpLook::DefaultWarmupFrames, Ppd);
  FString Path;
  if (Settled.Pixels.Num() == 0 || !McpLook::Save(Name, View, Settled.Pixels, &World, McpLook::DefaultWarmupFrames, true, Path, OutCode, OutWhy)) {
    OutWhy = Settled.Pixels.Num() == 0 ? FString(TEXT("the view captured nothing")) : OutWhy;
    OutCode = OutCode.IsEmpty() ? FString(TEXT("CAPTURE_FAILED")) : OutCode;
    return nullptr;
  }
  Out->SetBoolField(TEXT("kept"), true);
  Out->SetStringField(TEXT("path"), Path);
  Out->SetNumberField(TEXT("width"), View.Size.X);
  Out->SetNumberField(TEXT("height"), View.Size.Y);
  Out->SetBoolField(TEXT("settled"), Settled.bSettled);
  if (!Settled.NotSettledWhy.IsEmpty()) {
    Out->SetStringField(TEXT("notSettledWhy"), Settled.NotSettledWhy);
  }
  // Two captures of the unchanged level differ by this much here: the floor a later judgement is read against.
  Out->SetNumberField(TEXT("residual"), Settled.Residual);
  return Out;
}

TSharedPtr<FJsonObject> JudgeLooks(UWorld &World, const TSharedPtr<FJsonObject> &Payload, const FString &DefaultName, int32 &OutJudged, int32 &OutChanged, FString &OutDetail) {
  OutJudged = OutChanged = 0;
  if (!GetJsonBoolField(Payload, TEXT("looks"), true)) {
    OutDetail = TEXT("not asked (looks false)");
    return nullptr;
  }
  // The compiler's own look unless the call names others.
  const TSharedPtr<FJsonObject> Asked = MakeShared<FJsonObject>();
  if (Payload.IsValid()) {
    Asked->Values = Payload->Values;
  }
  if (McpHandlerUtils::GetStringArrayField(Asked, TEXT("lookNames")).Num() == 0) {
    Asked->SetArrayField(TEXT("lookNames"), {MakeShared<FJsonValueString>(DefaultName)});
  }
  TArray<McpLook::FKeptVerdict> Changed;
  const TSharedPtr<FJsonObject> Block = McpLook::KeptLooksBlock(&World, Asked, Changed);
  OutJudged = int32(Block->GetNumberField(TEXT("judged")));
  OutChanged = Changed.Num();
  TArray<FString> Lines;
  for (const McpLook::FKeptVerdict &Look : Changed) {
    Lines.Add(FString::Printf(TEXT("'%s' no longer renders as kept: %s"), *Look.Name, *Look.Actual));
  }
  const TArray<TSharedPtr<FJsonValue>> *Rows = nullptr;
  if (Lines.Num() == 0 && OutJudged == 0 && Block->TryGetArrayField(TEXT("looks"), Rows) && Rows->Num() > 0) {
    Lines.Add((*Rows)[0]->AsObject()->GetStringField(TEXT("actual"))); // why none could be judged
  }
  OutDetail = Lines.Num() ? FString::Join(Lines, TEXT("; "))
                          : FString::Printf(TEXT("%d kept look(s) render as kept (mean FLIP within %g)"), OutJudged, Block->GetNumberField(TEXT("threshold")));
  return Block;
}
} // namespace McpLightingMood
