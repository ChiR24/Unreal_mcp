// Copyright (c) 2025 EngineWire Contributors
// A mount's recipe: its key, polled every frame on the first player's controller (a Pawn takes input only from its own
// controller, and the mount's is its AI controller until it is ridden), and two functions:
//   CompanionMount: the first player's pawn, within CompanionMountReach, is seated on the companion (its collision and
//   movement off, attached CompanionSeatHeight above the companion's origin), and the player's controller takes the
//   companion over; its AI controller is kept in CompanionBrain. OnCompanionMounted(Rider).
//   CompanionDismount: the player's controller takes the rider back, the rider is set down CompanionDismountSide to
//   the companion's right, walking again, and the AI controller takes the companion back. OnCompanionDismounted(Rider).
// The key mounts when not mounted, else dismounts.
#include "Domains/AI/Companion/McpCompanion.h"
#include "Domains/AI/Companion/McpCompanionVars.h"

namespace McpCompanion {
namespace {
const TCHAR *const PawnClass = TEXT("/Script/Engine.Pawn");
const TCHAR *const ControllerClass = TEXT("/Script/Engine.Controller");
const TCHAR *const CharacterClass = TEXT("/Script/Engine.Character");
const TCHAR *const MovementClass = TEXT("/Script/Engine.CharacterMovementComponent");

FString Exists(McpRecipeSteps::FWriter &W, const FString &Object) { return W.Pure(TEXT("IsValid"), McpRecipeSteps::SystemLib, {{TEXT("Object"), Object}}); }
FString Both(McpRecipeSteps::FWriter &W, const FString &A, const FString &B) { return W.Op(TEXT("BooleanAND"), A, B); }
FString Player(McpRecipeSteps::FWriter &W) { return W.Pure(TEXT("GetPlayerController"), McpRecipeSteps::StaticsLib, {{TEXT("PlayerIndex"), TEXT("0")}}); }
void Announce(McpRecipeSteps::FWriter &W, const TCHAR *Dispatcher, const FString &Rider) {
  const FString Id = W.Id();
  W.Do(W.S.Node(Id, TEXT("CallDelegate"), Dispatcher), Id, {{TEXT("Rider"), Rider}});
}
// The rider as a Character: its movement switched by Then; a rider that is no Character goes on without.
void AsCharacter(McpRecipeSteps::FWriter &W, TFunctionRef<void(const FString &Movement)> Then) {
  using namespace McpRecipeSteps;
  const FString Cast = W.Id();
  const TSharedPtr<FJsonObject> Step = W.S.Node(Cast, TEXT("Cast"));
  Step->SetStringField(TEXT("targetClass"), CharacterClass);
  W.S.Link(W.Get(Vars::Rider), FWriter::PinOf(Cast, TEXT("Object")));
  W.Join(Cast);
  W.Open = {FWriter::PinOf(Cast, TEXT("then"))};
  const FString Body = W.Id();
  W.S.Node(Body, TEXT("VariableGet"), TEXT("CharacterMovement"), CharacterClass);
  W.S.Link(FWriter::PinOf(Cast, TEXT("AsCharacter")), FWriter::PinOf(Body, TEXT("self")));
  Then(FWriter::PinOf(Body, TEXT("CharacterMovement")));
  W.Open.Add(FWriter::PinOf(Cast, TEXT("CastFailed")));
}

McpRecipeSteps::FSteps MountFunction() {
  using namespace McpRecipeSteps;
  FWriter W(TEXT("cm"), TEXT("$fcm.then"));
  const FString Rider = W.Pure(TEXT("GetPlayerPawn"), StaticsLib, {{TEXT("PlayerIndex"), TEXT("0")}});
  const FString Near = W.Op(TEXT("LessEqual_DoubleDouble"),
                            W.Pure(TEXT("Vector_Distance"), MathLib, {{TEXT("V1"), W.Pure(TEXT("K2_GetActorLocation"), ActorClass, {{TEXT("self"), Rider}})},
                                                                      {TEXT("V2"), W.Pure(TEXT("K2_GetActorLocation"), ActorClass, {})}}),
                            W.Get(Vars::MountReach));
  const FString Free = W.Pure(TEXT("Not_PreBool"), MathLib, {{TEXT("A"), W.Get(Vars::Mounted)}});
  W.If(Both(W, Both(W, Exists(W, Rider), Exists(W, Player(W))), Both(W, Free, Near)));
  W.Set(Vars::Rider, Rider);
  W.Set(Vars::Brain, W.Pure(TEXT("GetController"), PawnClass, {}));
  W.Call(TEXT("StopMovement"), ControllerClass, {{TEXT("self"), W.Get(Vars::Brain)}});
  W.Call(TEXT("SetActorEnableCollision"), ActorClass, {{TEXT("self"), W.Get(Vars::Rider)}, {TEXT("bNewActorEnableCollision"), TEXT("false")}});
  AsCharacter(W, [&W](const FString &Movement) { W.Call(TEXT("DisableMovement"), MovementClass, {{TEXT("self"), Movement}}); });
  W.Call(TEXT("K2_AttachToActor"), ActorClass, {{TEXT("self"), W.Get(Vars::Rider)}, {TEXT("ParentActor"), W.Self()}, {TEXT("LocationRule"), TEXT("SnapToTarget")},
                                                {TEXT("RotationRule"), TEXT("SnapToTarget")}, {TEXT("ScaleRule"), TEXT("KeepWorld")}});
  W.Call(TEXT("K2_SetActorRelativeLocation"), ActorClass,
         {{TEXT("self"), W.Get(Vars::Rider)}, {TEXT("NewRelativeLocation"), W.Pure(TEXT("MakeVector"), MathLib, {{TEXT("Z"), W.Get(Vars::SeatHeight)}})}});
  W.Call(TEXT("Possess"), ControllerClass, {{TEXT("self"), Player(W)}, {TEXT("InPawn"), W.Self()}});
  W.Set(Vars::Mounted, TEXT("true"));
  Announce(W, TEXT("OnCompanionMounted"), W.Get(Vars::Rider));
  return W.S;
}

McpRecipeSteps::FSteps DismountFunction() {
  using namespace McpRecipeSteps;
  FWriter W(TEXT("cx"), TEXT("$fcx.then"));
  W.If(Both(W, W.Get(Vars::Mounted), Exists(W, W.Get(Vars::Rider))));
  W.Call(TEXT("Possess"), ControllerClass, {{TEXT("self"), Player(W)}, {TEXT("InPawn"), W.Get(Vars::Rider)}});
  W.Call(TEXT("K2_DetachFromActor"), ActorClass, {{TEXT("self"), W.Get(Vars::Rider)}, {TEXT("LocationRule"), TEXT("KeepWorld")},
                                                  {TEXT("RotationRule"), TEXT("KeepWorld")}, {TEXT("ScaleRule"), TEXT("KeepWorld")}});
  const FString Side = W.Pure(TEXT("Multiply_VectorFloat"), MathLib, {{TEXT("A"), W.Pure(TEXT("GetActorRightVector"), ActorClass, {})}, {TEXT("B"), W.Get(Vars::DismountSide)}});
  W.Call(TEXT("K2_SetActorLocation"), ActorClass, {{TEXT("self"), W.Get(Vars::Rider)}, {TEXT("NewLocation"), W.Op(TEXT("Add_VectorVector"), W.Pure(TEXT("K2_GetActorLocation"), ActorClass, {}), Side)},
                                                   {TEXT("bTeleport"), TEXT("true")}});
  W.Call(TEXT("SetActorEnableCollision"), ActorClass, {{TEXT("self"), W.Get(Vars::Rider)}, {TEXT("bNewActorEnableCollision"), TEXT("true")}});
  AsCharacter(W, [&W](const FString &Movement) { W.Call(TEXT("SetMovementMode"), MovementClass, {{TEXT("self"), Movement}, {TEXT("NewMovementMode"), TEXT("MOVE_Walking")}}); });
  const FString NoBrain = W.If(Exists(W, W.Get(Vars::Brain)));
  W.Call(TEXT("Possess"), ControllerClass, {{TEXT("self"), W.Get(Vars::Brain)}, {TEXT("InPawn"), W.Self()}});
  W.Open.Add(NoBrain);
  W.Set(Vars::Mounted, TEXT("false"));
  Announce(W, TEXT("OnCompanionDismounted"), W.Get(Vars::Rider));
  return W.S;
}
} // namespace

TSharedPtr<FJsonObject> MountRecipe(const FString &Key) {
  using namespace McpRecipeSteps;
  const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
  Out->SetStringField(TEXT("description"), TEXT("Companion mount: a key near it seats the player on it and hands it the player's control; again sets the player down."));
  Out->SetStringField(TEXT("tag"), TEXT("CompanionMount"));
  Out->SetArrayField(TEXT("functions"), {Function(TEXT("fcm"), TEXT("CompanionMount"), {}, {}, false, MountFunction()),
                                         Function(TEXT("fcx"), TEXT("CompanionDismount"), {}, {}, false, DismountFunction())});
  const TSharedPtr<FJsonObject> Hook = MakeShared<FJsonObject>();
  Hook->SetStringField(TEXT("id"), TEXT("ckTick"));
  Hook->SetStringField(TEXT("event"), TEXT("Tick"));
  Out->SetArrayField(TEXT("hooks"), {MakeShared<FJsonValueObject>(Hook)});
  FWriter W(TEXT("ck"), TEXT("$ckTick.then"));
  const FString Controller = Player(W);
  W.If(Both(W, Exists(W, Controller), W.Pure(TEXT("WasInputKeyJustPressed"), TEXT("/Script/Engine.PlayerController"), {{TEXT("self"), Controller}, {TEXT("Key"), Key}})));
  const FString Mount = W.If(W.Get(Vars::Mounted));
  W.Call(TEXT("CompanionDismount"), FString(), {});
  W.Open = {Mount};
  W.Call(TEXT("CompanionMount"), FString(), {});
  Out->SetArrayField(TEXT("eventGraph"), W.S.Out);
  return Out;
}
} // namespace McpCompanion
