// Copyright (c) 2025 EngineWire Contributors
// audit_archviz_views: each presentation camera judged by the conventions of architectural photography, and what it
// shows of its room. Also the sight test and the rooms reader both actions share.
#include "Domains/Environment/ArchViz/McpArchViz.h"

#include "CineCameraActor.h"
#include "CineCameraComponent.h"
#include "CollisionQueryParams.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"

namespace McpArchViz {
const FName ArchVizTag(TEXT("mcp.archviz"));

namespace {

struct FRuleCount {
  int32 Checked = 0, Failed = 0;
};
} // namespace

bool Sees(UWorld &World, const FVector &Eye, const FVector &Point, const TArray<AActor *> &Ignore) {
  FCollisionQueryParams Params(SCENE_QUERY_STAT(McpArchVizSight), true);
  Params.AddIgnoredActors(Ignore);
  FHitResult Hit;
  return !World.LineTraceSingleByChannel(Hit, Eye, Point, ECC_Visibility, Params) || Hit.Distance >= (Point - Eye).Size() - 10.0;
}

bool ReadRooms(UWorld *World, const TSharedPtr<FJsonObject> &Payload, TArray<McpInterior::FRoom> &Rooms,
               TArray<FString> &Names, FString &OutWhy) {
  const TArray<TSharedPtr<FJsonValue>> *Entries = nullptr;
  if (!Payload->TryGetArrayField(TEXT("rooms"), Entries)) {
    return true;
  }
  for (int32 Each = 0; Each < Entries->Num(); ++Each) {
    const TSharedPtr<FJsonObject> Entry = (*Entries)[Each].IsValid() ? (*Entries)[Each]->AsObject() : nullptr;
    McpInterior::FRoom Room;
    if (!Entry || !McpInterior::ReadRoom(World, Entry, Room, OutWhy)) {
      OutWhy = FString::Printf(TEXT("rooms[%d]: %s"), Each, OutWhy.IsEmpty() ? TEXT("not an object") : *OutWhy);
      return false;
    }
    Rooms.Add(Room);
    Names.Add(GetJsonStringField(Entry, TEXT("name"), FString::Printf(TEXT("Room%d"), Each + 1)));
  }
  return true;
}

TSharedPtr<FJsonObject> Audit(UWorld &World, const TSharedPtr<FJsonObject> &Payload, FString &OutError) {
  TArray<McpInterior::FRoom> Rooms;
  TArray<FString> RoomNames;
  if (!ReadRooms(&World, Payload, Rooms, RoomNames, OutError)) {
    return nullptr;
  }
  TArray<ACineCameraActor *> Cameras;
  const TArray<TSharedPtr<FJsonValue>> *Named = nullptr;
  if (Payload->TryGetArrayField(TEXT("cameras"), Named)) {
    for (const TSharedPtr<FJsonValue> &Value : *Named) {
      ACineCameraActor *Camera = Cast<ACineCameraActor>(FindActorByNameInWorldForMcp(&World, Value->AsString(), true));
      if (!Camera) {
        OutError = FString::Printf(TEXT("No cine camera named %s"), *Value->AsString());
        return nullptr;
      }
      Cameras.Add(Camera);
    }
  } else {
    for (TActorIterator<ACineCameraActor> It(&World); It; ++It) {
      if (It->Tags.Contains(ArchVizTag)) {
        Cameras.Add(*It);
      }
    }
  }
  if (Cameras.Num() == 0) {
    OutError = TEXT("No cameras to judge: name them in cameras, or compile_archviz_views first");
    return nullptr;
  }
  const double EyeMin = GetJsonNumberField(Payload, TEXT("eyeMinCm"), 110.0), EyeMax = GetJsonNumberField(Payload, TEXT("eyeMaxCm"), 180.0);
  const double FovMin = GetJsonNumberField(Payload, TEXT("fovMinDeg"), 45.0), FovMax = GetJsonNumberField(Payload, TEXT("fovMaxDeg"), 95.0);
  const double Clearance = GetJsonNumberField(Payload, TEXT("clearanceCm"), 40.0);
  const double ViewMin = GetJsonNumberField(Payload, TEXT("minViewCoverage"), 0.15), RoomMin = GetJsonNumberField(Payload, TEXT("minRoomCoverage"), 0.6);
  const double Spacing = GetJsonNumberField(Payload, TEXT("sampleCm"), 50.0);

  TMap<FString, FRuleCount> Rules;
  for (const TCHAR *Name : {TEXT("level"), TEXT("eye_height"), TEXT("clearance"), TEXT("lens"), TEXT("focus"), TEXT("exposure"), TEXT("inside"), TEXT("coverage")}) {
    Rules.Add(Name);
  }
  TArray<TSharedPtr<FJsonValue>> Violations, Rows;
  auto Judge = [&](const TCHAR *Rule, bool bHolds, const FString &Where) {
    FRuleCount &Count = Rules[Rule];
    ++Count.Checked;
    if (!bHolds) {
      ++Count.Failed;
      if (Violations.Num() < 50) {
        const TSharedPtr<FJsonObject> V = MakeShared<FJsonObject>();
        V->SetStringField(TEXT("rule"), Rule);
        V->SetStringField(TEXT("where"), Where);
        Violations.Add(MakeShared<FJsonValueObject>(V));
      }
    }
  };
  TArray<TArray<FVector>> RoomSamples;
  TArray<TBitArray<>> RoomSeen;
  for (const McpInterior::FRoom &Room : Rooms) {
    RoomSamples.Add(Samples(Room, Spacing));
    RoomSeen.Emplace(false, RoomSamples.Last().Num());
  }
  TOptional<double> FirstEv;
  const TArray<AActor *> Ignore(Cameras);
  for (ACineCameraActor *Camera : Cameras) {
    const UCineCameraComponent *Lens = Camera->GetCineCameraComponent();
    const FVector Eye = Camera->GetActorLocation();
    const FRotator Turn = Camera->GetActorRotation();
    const FString Name = Camera->GetActorLabel();
    Judge(TEXT("level"), FMath::Abs(Turn.Pitch) <= 0.5 && FMath::Abs(Turn.Roll) <= 0.5,
          FString::Printf(TEXT("%s: pitch %.1f, roll %.1f (verticals converge)"), *Name, Turn.Pitch, Turn.Roll));
    FHitResult Down;
    FCollisionQueryParams Params(SCENE_QUERY_STAT(McpArchVizFloor), true, Camera);
    const bool bFloor = World.LineTraceSingleByChannel(Down, Eye, Eye - FVector(0, 0, 1000), ECC_Visibility, Params);
    const double Height = bFloor ? Down.Distance : -1.0;
    Judge(TEXT("eye_height"), bFloor && Height >= EyeMin && Height <= EyeMax,
          FString::Printf(TEXT("%s: %s"), *Name, bFloor ? *FString::Printf(TEXT("%.0f cm above the floor"), Height) : TEXT("no floor below")));
    double Nearest = TNumericLimits<double>::Max();
    for (int32 Dir = 0; Dir < 8; ++Dir) {
      FHitResult Hit;
      const FVector Out = FRotator(0, Dir * 45.0, 0).Vector() * Clearance;
      if (World.LineTraceSingleByChannel(Hit, Eye, Eye + Out, ECC_Visibility, Params)) {
        Nearest = FMath::Min(Nearest, Hit.Distance);
      }
    }
    Judge(TEXT("clearance"), Nearest > Clearance,
          FString::Printf(TEXT("%s: geometry %.0f cm away, within %.0f cm"), *Name, Nearest, Clearance));
    const double HFov = Lens->GetHorizontalFieldOfView();
    Judge(TEXT("lens"), HFov >= FovMin && HFov <= FovMax,
          FString::Printf(TEXT("%s: %.0f degree view (%.1f mm), outside %.0f to %.0f"), *Name, HFov, Lens->CurrentFocalLength, FovMin, FovMax));
    FHitResult Ahead;
    const bool bAhead = World.LineTraceSingleByChannel(Ahead, Eye, Eye + Turn.Vector() * 100000.0, ECC_Visibility, Params);
    const bool bManual = Lens->FocusSettings.FocusMethod == ECameraFocusMethod::Manual;
    const bool bFocused = Lens->FocusSettings.FocusMethod == ECameraFocusMethod::DoNotOverride ||
                          Lens->FocusSettings.FocusMethod == ECameraFocusMethod::Disable ||
                          (bManual && bAhead && FMath::Abs(Lens->FocusSettings.ManualFocusDistance - Ahead.Distance) <= 0.25 * Ahead.Distance);
    Judge(TEXT("focus"), bFocused, FString::Printf(TEXT("%s: focused at %.0f cm, faces a surface %.0f cm away"), *Name,
                                                    Lens->FocusSettings.ManualFocusDistance, bAhead ? Ahead.Distance : -1.0));
    const FPostProcessSettings &Post = Lens->PostProcessSettings;
    const bool bManualExposure = Post.bOverride_AutoExposureMethod && Post.AutoExposureMethod == AEM_Manual;
    const double Ev = Ev100Of(1.0 / FMath::Max<double>(Post.CameraShutterSpeed, 1e-6), Lens->CurrentAperture, Post.CameraISO);
    if (!FirstEv.IsSet()) {
      FirstEv = Ev;
    }
    Judge(TEXT("exposure"), bManualExposure && FMath::Abs(Ev - FirstEv.GetValue()) <= 0.1,
          FString::Printf(TEXT("%s: %s, EV100 %.2f against the series' %.2f"), *Name, bManualExposure ? TEXT("manual") : TEXT("auto exposure"), Ev, FirstEv.GetValue()));
    // Its room: the one it stands in; what it shows of it.
    int32 In = INDEX_NONE;
    for (int32 R = 0; R < Rooms.Num() && In == INDEX_NONE; ++R) {
      In = Eye.X >= Rooms[R].Min.X && Eye.X <= Rooms[R].Max.X && Eye.Y >= Rooms[R].Min.Y && Eye.Y <= Rooms[R].Max.Y &&
                   Eye.Z >= Rooms[R].FloorZ && Eye.Z <= Rooms[R].FloorZ + Rooms[R].Height ? R : INDEX_NONE;
    }
    const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
    Row->SetStringField(TEXT("camera"), Name);
    Row->SetNumberField(TEXT("eyeHeightCm"), FMath::RoundToDouble(Height));
    Row->SetNumberField(TEXT("fovDeg"), FMath::RoundToDouble(HFov * 10.0) / 10.0);
    Row->SetNumberField(TEXT("ev100"), FMath::RoundToDouble(Ev * 100.0) / 100.0);
    if (Rooms.Num() > 0) {
      Judge(TEXT("inside"), In != INDEX_NONE, FString::Printf(TEXT("%s stands in none of the rooms"), *Name));
    }
    if (In != INDEX_NONE) {
      FLens View;
      View.HFovDeg = HFov;
      View.Aspect = Lens->Filmback.SensorAspectRatio > 0.0f ? Lens->Filmback.SensorAspectRatio : 16.0 / 9.0;
      int32 Seen = 0;
      for (int32 S = 0; S < RoomSamples[In].Num(); ++S) {
        if (InFrustum(Eye, Turn.Yaw, View, RoomSamples[In][S], 30.0) && Sees(World, Eye, RoomSamples[In][S], Ignore)) {
          ++Seen;
          RoomSeen[In][S] = true;
        }
      }
      const double Share = double(Seen) / FMath::Max(1, RoomSamples[In].Num());
      Judge(TEXT("coverage"), Share >= ViewMin, FString::Printf(TEXT("%s shows %.0f%% of %s"), *Name, 100.0 * Share, *RoomNames[In]));
      Row->SetStringField(TEXT("room"), RoomNames[In]);
      Row->SetNumberField(TEXT("coverage"), FMath::RoundToDouble(Share * 1000.0) / 1000.0);
    }
    Rows.Add(MakeShared<FJsonValueObject>(Row));
  }
  TArray<TSharedPtr<FJsonValue>> RoomRows;
  for (int32 R = 0; R < Rooms.Num(); ++R) {
    const double Share = double(RoomSeen[R].CountSetBits()) / FMath::Max(1, RoomSamples[R].Num());
    Judge(TEXT("coverage"), Share >= RoomMin, FString::Printf(TEXT("the views together show %.0f%% of %s"), 100.0 * Share, *RoomNames[R]));
    const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
    Row->SetStringField(TEXT("room"), RoomNames[R]);
    Row->SetNumberField(TEXT("coverage"), FMath::RoundToDouble(Share * 1000.0) / 1000.0);
    RoomRows.Add(MakeShared<FJsonValueObject>(Row));
  }
  const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
  const TSharedPtr<FJsonObject> RuleObject = MakeShared<FJsonObject>();
  int32 Failed = 0;
  for (const TPair<FString, FRuleCount> &Rule : Rules) {
    const TSharedPtr<FJsonObject> Each = MakeShared<FJsonObject>();
    Each->SetNumberField(TEXT("checked"), Rule.Value.Checked);
    Each->SetNumberField(TEXT("failed"), Rule.Value.Failed);
    RuleObject->SetObjectField(Rule.Key, Each);
    Failed += Rule.Value.Failed;
  }
  Out->SetStringField(TEXT("verdict"), Failed > 0 ? TEXT("fail") : TEXT("pass"));
  Out->SetNumberField(TEXT("failed"), Failed);
  Out->SetObjectField(TEXT("rules"), RuleObject);
  Out->SetArrayField(TEXT("cameras"), Rows);
  Out->SetArrayField(TEXT("rooms"), RoomRows);
  Out->SetArrayField(TEXT("violations"), Violations);
  return Out;
}

bool HandleAuditArchVizViews(UEngineWireSubsystem *Bridge, const FString &RequestId, const TSharedPtr<FJsonObject> &Payload,
                             TSharedPtr<FMcpBridgeWebSocket> Socket) {
  UWorld *World = McpHandlerUtils::GetEditorWorld();
  FString Error;
  const TSharedPtr<FJsonObject> Out = World ? Audit(*World, Payload, Error) : nullptr;
  if (!Out) {
    Bridge->SendAutomationError(Socket, RequestId, World ? Error : TEXT("No editor world"), World ? TEXT("INVALID_ARGUMENT") : TEXT("EDITOR_NOT_READY"));
    return true;
  }
  Bridge->SendAutomationResponse(Socket, RequestId, true,
                                 FString::Printf(TEXT("ArchViz views audited: %s"), *Out->GetStringField(TEXT("verdict"))), Out);
  return true;
}
} // namespace McpArchViz
