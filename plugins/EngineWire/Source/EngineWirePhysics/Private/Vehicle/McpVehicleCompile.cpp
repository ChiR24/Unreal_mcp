// Copyright (c) 2025 EngineWire Contributors
//
// animation_physics compile_vehicle: a placed Chaos wheeled vehicle tuned to an understeer gradient at a speed and a
// grip limit the front axle reaches first (McpVehicleTune.h). Chaos keeps a wheel's cornering stiffness and friction
// on its wheel class, which other vehicles may share, so each tuned wheel gets a child Blueprint of its own class
// (BPW_..._C<stiffness>_F<friction>, or _G<graph tag>_F<friction> for a wheel with a LateralSlipGraph, every other
// setting inherited), made once and reused, and the vehicle's wheel setups are pointed at them. With tyre (or
// frontTyre, rearTyre) each axle's wheels first get a Magic Formula's graph (McpVehicleFit.h), and the tuning moves it. The tuned car is then read back from what was written and judged by audit_vehicle's
// rules, with the spin proof when proveKmh is given.

#include "Vehicle/McpVehicleAudit.h"
#include "Vehicle/McpVehicleDriver.h"
#include "Vehicle/McpVehicleFit.h"
#include "Vehicle/McpVehicleTune.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Editor.h"
#include "Engine/Blueprint.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"
#include "Foundation/BridgeHelpers/Blueprints/McpNewBlueprint.h"
#include "Foundation/BridgeHelpers/Responses/McpFindings.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "Foundation/McpScopedEditorTransaction.h"
#include "GameFramework/Actor.h"
#include "Misc/PackageName.h"
#include "Safety/McpSafeOperationsAssetSave.h"

namespace McpVehicle
{
namespace
{
/** A tuned value at the precision its class name carries, so a class reused by name holds exactly the value asked. */
double NamePrecision(double Value)
{
    return McpFindings::Round(Value, Value >= 100.0 ? 1.0 : 0.001);
}

FString NameNumber(double Value)
{
    return FString::SanitizeFloat(NamePrecision(Value), 0).Replace(TEXT("."), TEXT("p"));
}

void SetNumber(UObject& Object, const TCHAR* Name, double Value)
{
    if (const FNumericProperty* Field = CastField<FNumericProperty>(Object.GetClass()->FindPropertyByName(Name)))
    {
        Field->SetFloatingPointPropertyValue(Field->ContainerPtrToValuePtr<void>(&Object), Value);
    }
}

/** Whether Name ends in a tuning's _C<stiffness>_F<friction> or _G<graph tag>_F<friction>. */
bool IsTunedName(const FString& Name)
{
    const int32 F = Name.Find(TEXT("_F"), ESearchCase::CaseSensitive, ESearchDir::FromEnd);
    const int32 C = Name.Find(TEXT("_C"), ESearchCase::CaseSensitive, ESearchDir::FromEnd, F);
    const int32 G = Name.Find(TEXT("_G"), ESearchCase::CaseSensitive, ESearchDir::FromEnd, F);
    const int32 At = FMath::Max(C, G);
    if (F == INDEX_NONE || At == INDEX_NONE || F <= At + 2 || F + 2 >= Name.Len() || (At == G && F != G + 10))
    {
        return false;
    }
    for (int32 I = At + 2; I < Name.Len(); ++I)
    {
        const bool bOk = FChar::IsDigit(Name[I]) || Name[I] == TEXT('p') || (At == G && I < F && FChar::IsHexDigit(Name[I]));
        if (I != F && I != F + 1 && !bOk)
        {
            return false;
        }
    }
    return true;
}

/** The child of Parent with the tuned wheel W's slip force (its cornering stiffness, or its graph) and friction on its
 *  defaults, in Folder, saved: the one already there, else a new one. A Parent that is itself a tuned wheel gives way
 *  to the class it was tuned from. Null with Why and Code (CREATE_FAILED, SAVE_FAILED). */
UClass* TunedWheel(UClass& InParent, const FString& Folder, const FWheel& W, bool& bOutMade, FString& Why, FString& Code)
{
    FString Base = InParent.GetName();
    Base.RemoveFromEnd(TEXT("_C"));
    UClass* ParentPtr = &InParent;
    if (IsTunedName(Base) && InParent.GetSuperClass())
    {
        ParentPtr = InParent.GetSuperClass();
        Base = ParentPtr->GetName();
        Base.RemoveFromEnd(TEXT("_C"));
    }
    UClass& Parent = *ParentPtr;
    const FString Name = W.Graph.IsEmpty() ? FString::Printf(TEXT("%s_C%s_F%s"), *Base, *NameNumber(W.Stiffness * 1e-4), *NameNumber(W.Friction))
                                           : FString::Printf(TEXT("%s_G%s_F%s"), *Base, *GraphTag(W.Graph), *NameNumber(W.Friction));
    const FString PackagePath = Folder / Name;
    UBlueprint* Blueprint = LoadObject<UBlueprint>(nullptr, *(PackagePath + TEXT(".") + Name), nullptr, LOAD_NoWarn | LOAD_Quiet);
    bOutMade = Blueprint == nullptr;
    Code = TEXT("CREATE_FAILED");
    if (!Blueprint)
    {
        FString PathCode;
        UPackage* Package = McpCreatePackageForNewAsset(PackagePath, Why, PathCode);
        Blueprint = Package ? McpNewBlueprint(Package, *Name, &Parent) : nullptr;
        if (Blueprint)
        {
            FAssetRegistryModule::AssetCreated(Blueprint);
        }
    }
    if (!Blueprint || !Blueprint->GeneratedClass || !Blueprint->GeneratedClass->IsChildOf(&Parent))
    {
        Why = Why.IsEmpty() ? FString::Printf(TEXT("%s is not a wheel Blueprint made from %s."), *PackagePath, *Parent.GetPathName()) : Why;
        return nullptr;
    }
    UObject* Defaults = Blueprint->GeneratedClass->GetDefaultObject();
    Defaults->Modify();
    if (W.Graph.IsEmpty())
    {
        SetNumber(*Defaults, TEXT("CorneringStiffness"), W.Stiffness * 1e-4);
    }
    else
    {
        WriteGraph(*Defaults, W.Graph);
    }
    SetNumber(*Defaults, TEXT("FrictionForceMultiplier"), W.Friction);
    Blueprint->MarkPackageDirty();
    if (!McpSafeOperations::McpSafeAssetSave(Blueprint))
    {
        Why = FString::Printf(TEXT("The tuned wheel %s could not be saved."), *PackagePath), Code = TEXT("SAVE_FAILED");
        return nullptr;
    }
    return Blueprint->GeneratedClass;
}

/** Points wheel setup Index of Movement at Class. */
void SetWheelClass(UActorComponent& Movement, int32 Index, UClass* Class)
{
    const FArrayProperty* Setups = CastField<FArrayProperty>(Movement.GetClass()->FindPropertyByName(TEXT("WheelSetups")));
    const FStructProperty* SetupType = Setups ? CastField<FStructProperty>(Setups->Inner) : nullptr;
    const FClassProperty* ClassField = SetupType ? CastField<FClassProperty>(SetupType->Struct->FindPropertyByName(TEXT("WheelClass"))) : nullptr;
    if (!ClassField)
    {
        return;
    }
    FScriptArrayHelper Wheels(Setups, Setups->ContainerPtrToValuePtr<void>(&Movement));
    if (Index < Wheels.Num())
    {
        ClassField->SetObjectPropertyValue_InContainer(Wheels.GetRawPtr(Index), Class);
    }
}

bool ReadPlaced(AActor& Actor, const TSharedPtr<FJsonObject>& Payload, FCar& Car, bool& bAsync, FString& Why, FString& Code)
{
    if (!ReadCar(Actor, PhysicsStep(GetJsonNumberField(Payload, TEXT("physicsFps"), 60.0), bAsync), 1.0, Car, Why, Code))
    {
        return false;
    }
    Car.Model.Surface = Payload->HasTypedField<EJson::Number>(TEXT("surfaceFriction")) ? GetJsonNumberField(Payload, TEXT("surfaceFriction"), 1.0) : GroundFriction(Actor, Car);
    // the springs' forces at rest as audit_vehicle measured them in Play (car.staticLoadsN), in place of statics
    const TArray<TSharedPtr<FJsonValue>>* Loads = nullptr;
    if (Payload->TryGetArrayField(TEXT("staticLoadsN"), Loads) && Loads->Num() != Car.Model.Wheels.Num())
    {
        Why = FString::Printf(TEXT("staticLoadsN lists %d loads, and %s has %d wheels: one load per wheel, in wheel order."), Loads->Num(), *Actor.GetActorLabel(), Car.Model.Wheels.Num());
        Code = TEXT("INVALID_ARGUMENT");
        return false;
    }
    if (Loads)
    {
        for (int32 I = 0; I < Loads->Num(); ++I)
        {
            Car.Model.Wheels[I].Static = FMath::Max(0.0, (*Loads)[I]->AsNumber()) * 100.0;
        }
        Car.bMeasuredLoads = true;
    }
    return true;
}
} // namespace

bool HandleCompileVehicle(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    const FString Name = GetJsonStringField(Payload, TEXT("actorName"));
    if (!World || McpHandlerUtils::IsPlaySessionRunning() || Name.IsEmpty() || !Payload->HasTypedField<EJson::Number>(TEXT("understeerDegPerG")))
    {
        Bridge.SendAutomationError(Socket, RequestId, !World ? TEXT("No editor world.") : McpHandlerUtils::IsPlaySessionRunning() ? TEXT("compile_vehicle writes wheel Blueprints: stop Play first.") : TEXT("actorName and understeerDegPerG are needed."),
                                   !World ? TEXT("EDITOR_NOT_READY") : McpHandlerUtils::IsPlaySessionRunning() ? TEXT("PIE_ACTIVE") : TEXT("INVALID_ARGUMENT"));
        return true;
    }
    AActor* Actor = FindActorByNameInWorldForMcp(World, Name, true);
    FCar Car;
    bool bAsync = false;
    FString Why, Code;
    if (!Actor || !ReadPlaced(*Actor, Payload, Car, bAsync, Why, Code))
    {
        Bridge.SendAutomationError(Socket, RequestId, Actor ? Why : FString::Printf(TEXT("No actor %s in the level."), *Name), Actor ? Code : TEXT("ACTOR_NOT_FOUND"));
        return true;
    }
    FTuneTargets Targets;
    Targets.Speed = FMath::Max(1.0, GetJsonNumberField(Payload, TEXT("speedKmh"), 80.0)) * 100000.0 / 3600.0;
    Targets.UndersteerDegPerG = GetJsonNumberField(Payload, TEXT("understeerDegPerG"), 1.0);
    Targets.LimitG = FMath::Max(0.0, GetJsonNumberField(Payload, TEXT("limitG"), 0.0));
    Targets.RearMargin = FMath::Clamp(GetJsonNumberField(Payload, TEXT("rearMarginPct"), 10.0), 0.0, 100.0) / 100.0;
    TSharedPtr<FJsonObject> Tyres;
    if (!ApplyTyres(Payload, Car, Tyres, Why))
    {
        Bridge.SendAutomationError(Socket, RequestId, Why, TEXT("INVALID_ARGUMENT"));
        return true;
    }
    const FTuning Tuning = TuneCar(Car, Targets);
    if (!Tuning.bOk)
    {
        Bridge.SendAutomationError(Socket, RequestId, Tuning.Why, TEXT("NO_TUNING"));
        return true;
    }
    const FCar Result = Tuned(Car, Tuning);
    // the tuned wheel classes are made and saved before the vehicle's undo step opens, so a refusal part way leaves
    // the car as it was and the undo step holds only the car's own change
    TArray<UClass*> Classes;
    TArray<TSharedPtr<FJsonValue>> Wheels;
    for (int32 I = 0; I < Car.Model.Wheels.Num(); ++I)
    {
        FWheel W = Result.Model.Wheels[I];
        UClass* Parent = LoadObject<UClass>(nullptr, *Car.WheelClasses[I]);
        W.Stiffness = NamePrecision(W.Stiffness * 1e-4) * 1e4, W.Friction = NamePrecision(W.Friction);
        const FString Folder = Payload->HasTypedField<EJson::String>(TEXT("wheelClassPath")) ? Payload->GetStringField(TEXT("wheelClassPath"))
                                                                                             : FPackageName::GetLongPackagePath(Parent ? Parent->GetOutermost()->GetName() : TEXT("/Game/Vehicles/Wheels"));
        bool bMade = false;
        UClass* Class = Parent ? TunedWheel(*Parent, Folder, W, bMade, Why, Code) : nullptr;
        if (!Class)
        {
            const FString Refusal = Parent ? Why : FString::Printf(TEXT("Wheel %d's class %s did not load."), I, *Car.WheelClasses[I]);
            Bridge.SendAutomationError(Socket, RequestId, Refusal + TEXT(" The car was left as it was."), Parent ? Code : FString(TEXT("CREATE_FAILED")));
            return true;
        }
        Classes.Add(Class);
        const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("bone"), W.Bone.ToString());
        Row->SetStringField(TEXT("wheelClass"), Class->GetPathName());
        Row->SetBoolField(TEXT("wheelClassCreated"), bMade);
        Row->SetNumberField(TEXT("corneringStiffness"), W.Stiffness * 1e-4);
        Row->SetNumberField(TEXT("frictionForceMultiplier"), W.Friction);
        Row->SetBoolField(TEXT("lateralSlipGraph"), !W.Graph.IsEmpty());
        Wheels.Add(MakeShared<FJsonValueObject>(Row));
    }
    const FMcpScopedEditorTransaction Transaction(FText::FromString(TEXT("Compile Vehicle")), EMcpMutationDurability::EditorStateOnly, TArray<UObject*>());
    Car.Movement->Modify();
    for (int32 I = 0; I < Classes.Num(); ++I)
    {
        SetWheelClass(*Car.Movement, I, Classes[I]);
    }
    Car.Movement->PostEditChange();
    // judged on what was written: the car read back from its new wheel classes
    FCar Written;
    if (!ReadPlaced(*Actor, Payload, Written, bAsync, Why, Code))
    {
        Bridge.SendAutomationError(Socket, RequestId, Why, Code);
        return true;
    }
    FAuditOptions Options;
    Options.bAsyncPhysics = bAsync;
    Options.SpeedsKmh = {Targets.Speed * 0.036};
    Options.ProveKmh = FMath::Max(0.0, GetJsonNumberField(Payload, TEXT("proveKmh"), 0.0));
    Options.ProofSeconds = FMath::Clamp(GetJsonNumberField(Payload, TEXT("proofSeconds"), 300.0), 1.0, 3600.0);
    Options.SteerMax = FMath::Clamp(GetJsonNumberField(Payload, TEXT("steerMax"), 1.0), 0.01, 1.0);
    Options.SideSlipMaxDeg = FMath::Clamp(GetJsonNumberField(Payload, TEXT("sideSlipMaxDeg"), Options.SideSlipMaxDeg), 0.5, 60.0);
    const TSharedPtr<FJsonObject> Report = MakeShared<FJsonObject>();
    const TSharedPtr<FJsonObject> Proof = AuditCar(Written, Options);
    const TSharedPtr<FJsonObject> TuningRow = MakeShared<FJsonObject>();
    TuningRow->SetNumberField(TEXT("frontStiffnessScale"), McpFindings::Round(Tuning.FrontStiffness, 1e-4));
    TuningRow->SetNumberField(TEXT("rearStiffnessScale"), McpFindings::Round(Tuning.RearStiffness, 1e-4));
    TuningRow->SetNumberField(TEXT("frontFrictionScale"), McpFindings::Round(Tuning.FrontFriction, 1e-4));
    TuningRow->SetNumberField(TEXT("rearFrictionScale"), McpFindings::Round(Tuning.RearFriction, 1e-4));
    TuningRow->SetNumberField(TEXT("frontLimitG"), McpFindings::Round(Tuning.FrontLimitG, 1e-3));
    TuningRow->SetNumberField(TEXT("rearLimitG"), McpFindings::Round(Tuning.RearLimitG, 1e-3));
    TuningRow->SetNumberField(TEXT("iterations"), Tuning.Iterations);
    Report->SetObjectField(TEXT("tuning"), TuningRow);
    if (Tyres.IsValid())
    {
        Report->SetObjectField(TEXT("tyres"), Tyres);
    }
    Report->SetArrayField(TEXT("wheels"), Wheels);
    Report->SetObjectField(TEXT("proof"), Proof);
    Report->SetStringField(TEXT("verdict"), GetJsonStringField(Proof, TEXT("verdict")));
    Report->SetStringField(TEXT("actor"), Actor->GetActorLabel());
    if (!KeepDriveTest(Bridge, RequestId, Socket, Payload, *Actor, Written, Targets.Speed, *Report, Why, Code))
    {
        Bridge.SendAutomationResponse(Socket, RequestId, false, FString::Printf(TEXT("The car was tuned, but its driven Play test was not kept: %s"), *Why), Report, Code);
        return true;
    }
    Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Vehicle compiled: %s tuned to %g deg/g at %.0f km/h; proof %s."), *Actor->GetActorLabel(),
                                                                          Targets.UndersteerDegPerG, Targets.Speed * 0.036, *GetJsonStringField(Proof, TEXT("verdict"))), Report);
    return true;
}
} // namespace McpVehicle
