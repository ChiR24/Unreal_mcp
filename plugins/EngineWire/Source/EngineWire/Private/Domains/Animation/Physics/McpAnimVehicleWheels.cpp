// Copyright (c) 2025 EngineWire Contributors
//
// configure_vehicle's wheels on a Chaos vehicle. Chaos keeps a wheel's radius, width, grip, steering, drive and
// handbrake on its wheel class (a UChaosVehicleWheel subclass), not on the vehicle's WheelSetups, which hold only the
// class, the bone and an offset: set by name on the setup, those values were skipped, and every wheel kept the base
// class, which neither steers nor drives, so the car could not move. Each distinct wheel asked for becomes a wheel
// Blueprint named by its settings (BPW_R32_W20_G2_Steer50 ...), made once in wheelClassPath and reused by every vehicle
// that asks for the same wheel. With no wheel saying whether it steers or drives, a car steers with its front axle (the
// wheels ahead of the middle of the wheelbase) and drives and handbrakes with the rest, as the engine's own vehicle
// templates do.

#include "Domains/Animation/Physics/McpAnimVehicleConfig.h"
#include "Core/Compatibility/McpVersionCompatibility.h"

#if MCP_HAS_CHAOS_WHEELED_VEHICLE
#include "AnimationRuntime.h"
#include "ChaosVehicleWheel.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/SkeletalMesh.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Safety/McpSafeOperationsAssetDelete.h"
#include "Safety/McpSafeOperationsAssetSave.h"

namespace McpAnimationHandlers {
namespace {
struct FMcpWheelSpec {
  FName Bone;
  FVector Offset = FVector::ZeroVector;
  double Radius = 32.0, Width = 20.0, Grip = 2.0, SteerAngle = 0.0;
  bool bSteer = false, bDrive = false, bHandbrake = false;
  double X = 0.0;
};

FString McpWheelNumber(double Value) {
  return FString::SanitizeFloat(Value, 0).Replace(TEXT("."), TEXT("p")).Replace(TEXT("-"), TEXT("m"));
}

FString McpWheelClassName(const FMcpWheelSpec &Spec) {
  return FString::Printf(TEXT("BPW_R%s_W%s_G%s%s%s%s"), *McpWheelNumber(Spec.Radius), *McpWheelNumber(Spec.Width), *McpWheelNumber(Spec.Grip),
                         Spec.bSteer ? *(TEXT("_Steer") + McpWheelNumber(Spec.SteerAngle)) : TEXT(""), Spec.bDrive ? TEXT("_Drive") : TEXT(""),
                         Spec.bHandbrake ? TEXT("_Hb") : TEXT(""));
}

UBlueprint *McpLoadWheel(const FMcpWheelSpec &Spec, const FString &Folder) {
  const FString Name = McpWheelClassName(Spec);
  return LoadObject<UBlueprint>(nullptr, *(Folder / Name + TEXT(".") + Name), nullptr, LOAD_NoWarn | LOAD_Quiet);
}

// Whether the wheel Blueprint for Spec can be used or made under Folder, before anything is: an existing one must be a
// Chaos wheel and, as its defaults are written, within the caller's paths; a new one must pass McpCheckNewAssetPath.
bool McpWheelUsable(const FMcpWheelSpec &Spec, const FString &Folder, FString &OutError) {
  const FString PackagePath = Folder / McpWheelClassName(Spec);
  if (const UBlueprint *Existing = McpLoadWheel(Spec, Folder)) {
    if (!Existing->GeneratedClass || !Existing->GeneratedClass->IsChildOf(UChaosVehicleWheel::StaticClass())) {
      OutError = FString::Printf(TEXT("%s is not a Chaos vehicle wheel Blueprint."), *PackagePath);
      return false;
    }
    if (McpSafeOperations::IsEngineContentPackage(PackagePath) || !McpCapabilityPrincipal::ActiveRequestPermitsPath(PackagePath)) {
      OutError = FString::Printf(TEXT("%s is engine content or outside this caller's paths, so its wheel settings cannot be written."), *PackagePath);
      return false;
    }
    return true;
  }
  FString Code;
  return McpCheckNewAssetPath(PackagePath, OutError, Code);
}

// The wheel Blueprint for Spec under Folder: the one already there, else a new one, with Spec on its defaults.
UClass *McpWheelClass(const FMcpWheelSpec &Spec, const FString &Folder, FString &OutError, bool &bOutCreated) {
  const FString Name = McpWheelClassName(Spec);
  const FString PackagePath = Folder / Name;
  UBlueprint *Blueprint = McpLoadWheel(Spec, Folder);
  bOutCreated = Blueprint == nullptr;
  if (!Blueprint) {
    FString Code;
    UPackage *Package = McpCreatePackageForNewAsset(PackagePath, OutError, Code);
    if (!Package) {
      return nullptr;
    }
    Blueprint = FKismetEditorUtilities::CreateBlueprint(UChaosVehicleWheel::StaticClass(), Package, *Name, BPTYPE_Normal,
                                                        UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
  }
  if (!Blueprint || !Blueprint->GeneratedClass || !Blueprint->GeneratedClass->IsChildOf(UChaosVehicleWheel::StaticClass())) {
    OutError = FString::Printf(TEXT("%s is not a Chaos vehicle wheel Blueprint."), *PackagePath);
    return nullptr;
  }
  UChaosVehicleWheel *Wheel = Blueprint->GeneratedClass->GetDefaultObject<UChaosVehicleWheel>();
  Wheel->Modify();
  Wheel->WheelRadius = static_cast<float>(Spec.Radius);
  Wheel->WheelWidth = static_cast<float>(Spec.Width);
  Wheel->FrictionForceMultiplier = static_cast<float>(Spec.Grip);
  Wheel->bAffectedBySteering = Spec.bSteer;
  Wheel->MaxSteerAngle = static_cast<float>(Spec.bSteer ? Spec.SteerAngle : 0.0);
  Wheel->bAffectedByEngine = Spec.bDrive;
  Wheel->bAffectedByHandbrake = Spec.bHandbrake;
  Wheel->bAffectedByBrake = true;
  Wheel->AxleType = EAxleType::Undefined; // the wheel's own bAffectedByEngine decides, whatever the differential
  Blueprint->MarkPackageDirty();
  McpSafeOperations::McpAnnounceIfNew(Blueprint);
  McpSafeOperations::McpSafeAssetSave(Blueprint);
  return Blueprint->GeneratedClass;
}
} // namespace

int32 ConfigureChaosWheels(UChaosWheeledVehicleMovementComponent *Movement, const USkeletalMeshComponent *Mesh,
                           const TSharedPtr<FJsonObject> &Payload, TArray<TSharedPtr<FJsonValue>> &OutRows, FString &OutError) {
  const TArray<TSharedPtr<FJsonValue>> *Wheels = nullptr;
  if (!Payload->TryGetArrayField(TEXT("wheels"), Wheels) || !Wheels) {
    return 0;
  }
  const USkeletalMesh *Asset = Mesh ? MCP_SKELETAL_MESH_ASSET(Mesh) : nullptr;
  TArray<FMcpWheelSpec> Specs;
  bool bAnyRole = false;
  for (const TSharedPtr<FJsonValue> &Value : *Wheels) {
    const TSharedPtr<FJsonObject> *Object = nullptr;
    if (!Value->TryGetObject(Object) || !Object) {
      // Skipped, it left the vehicle with fewer wheels than asked, or with none at all.
      OutError = FString::Printf(TEXT("wheels[%d] is no object ({boneName, radius, ...})."), Specs.Num());
      return 0;
    }
    const FJsonObject &In = **Object;
    FMcpWheelSpec Spec;
    FString BoneName;
    In.TryGetStringField(TEXT("boneName"), BoneName);
    Spec.Bone = FName(*BoneName);
    const int32 Bone = Asset ? Asset->GetRefSkeleton().FindBoneIndex(Spec.Bone) : INDEX_NONE;
    if (Bone == INDEX_NONE) {
      // Chaos refuses to create a vehicle with a wheel on no bone, and puts a wheel on a missing bone at the mesh origin.
      OutError = FString::Printf(TEXT("Wheel %d names bone '%s', which the vehicle's skeletal mesh %s does not have: each Chaos wheel sits on a bone of it."),
                                 Specs.Num(), *Spec.Bone.ToString(), Asset ? *Asset->GetPathName() : TEXT("(none)"));
      return 0;
    }
    const TSharedPtr<FJsonObject> *Offset = nullptr;
    if (In.TryGetObjectField(TEXT("offset"), Offset) && Offset) {
      (*Offset)->TryGetNumberField(TEXT("x"), Spec.Offset.X);
      (*Offset)->TryGetNumberField(TEXT("y"), Spec.Offset.Y);
      (*Offset)->TryGetNumberField(TEXT("z"), Spec.Offset.Z);
    }
    In.TryGetNumberField(TEXT("radius"), Spec.Radius);
    In.TryGetNumberField(TEXT("width"), Spec.Width);
    In.TryGetNumberField(TEXT("friction"), Spec.Grip);
    const bool bHasSteering = In.TryGetBoolField(TEXT("steering"), Spec.bSteer);
    const bool bHasDrive = In.TryGetBoolField(TEXT("drive"), Spec.bDrive);
    bAnyRole = bAnyRole || bHasSteering || bHasDrive;
    In.TryGetBoolField(TEXT("handbrake"), Spec.bHandbrake);
    Spec.SteerAngle = 40.0;
    In.TryGetNumberField(TEXT("maxSteerAngle"), Spec.SteerAngle);
    Spec.X = FAnimationRuntime::GetComponentSpaceTransformRefPose(Asset->GetRefSkeleton(), Bone).GetLocation().X + Spec.Offset.X;
    Specs.Add(Spec);
  }
  if (!bAnyRole && Specs.Num() > 0) {
    double Front = -UE_BIG_NUMBER, Back = UE_BIG_NUMBER;
    for (const FMcpWheelSpec &Spec : Specs) {
      Front = FMath::Max(Front, Spec.X);
      Back = FMath::Min(Back, Spec.X);
    }
    for (FMcpWheelSpec &Spec : Specs) {
      Spec.bSteer = Front - Back > 1.0 && Spec.X > (Front + Back) * 0.5;
      Spec.bDrive = Spec.bHandbrake = !Spec.bSteer;
    }
  }
  if (Specs.IsEmpty()) {
    OutError = TEXT("wheels holds no wheel: give each as {boneName, radius, ...}, or leave wheels out to keep the vehicle's own.");
    return 0;
  }
  // Every wheel class is checked before the first is made or changed; one made here is taken back out if a later fails.
  const FString Folder = Payload->HasTypedField<EJson::String>(TEXT("wheelClassPath")) ? Payload->GetStringField(TEXT("wheelClassPath")) : TEXT("/Game/Vehicles/Wheels");
  for (const FMcpWheelSpec &Spec : Specs) {
    if (!McpWheelUsable(Spec, Folder, OutError)) {
      return 0;
    }
  }
  if (!Movement) {
    return Specs.Num();  // the plan only: nothing is made
  }
  TArray<FChaosWheelSetup> Setups;
  TArray<FString> Made;
  for (const FMcpWheelSpec &Spec : Specs) {
    bool bCreated = false;
    UClass *Class = McpWheelClass(Spec, Folder, OutError, bCreated);
    if (bCreated && Class) {
      Made.Add(Class->GetOutermost()->GetName());
    }
    if (!Class) {
      for (const FString &Each : Made) {
        McpSafeOperations::McpDeleteAssetAndFile(Each);
      }
      return 0;
    }
    FChaosWheelSetup &Setup = Setups.AddDefaulted_GetRef();
    Setup.WheelClass = Class;
    Setup.BoneName = Spec.Bone;
    Setup.AdditionalOffset = Spec.Offset;
    const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
    Row->SetStringField(TEXT("boneName"), Spec.Bone.ToString());
    Row->SetStringField(TEXT("wheelClass"), Class->GetPathName());
    Row->SetBoolField(TEXT("wheelClassCreated"), bCreated);
    Row->SetBoolField(TEXT("steering"), Spec.bSteer);
    Row->SetBoolField(TEXT("drive"), Spec.bDrive);
    Row->SetBoolField(TEXT("handbrake"), Spec.bHandbrake);
    Row->SetNumberField(TEXT("radius"), Spec.Radius);
    OutRows.Add(MakeShared<FJsonValueObject>(Row));
  }
  Movement->Modify();
  Movement->WheelSetups = MoveTemp(Setups);
  return Movement->WheelSetups.Num();
}

FString ConfigureChaosTorqueCurve(UChaosWheeledVehicleMovementComponent *Movement, const TSharedPtr<FJsonObject> &Payload) {
  // Chaos runs no engine at all for a vehicle whose torque curve has no keys ("disabling mechanical simulation"): its
  // throttle then turns no wheel. A curve given is [[rpm, torque share], ...]; with none, a new vehicle gets a petrol
  // engine's shape over 0..MaxRPM (65% at idle, full torque at 60%, 75% at the red line) and one already set keeps its own.
  const TSharedPtr<FJsonObject> *Engine = nullptr;
  const TArray<TSharedPtr<FJsonValue>> *Points = nullptr;
  const bool bGiven = Payload->TryGetObjectField(TEXT("engine"), Engine) && Engine && (*Engine)->TryGetArrayField(TEXT("torqueCurve"), Points) && Points->Num() > 0;
  // A curve given with no [rpm, torque] pair in it would empty the curve, and Chaos then runs no engine.
  const bool bAnyPair = bGiven && Points->ContainsByPredicate([](const TSharedPtr<FJsonValue> &Point) {
    const TArray<TSharedPtr<FJsonValue>> *Pair = nullptr;
    return Point->TryGetArray(Pair) && Pair->Num() == 2 && (*Pair)[0]->Type == EJson::Number && (*Pair)[1]->Type == EJson::Number;
  });
  if (bGiven && !bAnyPair) {
    return TEXT("invalid");
  }
  if (!Movement) {
    return TEXT("ok");  // the plan only
  }
  FRichCurve *Curve = Movement->EngineSetup.TorqueCurve.GetRichCurve();
  if (!bGiven && !Curve->IsEmpty()) {
    return TEXT("kept");
  }
  Movement->Modify();
  Curve->Reset();
  if (bGiven) {
    for (const TSharedPtr<FJsonValue> &Point : *Points) {
      const TArray<TSharedPtr<FJsonValue>> *Pair = nullptr;
      if (Point->TryGetArray(Pair) && Pair->Num() == 2 && (*Pair)[0]->Type == EJson::Number && (*Pair)[1]->Type == EJson::Number) {
        Curve->AddKey(static_cast<float>((*Pair)[0]->AsNumber()), static_cast<float>((*Pair)[1]->AsNumber()));
      }
    }
    return TEXT("given");
  }
  const float Red = Movement->EngineSetup.MaxRPM;
  for (const FVector2f Key : {FVector2f(0.f, 0.65f), FVector2f(0.3f, 0.9f), FVector2f(0.6f, 1.f), FVector2f(0.85f, 0.95f), FVector2f(1.f, 0.75f)}) {
    Curve->AddKey(Key.X * Red, Key.Y);
  }
  return TEXT("default");
}

TSharedPtr<FJsonObject> ConfigureChaosGearbox(UChaosWheeledVehicleMovementComponent *Movement) {
  // Chaos's own defaults change up at 4500 rpm on an engine whose MaxRPM is 4500, which its RPM approaches but never
  // reaches: an automatic gearbox then stays in first and the car tops out near 60 km/h. It changes up at 90% of MaxRPM.
  // A forward ratio not below the one before it (the four default ratios twice over, as a copied setup can hold) would
  // shift back into a low gear at speed: only the falling run is kept.
  FVehicleTransmissionConfig &Gearbox = Movement->TransmissionSetup;
  const float MaxRpm = Movement->EngineSetup.MaxRPM;
  const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
  TArray<float> Falling;
  for (const float Ratio : Gearbox.ForwardGearRatios) {
    if (Ratio > 0.f && (Falling.Num() == 0 || Ratio < Falling.Last())) {
      Falling.Add(Ratio);
    }
  }
  const bool bShiftStuck = Gearbox.bUseAutomaticGears && MaxRpm > 0.f && Gearbox.ChangeUpRPM >= MaxRpm * 0.98f;
  if (!bShiftStuck && Falling.Num() == Gearbox.ForwardGearRatios.Num()) {
    return Out;
  }
  Movement->Modify();
  if (bShiftStuck) {
    Out->SetNumberField(TEXT("changeUpRpmWas"), Gearbox.ChangeUpRPM);
    Gearbox.ChangeUpRPM = MaxRpm * 0.9f;
    Out->SetNumberField(TEXT("changeUpRpm"), Gearbox.ChangeUpRPM);
  }
  if (Falling.Num() != Gearbox.ForwardGearRatios.Num() && Falling.Num() > 0) {
    Out->SetNumberField(TEXT("forwardGearsWere"), Gearbox.ForwardGearRatios.Num());
    Gearbox.ForwardGearRatios = Falling;
    Out->SetNumberField(TEXT("forwardGears"), Falling.Num());
  }
  return Out;
}
} // namespace McpAnimationHandlers
#endif
