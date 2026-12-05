// Copyright (c) 2025 EngineWire Contributors
// compile_archviz_views: presentation cameras placed for coverage. Each room's floor and walls are sampled; each spot on
// a grid clear of the walls and furniture, at eye height over open floor, sees the samples a trace reaches; each of 16
// headings frames some of them; CP-SAT picks the set covering most with no near-duplicate shots, and annealing moves
// each off the grid for more (plan E1). Every camera is level,
// on one lens, focused on what it faces and on one manual exposure; the sun optionally set for an hour of a day. One undo
// step, proved by audit_archviz_views.
#include "Domains/Environment/ArchViz/McpArchViz.h"

#include "CineCameraActor.h"
#include "CineCameraComponent.h"
#include "CollisionQueryParams.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/DirectionalLight.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Actors/McpActorMove.h"
#include "Foundation/BridgeHelpers/Actors/McpActorSpawnHelpers.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/McpScopedEditorTransaction.h"

namespace McpArchViz {
namespace {
constexpr int32 Headings = 16;

struct FView {
  FVector Eye = FVector::ZeroVector;
  double Yaw = 0.0, Share = 0.0;
  int32 Room = 0, Gain = 0;
};

// What one room's solve found, for its row.
struct FRoomSolve {
  int32 Spots = 0, Samples = 0, Candidates = 0;
  FPicks Picks;
  FAnnealed Annealed;
};

// The views of one room: every clear spot's samples in sight, framed by each heading; the solver's picks; annealed.
TArray<FView> Solve(UWorld &World, const McpInterior::FRoom &Room, int32 RoomIndex, const TSharedPtr<FJsonObject> &Payload,
                    const FLens &Lens, const TArray<AActor *> &Ignore, FRoomSolve &Out) {
  const TArray<FVector> Points = Samples(Room, GetJsonNumberField(Payload, TEXT("sampleCm"), 50.0));
  FStand Stand;
  Stand.ClearanceCm = GetJsonNumberField(Payload, TEXT("clearanceCm"), 40.0);
  Stand.EyeMinCm = GetJsonNumberField(Payload, TEXT("eyeMinCm"), 110.0);
  Stand.EyeMaxCm = GetJsonNumberField(Payload, TEXT("eyeMaxCm"), 180.0);
  const double Eye = GetJsonNumberField(Payload, TEXT("eyeHeightCm"), 160.0), Grid = GetJsonNumberField(Payload, TEXT("gridCm"), 50.0);
  TArray<FVector> Stands;
  for (const FVector &Spot : Spots(Room, Grid, Stand.ClearanceCm, Eye)) {
    if (Stand.Clear(World, Spot, Ignore)) {
      Stands.Add(Spot);
    }
  }
  Out.Spots = Stands.Num();
  Out.Samples = Points.Num();
  // A view must show minViewCoverage of the room on its own, as the audit asks.
  const int32 Least = FMath::Max(1, FMath::CeilToInt(GetJsonNumberField(Payload, TEXT("minViewCoverage"), 0.15) * Points.Num()));
  TArray<TBitArray<>> Sets;
  TArray<FPose> Poses;
  for (const FVector &At : Stands) {
    TBitArray<> InSight(false, Points.Num());
    for (int32 S = 0; S < Points.Num(); ++S) {
      InSight[S] = Sees(World, At, Points[S], Ignore);
    }
    for (int32 H = 0; H < Headings; ++H) {
      const FPose Pose{At, H * 360.0 / Headings};
      TBitArray<> Set(false, Points.Num());
      for (TConstSetBitIterator<> It(InSight); It; ++It) {
        Set[It.GetIndex()] = InFrustum(At, Pose.Yaw, Lens, Points[It.GetIndex()], 30.0);
      }
      if (Set.CountSetBits() >= Least) {
        Sets.Add(MoveTemp(Set));
        Poses.Add(Pose);
      }
    }
  }
  Out.Candidates = Poses.Num();
  const int32 MaxViews = FMath::Clamp(int32(GetJsonNumberField(Payload, TEXT("viewsPerRoom"), 3.0)), 1, 12);
  const int32 MinGain = FMath::Max(1, FMath::CeilToInt(GetJsonNumberField(Payload, TEXT("minGain"), 0.03) * Points.Num()));
  const double SeparationCm = GetJsonNumberField(Payload, TEXT("separationCm"), 100.0), SeparationDeg = GetJsonNumberField(Payload, TEXT("separationDeg"), 45.0);
  Out.Picks = PickViews(Sets, Conflicts(Poses, SeparationCm, SeparationDeg), MaxViews, MinGain, GetJsonNumberField(Payload, TEXT("solveSeconds"), 5.0));
  TArray<FPose> Shown;
  TArray<TBitArray<>> Framing;
  for (const int32 Pick : Out.Picks.Views) {
    Shown.Add(Poses[Pick]);
    Framing.Add(Sets[Pick]);
  }
  Out.Annealed = Anneal(World, Room, Stand, Lens, Points, Ignore, Grid, Least, MinGain, SeparationCm, SeparationDeg,
                        FMath::Clamp(int32(GetJsonNumberField(Payload, TEXT("annealSteps"), 150.0)), 0, 5000),
                        int32(GetJsonNumberField(Payload, TEXT("seed"), 1.0)), Shown, Framing);
  // Each view's own share and what it adds over the ones before it.
  TArray<FView> Picked;
  TBitArray<> Covered(false, Points.Num());
  for (int32 K = 0; K < Shown.Num(); ++K) {
    FView View;
    View.Eye = Shown[K].Eye;
    View.Yaw = Shown[K].Yaw;
    View.Room = RoomIndex;
    View.Share = double(Framing[K].CountSetBits()) / FMath::Max(Points.Num(), 1);
    TBitArray<> Open = Covered;
    Open.BitwiseNOT();
    View.Gain = TBitArray<>::BitwiseAND(Framing[K], Open, EBitwiseOperatorFlags::MinSize).CountSetBits();
    Covered.CombineWithBitwiseOR(Framing[K], EBitwiseOperatorFlags::MaxSize);
    Picked.Add(View);
  }
  return Picked;
}

TSharedPtr<FJsonValue> RowOf(const FString &Label, const FString &Room, const FView &View, const FLens &Lens, double Focus) {
  const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
  Row->SetStringField(TEXT("camera"), Label);
  Row->SetStringField(TEXT("room"), Room);
  Row->SetArrayField(TEXT("location"), McpHandlerUtils::RoundedVectorToJsonArray(View.Eye));
  Row->SetNumberField(TEXT("yaw"), FMath::RoundToDouble(View.Yaw * 10.0) / 10.0);
  Row->SetNumberField(TEXT("focalMm"), FMath::RoundToDouble(Lens.FocalMm() * 10.0) / 10.0);
  Row->SetNumberField(TEXT("focusCm"), FMath::RoundToDouble(Focus));
  Row->SetNumberField(TEXT("frames"), FMath::RoundToDouble(View.Share * 1000.0) / 1000.0);
  Row->SetNumberField(TEXT("adds"), View.Gain);
  return MakeShared<FJsonValueObject>(Row);
}
} // namespace

bool HandleCompileArchVizViews(UEngineWireSubsystem *Bridge, const FString &RequestId, const TSharedPtr<FJsonObject> &Payload,
                               TSharedPtr<FMcpBridgeWebSocket> Socket) {
  UWorld *World = McpHandlerUtils::GetEditorWorld();
  if (!World) {
    Bridge->SendAutomationError(Socket, RequestId, TEXT("No editor world"), TEXT("EDITOR_NOT_READY"));
    return true;
  }
  TArray<McpInterior::FRoom> Rooms;
  TArray<FString> Names;
  FString Why, Code = TEXT("INVALID_ARGUMENT");
  if (!ReadRooms(World, Payload, Rooms, Names, Why) || Rooms.Num() == 0) {
    Bridge->SendAutomationError(Socket, RequestId, Why.IsEmpty() ? TEXT("rooms names the rooms to frame: [{name, room:{min,max}} or {roomActor}]") : Why, Code);
    return true;
  }
  FLens Lens;
  Lens.HFovDeg = FMath::Clamp(GetJsonNumberField(Payload, TEXT("hfovDeg"), 75.0), 30.0, 120.0);
  ADirectionalLight *Sun = nullptr;
  double Elevation = 0.0, Azimuth = 0.0;
  const TSharedPtr<FJsonObject> *SunSpec = nullptr;
  if (Payload->TryGetObjectField(TEXT("sun"), SunSpec)) {
    Sun = SunFor(*World, *SunSpec, Elevation, Azimuth, Why, Code);
    if (!Sun) {
      Bridge->SendAutomationError(Socket, RequestId, Why, Code);
      return true;
    }
  }
  const FString Prefix = GetJsonStringField(Payload, TEXT("namePrefix"), TEXT("ArchViz"));
  TArray<AActor *> Ignore;
  TArray<UObject *> Touched;
  for (TActorIterator<ACineCameraActor> It(World); It; ++It) {
    if (It->Tags.Contains(ArchVizTag)) {
      Ignore.Add(*It);
    }
  }
  // Solved before anything changes.
  TArray<TArray<FView>> Views;
  TArray<TSharedPtr<FJsonValue>> RoomRows;
  for (int32 R = 0; R < Rooms.Num(); ++R) {
    FRoomSolve Found;
    Views.Add(Solve(*World, Rooms[R], R, Payload, Lens, Ignore, Found));
    const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
    Row->SetStringField(TEXT("room"), Names[R]);
    Row->SetNumberField(TEXT("samples"), Found.Samples);
    Row->SetNumberField(TEXT("spots"), Found.Spots);
    Row->SetNumberField(TEXT("candidates"), Found.Candidates);
    Row->SetNumberField(TEXT("views"), Views.Last().Num());
    Row->SetStringField(TEXT("solver"), Found.Picks.Solver);
    if (!Found.Picks.Why.IsEmpty()) {
      Row->SetStringField(TEXT("solverWhy"), Found.Picks.Why);
    }
    Row->SetBoolField(TEXT("optimal"), Found.Picks.bOptimal);
    Row->SetNumberField(TEXT("greedyCovers"), Found.Picks.GreedyCovered);
    Row->SetNumberField(TEXT("solverCovers"), Found.Picks.Covered);
    Row->SetNumberField(TEXT("annealedCovers"), Found.Annealed.After);
    Row->SetNumberField(TEXT("annealAccepted"), Found.Annealed.Accepted);
    RoomRows.Add(MakeShared<FJsonValueObject>(Row));
  }
  if (Sun) {
    Touched.Add(Sun);
  }
  const FMcpScopedEditorTransaction Transaction(FText::FromString(TEXT("Compile ArchViz Views")), EMcpMutationDurability::EditorStateOnly, Touched);
  if (!Transaction.IsRecordingUndo()) {
    Bridge->SendAutomationError(Socket, RequestId, Transaction.GetRefusalDetail(), Transaction.GetRefusalCode());
    return true;
  }
  if (Sun) {
    Sun->Modify();
    Sun->SetActorRotation(FRotator(-Elevation, Azimuth + 180.0 + GetJsonNumberField(*SunSpec, TEXT("northYawDeg"), 0.0), 0.0));
    McpFinishEditorMove(Sun);
  }
  TArray<TSharedPtr<FJsonValue>> Rows, CameraNames;
  TSet<FString> Kept;
  FCollisionQueryParams Params(SCENE_QUERY_STAT(McpArchVizFocus), true);
  Params.AddIgnoredActors(Ignore);
  for (int32 R = 0; R < Rooms.Num(); ++R) {
    for (int32 K = 0; K < Views[R].Num(); ++K) {
      const FView &View = Views[R][K];
      const FString Label = FString::Printf(TEXT("%s_%s_%d"), *Prefix, *Names[R], K + 1);
      const FRotator Turn(0.0, View.Yaw, 0.0);
      FHitResult Ahead;
      const double Focus = World->LineTraceSingleByChannel(Ahead, View.Eye, View.Eye + Turn.Vector() * 100000.0, ECC_Visibility, Params) ? Ahead.Distance : 1000.0;
      ACineCameraActor *Camera = Cast<ACineCameraActor>(FindActorByNameInWorldForMcp(World, Label, true));
      if (Camera) {
        Camera->Modify();
        Camera->SetActorLocationAndRotation(View.Eye, Turn, false, nullptr, ETeleportType::TeleportPhysics);
      } else {
        Camera = SpawnActorInActiveWorld<ACineCameraActor>(ACineCameraActor::StaticClass(), View.Eye, Turn, Label);
      }
      if (!Camera) {
        Bridge->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("The camera %s could not be spawned."), *Label), TEXT("SPAWN_FAILED"));
        return true;
      }
      Camera->Tags.AddUnique(ArchVizTag);
      SetLens(*Camera, Lens, Focus, Payload);
      McpFinishEditorMove(Camera);
      Camera->MarkPackageDirty();
      Kept.Add(Label);
      CameraNames.Add(MakeShared<FJsonValueString>(Label));
      Rows.Add(RowOf(Label, Names[R], View, Lens, Focus));
    }
  }
  // Views of these rooms a previous compile made and this one did not are removed.
  TArray<TSharedPtr<FJsonValue>> Removed;
  for (AActor *Old : Ignore) {
    const FString Label = Old->GetActorLabel();
    const bool bOurs = Names.ContainsByPredicate([&](const FString &Room) { return Label.StartsWith(Prefix + TEXT("_") + Room + TEXT("_")); });
    if (bOurs && !Kept.Contains(Label)) {
      Removed.Add(MakeShared<FJsonValueString>(Label));
      World->EditorDestroyActor(Old, true);
    }
  }
  const TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
  Result->SetArrayField(TEXT("views"), Rows);
  Result->SetArrayField(TEXT("rooms"), RoomRows);
  Result->SetArrayField(TEXT("removed"), Removed);
  Result->SetNumberField(TEXT("focalMm"), FMath::RoundToDouble(Lens.FocalMm() * 10.0) / 10.0);
  if (Sun) {
    Result->SetNumberField(TEXT("sunElevationDeg"), FMath::RoundToDouble(Elevation * 10.0) / 10.0);
    Result->SetNumberField(TEXT("sunAzimuthDeg"), FMath::RoundToDouble(Azimuth * 10.0) / 10.0);
  }
  Transaction.DescribeInto(Result);
  // Proof: the audit of what was placed, on the same rooms and limits.
  const TSharedPtr<FJsonObject> Ask = MakeShared<FJsonObject>(*Payload);
  Ask->SetArrayField(TEXT("cameras"), CameraNames);
  FString AuditError;
  const TSharedPtr<FJsonObject> Proof = CameraNames.Num() > 0 ? Audit(*World, Ask, AuditError) : nullptr;
  Result->SetStringField(TEXT("verdict"), Proof ? Proof->GetStringField(TEXT("verdict")) : TEXT("fail"));
  if (Proof) {
    Result->SetObjectField(TEXT("proof"), Proof);
  }
  Bridge->SendAutomationResponse(Socket, RequestId, true,
                                 FString::Printf(TEXT("Placed %d ArchViz view(s) over %d room(s); proof %s."), CameraNames.Num(), Rooms.Num(),
                                                 *Result->GetStringField(TEXT("verdict"))), Result);
  return true;
}
} // namespace McpArchViz
