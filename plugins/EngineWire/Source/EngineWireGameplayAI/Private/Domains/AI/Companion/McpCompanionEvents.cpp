// Copyright (c) 2025 EngineWire Contributors
// The companion's event graph and its recipe. BeginPlay starts a 0.1 s looping timer on CompanionThink: unless ridden,
// it finds its leader (CompanionLeader, else the first player's pawn) and the player's camera, asks CompanionSeen
// about itself and its slot, draws a reachable wander point near the leader, and calls CompanionDecide; then it acts:
// a teleport puts it on the nav mesh at its goal (OnCompanionTeleported), a settle stops it, anything else sets its
// walking speed and, when the goal moved past CompanionRepath or the mode changed, sends its AI controller there.
// OnCompanionModeChanged tells each change of mode.
#include "Domains/AI/Companion/McpCompanion.h"
#include "Domains/AI/Companion/McpCompanionVars.h"

namespace McpCompanion {
McpRecipeSteps::FSteps SlotFunction();
McpRecipeSteps::FSteps SeenFunction();
McpRecipeSteps::FSteps DecideFunction();

namespace {
const TCHAR *const NavLib = TEXT("/Script/NavigationSystem.NavigationSystemV1");
const FString Kind = TEXT("Companion");

FString Valid(McpRecipeSteps::FWriter &W, const FString &Object) { return W.Pure(TEXT("IsValid"), McpRecipeSteps::SystemLib, {{TEXT("Object"), Object}}); }
FString Up(McpRecipeSteps::FWriter &W, const FString &Z) { return W.Pure(TEXT("MakeVector"), McpRecipeSteps::MathLib, {{TEXT("Z"), Z}}); }
FString Brain(McpRecipeSteps::FWriter &W) { return W.Pure(TEXT("GetController"), TEXT("/Script/Engine.Pawn"), {}); }
void Announce(McpRecipeSteps::FWriter &W, const TCHAR *Dispatcher, const TArray<TPair<FString, FString>> &Inputs) {
  const FString Id = W.Id();
  W.Do(W.S.Node(Id, TEXT("CallDelegate"), Dispatcher), Id, Inputs);
}

TArray<TSharedPtr<FJsonValue>> EventGraph() {
  using McpRecipeSteps::FWriter;
  using namespace McpRecipeSteps;
  FWriter W(TEXT("cg"), TEXT("$cbBegin.then"));
  const FString Timer = W.Call(TEXT("K2_SetTimerDelegate"), SystemLib, {{TEXT("Time"), Num(StepSeconds)}, {TEXT("bLooping"), TEXT("true")}});
  const TSharedPtr<FJsonObject> Tick = W.S.Node(TEXT("cgTick"), TEXT("CreateDelegate"), TEXT("K2_SetTimerDelegate"), SystemLib);
  Tick->SetStringField(TEXT("pinName"), TEXT("Delegate"));
  Tick->SetStringField(TEXT("eventName"), TEXT("CompanionThink"));
  W.S.Link(TEXT("$cgTick.OutputDelegate"), FWriter::PinOf(Timer, TEXT("Delegate")));

  W.Open = {TEXT("$cgTick_event.then")};
  W.If(W.Pure(TEXT("Not_PreBool"), MathLib, {{TEXT("A"), W.Get(Vars::Mounted)}}));
  const TCHAR *Following = TEXT("CompanionFollowing"), *Eye = TEXT("CompanionEye"), *Look = TEXT("CompanionLook"), *SeenHere = TEXT("CompanionSeenHere");
  W.Set(Following, W.Get(Vars::Leader));
  const FString Set = W.If(W.Pure(TEXT("Not_PreBool"), MathLib, {{TEXT("A"), Valid(W, W.Get(Following))}}));
  W.Set(Following, W.Pure(TEXT("GetPlayerPawn"), StaticsLib, {{TEXT("PlayerIndex"), TEXT("0")}}));
  W.Open.Add(Set);
  W.If(Valid(W, W.Get(Following)));
  const FString LeaderAt = W.Pure(TEXT("K2_GetActorLocation"), ActorClass, {{TEXT("self"), W.Get(Following)}});
  const FString Yaw = W.Pure(TEXT("BreakRotator"), MathLib, {{TEXT("InRot"), W.Pure(TEXT("K2_GetActorRotation"), ActorClass, {{TEXT("self"), W.Get(Following)}})}}, TEXT("Yaw"));
  // The camera, else the leader's own eyes.
  const FString Camera = W.Pure(TEXT("GetPlayerCameraManager"), StaticsLib, {{TEXT("PlayerIndex"), TEXT("0")}});
  const FString NoCamera = W.If(Valid(W, Camera));
  W.Set(Eye, W.Pure(TEXT("GetCameraLocation"), TEXT("/Script/Engine.PlayerCameraManager"), {{TEXT("self"), Camera}}));
  W.Set(Look, W.Pure(TEXT("GetForwardVector"), MathLib, {{TEXT("InRot"), W.Pure(TEXT("GetCameraRotation"), TEXT("/Script/Engine.PlayerCameraManager"), {{TEXT("self"), Camera}})}}));
  const TArray<FString> Seen = W.Open;
  W.Open = {NoCamera};
  W.Set(Eye, W.Op(TEXT("Add_VectorVector"), LeaderAt, Up(W, TEXT("64.0"))));
  W.Set(Look, W.Pure(TEXT("GetActorForwardVector"), ActorClass, {{TEXT("self"), W.Get(Following)}}));
  W.Open.Append(Seen);
  const FString Here = W.Pure(TEXT("K2_GetActorLocation"), ActorClass, {});
  W.Call(TEXT("CompanionSeen"), FString(), {{TEXT("Point"), Here}, {TEXT("Eye"), W.Get(Eye)}, {TEXT("Forward"), W.Get(Look)}});
  W.Set(SeenHere, W.Get(Vars::Seen));
  const FString Slot = W.Pure(TEXT("CompanionSlot"), FString(), {{TEXT("LeaderAt"), LeaderAt}, {TEXT("LeaderYaw"), Yaw}}, TEXT("Slot"));
  W.Call(TEXT("CompanionSeen"), FString(), {{TEXT("Point"), Slot}, {TEXT("Eye"), W.Get(Eye)}, {TEXT("Forward"), W.Get(Look)}});
  const FString Roam = W.Pure(TEXT("K2_GetRandomReachablePointInRadius"), NavLib, {{TEXT("Origin"), LeaderAt}, {TEXT("Radius"), W.Get(Vars::WanderRadius)}}, TEXT("RandomLocation"));
  const FString Speed = W.Pure(TEXT("VSize"), MathLib, {{TEXT("A"), W.Pure(TEXT("GetVelocity"), ActorClass, {{TEXT("self"), W.Get(Following)}})}});
  W.Call(TEXT("CompanionDecide"), FString(), {{TEXT("Here"), Here}, {TEXT("LeaderAt"), LeaderAt}, {TEXT("LeaderYaw"), Yaw}, {TEXT("LeaderSpeed"), Speed},
                                              {TEXT("SeenHere"), W.Get(SeenHere)}, {TEXT("SeenSlot"), W.Get(Vars::Seen)},
                                              {TEXT("Wander"), W.Op(TEXT("Add_VectorVector"), Roam, Up(W, W.Get(Vars::HalfHeight)))}});
  const FString Walking = W.If(W.Get(Vars::Teleported));
  const FString Onto = W.Pure(TEXT("K2_ProjectPointToNavigation"), NavLib, {{TEXT("Point"), W.Get(Vars::Goal)}}, TEXT("ProjectedLocation"));
  const FString Found = Onto.LeftChop(FString(TEXT("ProjectedLocation")).Len()) + TEXT("ReturnValue");
  const FString Spot = W.Pure(TEXT("SelectVector"), MathLib, {{TEXT("A"), W.Op(TEXT("Add_VectorVector"), Onto, Up(W, W.Get(Vars::HalfHeight)))},
                                                              {TEXT("B"), W.Get(Vars::Goal)}, {TEXT("bPickA"), Found}});
  W.Call(TEXT("K2_SetActorLocation"), ActorClass, {{TEXT("NewLocation"), Spot}, {TEXT("bTeleport"), TEXT("true")}});
  W.Call(TEXT("StopMovement"), TEXT("/Script/Engine.Controller"), {{TEXT("self"), Brain(W)}});
  W.Set(Vars::LastGoal, W.Get(Vars::Goal));
  Announce(W, TEXT("OnCompanionTeleported"), {{TEXT("Location"), Spot}});
  TArray<FString> Acted = W.Open;
  W.Open = {Walking};
  const FString Settles = W.If(W.Op(TEXT("NotEqual_IntInt"), W.Get(Vars::Mode), TEXT("0")));
  const FString Body = W.Id();
  W.S.Node(Body, TEXT("VariableGet"), TEXT("CharacterMovement"), TEXT("/Script/Engine.Character"));
  W.Set(TEXT("MaxWalkSpeed"), W.Get(Vars::Speed), TEXT("/Script/Engine.CharacterMovementComponent"), FWriter::PinOf(Body, TEXT("CharacterMovement")));
  const FString Far = W.Op(TEXT("Greater_DoubleDouble"), W.Pure(TEXT("Vector_Distance"), MathLib, {{TEXT("V1"), W.Get(Vars::Goal)}, {TEXT("V2"), W.Get(Vars::LastGoal)}}), W.Get(Vars::Repath));
  const FString Same = W.If(W.Op(TEXT("BooleanOR"), W.Get(Vars::Changed), Far));
  W.Call(TEXT("SimpleMoveToLocation"), TEXT("/Script/AIModule.AIBlueprintHelperLibrary"), {{TEXT("Controller"), Brain(W)}, {TEXT("Goal"), W.Get(Vars::Goal)}});
  W.Set(Vars::LastGoal, W.Get(Vars::Goal));
  W.Open.Add(Same);
  Acted.Append(W.Open);
  W.Open = {Settles};
  W.If(W.Get(Vars::Changed));
  W.Call(TEXT("StopMovement"), TEXT("/Script/Engine.Controller"), {{TEXT("self"), Brain(W)}});
  W.Open.Append(Acted);
  W.If(W.Get(Vars::Changed));
  Announce(W, TEXT("OnCompanionModeChanged"), {{TEXT("Mode"), W.Get(Vars::Mode)}});
  return W.S.Out;
}

TArray<TSharedPtr<FJsonValue>> Variables(const FSpec &S) {
  using namespace McpRecipeSteps;
  TArray<TSharedPtr<FJsonValue>> Out;
  for (const TPair<const TCHAR *, double> &Each : TArray<TPair<const TCHAR *, double>>{
           {Vars::Forward, S.Forward}, {Vars::Right, S.Right}, {Vars::Arrive, S.Arrive}, {Vars::RunAt, S.RunAt}, {Vars::Leash, S.Leash}, {Vars::Walk, S.Walk},
           {Vars::Run, S.Run}, {Vars::Clearance, S.Clearance}, {Vars::IdleAfter, S.IdleAfter}, {Vars::WanderRadius, S.WanderRadius},
           {Vars::WanderSeconds, S.WanderSeconds}, {Vars::ViewAngle, S.ViewAngle}, {Vars::SightRange, S.SightRange}, {Vars::Repath, S.Repath},
           {Vars::HalfHeight, S.HalfHeight}, {Vars::MountReach, S.MountReach}, {Vars::SeatHeight, S.SeatHeight}, {Vars::DismountSide, S.DismountSide}}) {
    Out.Add(Variable(Each.Key, TEXT("Double"), Num(Each.Value), true, Kind));
  }
  Out.Add(Variable(Vars::Leader, TEXT("Object:/Script/Engine.Actor"), FString(), true, Kind));
  for (const TCHAR *Name : {Vars::Still, Vars::WanderClock, Vars::Speed}) {
    Out.Add(Variable(Name, TEXT("Double"), FString(), false, Kind));
  }
  for (const TCHAR *Name : {Vars::Mode, TEXT("CompanionWas")}) {
    Out.Add(Variable(Name, TEXT("Int"), FString(), false, Kind));
  }
  for (const TCHAR *Name : {Vars::Teleported, Vars::Changed, Vars::Seen, TEXT("CompanionSeenHere"), Vars::Mounted}) {
    Out.Add(Variable(Name, TEXT("Bool"), FString(), false, Kind));
  }
  for (const TCHAR *Name : {Vars::Goal, Vars::LastGoal, TEXT("CompanionEye"), TEXT("CompanionLook")}) {
    Out.Add(Variable(Name, TEXT("Vector"), FString(), false, Kind));
  }
  Out.Add(Variable(TEXT("CompanionFollowing"), TEXT("Object:/Script/Engine.Actor"), FString(), false, Kind));
  Out.Add(Variable(Vars::Rider, TEXT("Object:/Script/Engine.Pawn"), FString(), false, Kind));
  Out.Add(Variable(Vars::Brain, TEXT("Object:/Script/Engine.Controller"), FString(), false, Kind));
  return Out;
}
} // namespace

TSharedPtr<FJsonObject> Recipe(const FSpec &Spec) {
  using namespace McpRecipeSteps;
  const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
  Out->SetStringField(TEXT("description"), TEXT("Companion: keeps a slot beside its leader, runs to catch up, steps out of the way, wanders when idle, teleports unseen."));
  Out->SetStringField(TEXT("tag"), TEXT("Companion"));
  Out->SetArrayField(TEXT("variables"), Variables(Spec));
  TArray<TSharedPtr<FJsonValue>> Dispatchers;
  for (const TPair<const TCHAR *, TSharedPtr<FJsonValue>> &Each : TArray<TPair<const TCHAR *, TSharedPtr<FJsonValue>>>{
           {TEXT("OnCompanionModeChanged"), Pin(TEXT("Mode"), TEXT("Int"))}, {TEXT("OnCompanionTeleported"), Pin(TEXT("Location"), TEXT("Vector"))},
           {TEXT("OnCompanionMounted"), Pin(TEXT("Rider"), TEXT("Object:/Script/Engine.Actor"))}, {TEXT("OnCompanionDismounted"), Pin(TEXT("Rider"), TEXT("Object:/Script/Engine.Actor"))}}) {
    const TSharedPtr<FJsonObject> D = MakeShared<FJsonObject>();
    D->SetStringField(TEXT("name"), Each.Key);
    D->SetArrayField(TEXT("parameters"), {Each.Value});
    Dispatchers.Add(MakeShared<FJsonValueObject>(D));
  }
  Out->SetArrayField(TEXT("dispatchers"), Dispatchers);
  const TArray<TSharedPtr<FJsonValue>> DecideIn = {Pin(TEXT("Here"), TEXT("Vector")), Pin(TEXT("LeaderAt"), TEXT("Vector")), Pin(TEXT("LeaderYaw"), TEXT("Double")),
                                                   Pin(TEXT("LeaderSpeed"), TEXT("Double")), Pin(TEXT("SeenHere"), TEXT("Bool")), Pin(TEXT("SeenSlot"), TEXT("Bool")),
                                                   Pin(TEXT("Wander"), TEXT("Vector"))};
  Out->SetArrayField(TEXT("functions"), {Function(TEXT("fcl"), TEXT("CompanionSlot"), {Pin(TEXT("LeaderAt"), TEXT("Vector")), Pin(TEXT("LeaderYaw"), TEXT("Double"))},
                                                  {Pin(TEXT("Slot"), TEXT("Vector"))}, true, SlotFunction()),
                                         Function(TEXT("fcs"), TEXT("CompanionSeen"), {Pin(TEXT("Point"), TEXT("Vector")), Pin(TEXT("Eye"), TEXT("Vector")), Pin(TEXT("Forward"), TEXT("Vector"))},
                                                  {}, false, SeenFunction()),
                                         Function(TEXT("fcd"), TEXT("CompanionDecide"), DecideIn, {}, false, DecideFunction())});
  const TSharedPtr<FJsonObject> Hook = MakeShared<FJsonObject>();
  Hook->SetStringField(TEXT("id"), TEXT("cbBegin"));
  Hook->SetStringField(TEXT("event"), TEXT("BeginPlay"));
  Out->SetArrayField(TEXT("hooks"), {MakeShared<FJsonValueObject>(Hook)});
  Out->SetArrayField(TEXT("eventGraph"), EventGraph());
  return Out;
}
} // namespace McpCompanion
