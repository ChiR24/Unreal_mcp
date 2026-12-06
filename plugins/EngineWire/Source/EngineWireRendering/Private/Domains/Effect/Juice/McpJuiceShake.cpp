// Copyright (c) 2025 EngineWire Contributors
// The juice's camera shake: a Blueprint of CameraShakeBase whose root pattern is Perlin noise (EngineCameras, reached
// by reflection so nothing links it), short, with a fast blend in and a blend out to rest, and one instance at a time
// (a second hit restarts it rather than piling a second shake on top). PlayShake runs a shake from C++ with no camera:
// the pattern is updated frame by frame on a view at rest and the view's turn and move are read back.
#include "Domains/Effect/Juice/McpJuice.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"
#include "Foundation/BridgeHelpers/Responses/McpRuleJudge.h"
#include "Safety/McpSafeOperationsAssetSave.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Camera/CameraShakeBase.h"
#include "Camera/CameraTypes.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

namespace McpJuice {
namespace {
bool Close(double A, double B, double Tolerance) { return FMath::Abs(A - B) <= Tolerance * FMath::Max(1.0, FMath::Abs(B)); }

void SetFloat(UObject &Object, const TCHAR *Name, double Value) {
  if (FFloatProperty *P = CastField<FFloatProperty>(Object.GetClass()->FindPropertyByName(Name))) {
    P->SetPropertyValue_InContainer(&Object, static_cast<float>(Value));
  }
}

// A FPerlinNoiseShaker {Amplitude, Frequency} field of the pattern.
void SetShaker(UObject &Pattern, const TCHAR *Name, double Amplitude, double Frequency) {
  const FStructProperty *P = CastField<FStructProperty>(Pattern.GetClass()->FindPropertyByName(Name));
  if (!P) {
    return;
  }
  void *Shaker = P->ContainerPtrToValuePtr<void>(&Pattern);
  if (FFloatProperty *A = CastField<FFloatProperty>(P->Struct->FindPropertyByName(TEXT("Amplitude")))) {
    A->SetPropertyValue_InContainer(Shaker, static_cast<float>(Amplitude));
  }
  if (FFloatProperty *F = CastField<FFloatProperty>(P->Struct->FindPropertyByName(TEXT("Frequency")))) {
    F->SetPropertyValue_InContainer(Shaker, static_cast<float>(Frequency));
  }
}
} // namespace

UClass *MakeShake(const FString &Path, const FShake &Shake, FString &OutWhy) {
  UClass *Perlin = LoadObject<UClass>(nullptr, PerlinPattern);
  if (!Perlin || !Perlin->IsChildOf(UCameraShakePattern::StaticClass())) {
    OutWhy = TEXT("the Perlin noise camera shake pattern is missing: enable the EngineCameras plugin, or give shakeClass");
    return nullptr;
  }
  const FString PackageName = FPackageName::ObjectPathToPackageName(Path);
  const FString ObjectPath = PackageName + TEXT(".") + FPackageName::GetShortName(PackageName);
  UObject *Any = StaticLoadObject(UObject::StaticClass(), nullptr, *ObjectPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
  UBlueprint *Asset = Cast<UBlueprint>(Any);
  if ((Any && !Asset) || (Asset && (!Asset->ParentClass || !Asset->ParentClass->IsChildOf(UCameraShakeBase::StaticClass())))) {
    OutWhy = FString::Printf(TEXT("%s exists and is not a camera shake Blueprint: give shakeClass"), *PackageName);
    return nullptr;
  }
  if (!Asset) {
    FString Code;
    UPackage *Package = McpCreatePackageForNewAsset(PackageName, OutWhy, Code);
    Asset = Package ? FKismetEditorUtilities::CreateBlueprint(UCameraShakeBase::StaticClass(), Package, FName(*FPackageName::GetShortName(PackageName)), BPTYPE_Normal,
                                                              UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass())
                    : nullptr;
    if (!Asset) {
      OutWhy = OutWhy.IsEmpty() ? FString::Printf(TEXT("Could not create %s"), *PackageName) : OutWhy;
      return nullptr;
    }
    FAssetRegistryModule::AssetCreated(Asset);
  }
  UCameraShakeBase *Cdo = Asset->GeneratedClass ? Cast<UCameraShakeBase>(Asset->GeneratedClass->GetDefaultObject()) : nullptr;
  if (!Cdo) {
    OutWhy = FString::Printf(TEXT("%s did not compile to a camera shake"), *PackageName);
    return nullptr;
  }
  Cdo->Modify();
  UCameraShakePattern *Pattern = Cdo->GetRootShakePattern();
  if (!Pattern || !Pattern->IsA(Perlin)) {
    // As the details panel makes an instanced default: owned by the class default, with its flags.
    Pattern = NewObject<UCameraShakePattern>(Cdo, Perlin, NAME_None, Cdo->GetMaskedFlags(RF_PropagateToSubObjects) | RF_Transactional);
    Cdo->SetRootShakePattern(Pattern);
  }
  Pattern->Modify();
  SetFloat(*Pattern, TEXT("Duration"), Shake.Duration);
  SetFloat(*Pattern, TEXT("BlendInTime"), Shake.BlendIn);
  SetFloat(*Pattern, TEXT("BlendOutTime"), Shake.BlendOut);
  for (const TCHAR *Name : {TEXT("LocationAmplitudeMultiplier"), TEXT("LocationFrequencyMultiplier"), TEXT("RotationAmplitudeMultiplier"), TEXT("RotationFrequencyMultiplier")}) {
    SetFloat(*Pattern, Name, 1.0);
  }
  // Pitch and yaw at the angle, roll at half (a tilt reads as violent sooner), each at its own frequency so the
  // axes do not move together; the move likewise.
  SetShaker(*Pattern, TEXT("Pitch"), Shake.Angle, Shake.Frequency);
  SetShaker(*Pattern, TEXT("Yaw"), Shake.Angle, Shake.Frequency * 1.13);
  SetShaker(*Pattern, TEXT("Roll"), Shake.Angle * 0.5, Shake.Frequency * 0.87);
  SetShaker(*Pattern, TEXT("X"), Shake.Offset, Shake.Frequency);
  SetShaker(*Pattern, TEXT("Y"), Shake.Offset, Shake.Frequency * 1.13);
  SetShaker(*Pattern, TEXT("Z"), Shake.Offset, Shake.Frequency * 0.87);
  SetShaker(*Pattern, TEXT("FOV"), 0, 0);
  if (FBoolProperty *Single = CastField<FBoolProperty>(UCameraShakeBase::StaticClass()->FindPropertyByName(TEXT("bSingleInstance")))) {
    Single->SetPropertyValue_InContainer(Cdo, true);
  }
  // A Blueprint class copies to its instances only the defaults that differed from its parent's when it compiled:
  // compiled again, the pattern is one of them (and is carried to the new class default).
  FKismetEditorUtilities::CompileBlueprint(Asset);
  const UCameraShakeBase *Compiled = Asset->GeneratedClass ? Cast<UCameraShakeBase>(Asset->GeneratedClass->GetDefaultObject()) : nullptr;
  if (!Compiled || !Compiled->GetRootShakePattern() || !Compiled->GetRootShakePattern()->IsA(Perlin)) {
    OutWhy = FString::Printf(TEXT("%s lost its Perlin pattern when it compiled"), *PackageName);
    return nullptr;
  }
  Asset->MarkPackageDirty();
  if (!McpSafeOperations::McpSafeAssetSave(Asset)) {
    OutWhy = FString::Printf(TEXT("%s could not be saved"), *PackageName);
    return nullptr;
  }
  return Asset->GeneratedClass;
}

FShakeTrace PlayShake(UClass &Class, double Scale, double Seconds) {
  FShakeTrace Out;
  if (!Class.IsChildOf(UCameraShakeBase::StaticClass())) {
    return Out;
  }
  UCameraShakeBase *Shake = NewObject<UCameraShakeBase>(GetTransientPackage(), &Class, NAME_None, RF_Transient);
  // A Perlin pattern starts each axis at a random offset into its noise: the same seed for every play makes two
  // plays at different scales comparable.
  FMath::RandInit(20261124);
  Shake->StartShake(nullptr, static_cast<float>(Scale), ECameraShakePlaySpace::CameraLocal);
  TArray<double> Angles;
  for (double T = FrameSeconds; T <= Seconds + 1e-9; T += FrameSeconds) {
    FMinimalViewInfo View;
    View.Location = FVector::ZeroVector;
    View.Rotation = FRotator::ZeroRotator;
    Shake->UpdateAndApplyCameraShake(static_cast<float>(FrameSeconds), 1.0f, View);
    const FRotator Turn = View.Rotation.GetNormalized();
    const double Angle = FMath::Max3(FMath::Abs(Turn.Pitch), FMath::Abs(Turn.Yaw), FMath::Abs(Turn.Roll));
    Angles.Add(Angle);
    Out.PeakAngle = FMath::Max(Out.PeakAngle, Angle);
    Out.PeakOffset = FMath::Max(Out.PeakOffset, View.Location.Size());
    if (Shake->IsFinished()) {
      Out.FinishedAt = T;
      break;
    }
  }
  // The global stream is the game's too (rand() keeps no state to save): it is seeded afresh, so the game does not
  // draw the same numbers every run after this.
  FMath::RandInit(static_cast<int32>(FPlatformTime::Cycles()));
  // The turn over the last tenth of a second played: a shake that blends out ends near rest.
  const int32 Tail = FMath::Max(1, FMath::RoundToInt(0.1 / FrameSeconds));
  for (int32 I = FMath::Max(0, Angles.Num() - 1 - Tail); I < Angles.Num() - 1; ++I) {
    Out.TailAngle = FMath::Max(Out.TailAngle, Angles[I]);
  }
  Shake->StopShake(true);
  Shake->TeardownShake();
  Shake->MarkAsGarbage();
  return Out;
}

void JudgeShake(UClass *Shake, FMcpRuleJudge &Judge, const TSharedPtr<FJsonObject> &Out) {
  if (!Shake) {
    return;
  }
  const FShakeTrace Full = PlayShake(*Shake, 1.0, 3.0), Quarter = PlayShake(*Shake, 0.25, 3.0);
  Judge(TEXT("shake"), Full.PeakAngle > 0.05 || Full.PeakOffset > 0.05, TEXT("the shake does not move the view"));
  Judge(TEXT("shake"), Full.FinishedAt > 0, TEXT("the shake does not finish within 3 s"));
  Judge(TEXT("shake"), Full.TailAngle <= 0.5 * Full.PeakAngle, FString::Printf(TEXT("the shake ends at %.2f degrees of a %.2f peak: it does not blend out to rest"), Full.TailAngle, Full.PeakAngle));
  Judge(TEXT("shake"), Full.PeakAngle <= 0 || Close(Quarter.PeakAngle / Full.PeakAngle, 0.25, 0.02),
        FString::Printf(TEXT("at a quarter scale the shake peaks at %.3f of its full peak"), Full.PeakAngle > 0 ? Quarter.PeakAngle / Full.PeakAngle : 0.0));
  const UCameraShakeBase *Cdo = Cast<UCameraShakeBase>(Shake->GetDefaultObject());
  const FBoolProperty *Single = CastField<FBoolProperty>(UCameraShakeBase::StaticClass()->FindPropertyByName(TEXT("bSingleInstance")));
  Judge(TEXT("stacking"), Cdo && Single && Single->GetPropertyValue_InContainer(Cdo), TEXT("the shake plays several instances at once: hits pile shakes on top of each other"));
  const TSharedPtr<FJsonObject> Trace = MakeShared<FJsonObject>();
  Trace->SetStringField(TEXT("class"), Shake->GetPathName());
  Trace->SetNumberField(TEXT("peakAngle"), Full.PeakAngle);
  Trace->SetNumberField(TEXT("peakOffset"), Full.PeakOffset);
  Trace->SetNumberField(TEXT("seconds"), Full.FinishedAt);
  Trace->SetNumberField(TEXT("tailAngle"), Full.TailAngle);
  Out->SetObjectField(TEXT("shake"), Trace);
}
} // namespace McpJuice
