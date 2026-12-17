// Copyright (c) 2025 EngineWire Contributors
//
// compile_vehicle's tuned wheel classes (McpVehicleTune.h). Chaos keeps a wheel's cornering stiffness and friction on
// its wheel class, which other vehicles may share, so each tuned wheel gets a child Blueprint of its own class
// (BPW_..._C<stiffness>_F<friction>, or _G<graph tag>_F<friction> for a wheel with a LateralSlipGraph, every other
// setting inherited), made once and reused. Where each one goes is settled for every wheel before the first is made,
// so a folder the caller may not write refuses the compile with nothing written.

#include "Vehicle/McpVehicleFit.h"
#include "Vehicle/McpVehicleTune.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Components/ActorComponent.h"
#include "Engine/Blueprint.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"
#include "Foundation/BridgeHelpers/Blueprints/McpNewBlueprint.h"
#include "Foundation/BridgeHelpers/Responses/McpFindings.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Misc/PackageName.h"
#include "Safety/McpSafeOperationsAssetSave.h"

namespace McpVehicle
{
namespace
{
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
} // namespace

double NamePrecision(double Value)
{
    return McpFindings::Round(Value, Value >= 100.0 ? 1.0 : 0.001);
}

FTunedWheelPlace PlaceTunedWheel(UClass& InParent, const FString& Folder, const FWheel& W)
{
    FTunedWheelPlace Out;
    FString Base = InParent.GetName();
    Base.RemoveFromEnd(TEXT("_C"));
    Out.Parent = &InParent;
    if (IsTunedName(Base) && InParent.GetSuperClass())
    {
        // a tuned wheel gives way to the class it was tuned from
        Out.Parent = InParent.GetSuperClass();
        Base = Out.Parent->GetName();
        Base.RemoveFromEnd(TEXT("_C"));
    }
    Out.Name = W.Graph.IsEmpty() ? FString::Printf(TEXT("%s_C%s_F%s"), *Base, *NameNumber(W.Stiffness * 1e-4), *NameNumber(W.Friction))
                                 : FString::Printf(TEXT("%s_G%s_F%s"), *Base, *GraphTag(W.Graph), *NameNumber(W.Friction));
    Out.PackagePath = Folder / Out.Name;
    return Out;
}

bool CanHoldTunedWheel(const FTunedWheelPlace& Place, FString& Why, FString& Code)
{
    if (!McpCapabilityPrincipal::ActiveRequestPermitsPath(Place.PackagePath))
    {
        // looked at only inside the caller's paths: a wheel there is neither reused nor rewritten
        Why = FString::Printf(TEXT("%s is outside the caller's allowed paths; name a folder inside them (wheelClassPath)."), *Place.PackagePath);
        Code = TEXT("PATH_NOT_PERMITTED");
        return false;
    }
    if (const UBlueprint* Found = LoadObject<UBlueprint>(nullptr, *(Place.PackagePath + TEXT(".") + Place.Name), nullptr, LOAD_NoWarn | LOAD_Quiet))
    {
        if (Found->GeneratedClass && Found->GeneratedClass->IsChildOf(Place.Parent))
        {
            return true; // made by an earlier compile: reused
        }
        Why = FString::Printf(TEXT("%s holds a Blueprint that is not a wheel made from %s."), *Place.PackagePath, *Place.Parent->GetPathName());
        Code = TEXT("ASSET_ALREADY_EXISTS");
        return false;
    }
    return McpCheckNewAssetPath(Place.PackagePath, Why, Code);
}

UClass* TunedWheel(const FTunedWheelPlace& Place, const FWheel& W, bool& bOutMade, FString& Why, FString& Code)
{
    Why.Reset(), Code.Reset();
    UClass& Parent = *Place.Parent;
    UBlueprint* Blueprint = LoadObject<UBlueprint>(nullptr, *(Place.PackagePath + TEXT(".") + Place.Name), nullptr, LOAD_NoWarn | LOAD_Quiet);
    bOutMade = Blueprint == nullptr;
    if (!Blueprint)
    {
        UPackage* Package = McpCreatePackageForNewAsset(Place.PackagePath, Why, Code);
        Blueprint = Package ? McpNewBlueprint(Package, *Place.Name, &Parent) : nullptr;
        if (Blueprint)
        {
            FAssetRegistryModule::AssetCreated(Blueprint);
        }
    }
    if (!Blueprint || !Blueprint->GeneratedClass || !Blueprint->GeneratedClass->IsChildOf(&Parent))
    {
        // the package's own refusal (a path code, PACKAGE_ERROR) as it gave it, else the Blueprint is not one
        Why = Why.IsEmpty() ? FString::Printf(TEXT("%s is not a wheel Blueprint made from %s."), *Place.PackagePath, *Parent.GetPathName()) : Why;
        Code = Code.IsEmpty() ? TEXT("CREATE_FAILED") : Code;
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
        Why = FString::Printf(TEXT("The tuned wheel %s could not be saved."), *Place.PackagePath), Code = TEXT("SAVE_FAILED");
        return nullptr;
    }
    return Blueprint->GeneratedClass;
}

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
} // namespace McpVehicle
