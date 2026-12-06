// Copyright (c) 2025 EngineWire Contributors
// compile_camera_envelope: a Character's spring-arm camera fitted to an area. A Blueprint with no arm gets one
// (CameraBoom on the root, following the controller's rotation, and FollowCamera at its end). For each probe size and
// socket height tried, the longest arm between minArm and maxArm whose views keep the envelope (McpCamEnvelope::FTally
// ::Holds) is found by bisection, a shorter arm never doing worse; the longest of those wins (more of the arm kept
// breaks a tie), else the one that keeps the most. The arm's defaults are set, the Blueprint compiled and saved.
#include "Domains/Character/Envelope/McpCamEnvelope.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Safety/McpSafeOperationsAssetSave.h"

#include "Camera/CameraComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/Blueprint.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "GameFramework/SpringArmComponent.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "ScopedTransaction.h"

namespace McpCamEnvelope {
namespace {
bool AddRig(UBlueprint &Blueprint) {
  USimpleConstructionScript *Scs = Blueprint.SimpleConstructionScript;
  USCS_Node *Boom = Scs ? Scs->CreateNode(USpringArmComponent::StaticClass(), TEXT("CameraBoom")) : nullptr;
  USCS_Node *Camera = Scs ? Scs->CreateNode(UCameraComponent::StaticClass(), TEXT("FollowCamera")) : nullptr;
  if (!Boom || !Camera) {
    return false;
  }
  USpringArmComponent *Arm = CastChecked<USpringArmComponent>(Boom->ComponentTemplate);
  Arm->bUsePawnControlRotation = true;
  Arm->SetRelativeLocation(FVector(0, 0, 60));
  CastChecked<UCameraComponent>(Camera->ComponentTemplate)->bUsePawnControlRotation = false;
  Camera->AttachToName = USpringArmComponent::SocketName;
  Scs->AddNode(Boom);
  Boom->AddChildNode(Camera);
  FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(&Blueprint);
  FKismetEditorUtilities::CompileBlueprint(&Blueprint);
  return true;
}

struct FPick {
  FRig Rig;
  FTally Tally;
  bool bHolds = false;
};
} // namespace

TSharedPtr<FJsonObject> Compile(UWorld &World, UBlueprint &Blueprint, const TSharedPtr<FJsonObject> &Payload, FString &OutWhy, FString &OutCode) {
  // Everything that can refuse runs before the Blueprint changes: the caller's paths, an inherited arm, the stand
  // points. A rig added and a refusal after it left the Blueprint changed and unsaved.
  if (McpSafeOperations::IsEngineContentPackage(Blueprint.GetOutermost()->GetName()) || !McpCapabilityPrincipal::ActiveRequestPermitsObject(&Blueprint)) {
    OutWhy = FString::Printf(TEXT("%s is engine content or outside this caller's paths"), *Blueprint.GetPathName());
    OutCode = TEXT("PATH_NOT_PERMITTED");
    return nullptr;
  }
  bool bOwn = false, bMade = false;
  FString NoArm;
  USpringArmComponent *Arm = ArmOf(Blueprint, NoArm, &bOwn);
  if (Arm && !bOwn) {
    OutWhy = FString::Printf(TEXT("%s's spring arm comes from a parent Blueprint: fit that one"), *Blueprint.GetName());
    OutCode = TEXT("RIG_INHERITED");
    return nullptr;
  }
  TArray<FVector> Points;
  FBox Area(ForceInit);
  if (!StandPoints(World, Blueprint, Payload, Points, Area, OutWhy, OutCode)) {
    return nullptr;
  }
  // The rig added and the arm's defaults are one undo step.
  const FScopedTransaction Transaction(NSLOCTEXT("EngineWire", "CompileCameraEnvelope", "Compile Camera Envelope"));
  if (!Arm) {
    Blueprint.Modify();
    if (Blueprint.SimpleConstructionScript) {
      Blueprint.SimpleConstructionScript->Modify();
    }
    bMade = AddRig(Blueprint);
    Arm = bMade ? ArmOf(Blueprint, OutWhy, &bOwn) : nullptr;
  }
  if (!Arm || !bOwn) {
    OutWhy = TEXT("The Blueprint could not take a spring arm");
    OutCode = TEXT("RIG_NOT_ADDED");
    return nullptr;
  }
  const FOptions O = OptionsOf(Payload);
  const double MinArm = FMath::Clamp(GetJsonNumberField(Payload, TEXT("minArm"), 150.0), 50.0, 3000.0);
  const double MaxArm = FMath::Clamp(GetJsonNumberField(Payload, TEXT("maxArm"), 600.0), MinArm, 3000.0);
  const FRig Base = RigOf(Blueprint, *Arm);
  const double Shoulder = GetJsonNumberField(Payload, TEXT("shoulder"), Base.SocketOffset.Y);
  TArray<double> Heights = {Base.SocketOffset.Z, 30.0, 60.0};
  if (Payload->HasField(TEXT("socketHeight"))) {
    Heights = {GetJsonNumberField(Payload, TEXT("socketHeight"))};
  }
  FPick Best;
  int32 Tried = 0;
  for (const double Probe : {12.0, 20.0}) {
    for (const double Height : Heights) {
      FRig Rig = Base;
      Rig.bCollision = true;
      Rig.Probe = Probe;
      Rig.SocketOffset = FVector(Base.SocketOffset.X, Shoulder, Height);
      auto Try = [&](double Length) {
        Rig.ArmLength = Length;
        ++Tried;
        return FPick{Rig, Evaluate(World, Rig, Points, O, nullptr), false};
      };
      FPick Low = Try(MinArm);
      Low.bHolds = Low.Tally.Holds(O);
      FPick Found = Low;
      if (Low.bHolds) {
        // The longest arm that holds, to 10 cm.
        double Lo = MinArm, Hi = MaxArm;
        FPick Top = Try(MaxArm);
        if (Top.Tally.Holds(O)) {
          Lo = Hi;
          Found = Top;
        }
        while (Hi - Lo > 10.0) {
          FPick Mid = Try(FMath::RoundToDouble((Lo + Hi) * 0.5));
          if (Mid.Tally.Holds(O)) {
            Lo = Mid.Rig.ArmLength;
            Found = Mid;
          } else {
            Hi = Mid.Rig.ArmLength;
          }
        }
        Found.bHolds = true;
      }
      const bool bBetter = Found.bHolds != Best.bHolds ? Found.bHolds
                           : Found.bHolds             ? (Found.Rig.ArmLength > Best.Rig.ArmLength ||
                                                         (Found.Rig.ArmLength == Best.Rig.ArmLength && Found.Tally.Kept() > Best.Tally.Kept()))
                                                      : Found.Tally.Kept() > Best.Tally.Kept();
      if (Best.Tally.Views == 0 || bBetter) {
        Best = Found;
      }
    }
  }
  Arm->Modify();
  Arm->TargetArmLength = Best.Rig.ArmLength;
  Arm->ProbeSize = Best.Rig.Probe;
  Arm->SocketOffset = Best.Rig.SocketOffset;
  Arm->bDoCollisionTest = true;
  FBlueprintEditorUtils::MarkBlueprintAsModified(&Blueprint);
  FKismetEditorUtilities::CompileBlueprint(&Blueprint);
  const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
  Out->SetBoolField(TEXT("rigAdded"), bMade);
  Out->SetNumberField(TEXT("armLength"), Best.Rig.ArmLength);
  Out->SetNumberField(TEXT("probeSize"), Best.Rig.Probe);
  Out->SetArrayField(TEXT("socketOffset"), {MakeShared<FJsonValueNumber>(Best.Rig.SocketOffset.X), MakeShared<FJsonValueNumber>(Best.Rig.SocketOffset.Y),
                                            MakeShared<FJsonValueNumber>(Best.Rig.SocketOffset.Z)});
  Out->SetBoolField(TEXT("fits"), Best.bHolds);
  Out->SetNumberField(TEXT("tried"), Tried);
  Out->SetNumberField(TEXT("points"), Points.Num());
  Out->SetBoolField(TEXT("saved"), McpSafeOperations::McpSafeAssetSave(&Blueprint));
  return Out;
}
} // namespace McpCamEnvelope
