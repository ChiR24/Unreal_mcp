// Copyright (c) 2025 EngineWire Contributors
//
// compile_vehicle's tuned wheel classes (McpVehicleTune.h). Chaos keeps a wheel's cornering stiffness and friction on
// its wheel class, which other vehicles may share, so each tuned wheel gets a child Blueprint of its own class
// (BPW_..._C<stiffness>_F<friction>, or _G<graph tag>_F<friction> for a wheel with a LateralSlipGraph, every other
// setting inherited), made once and reused as it is: one there is never written again, since other cars may run it,
// only saved when the disk does not hold it as it is (an earlier compile could not save it).
// Where each one goes is settled for every wheel before the first is made, so a folder the caller may not write, a name
// the engine takes as no package name, or a Blueprint there that is not that wheel refuses the compile with nothing
// written. Nothing is looked up at a path before its name is checked, and an absent path is looked up without loading:
// LoadObject makes a package for a path that holds none, and CreatePackage stops the editor on a name holding "//".

#include "Vehicle/McpVehicleFit.h"
#include "Vehicle/McpVehicleRead.h"
#include "Vehicle/McpVehicleTune.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Components/ActorComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/Blueprint.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"
#include "Foundation/BridgeHelpers/Blueprints/McpNewBlueprint.h"
#include "Foundation/BridgeHelpers/Responses/McpFindings.h"
#include "Misc/PackageName.h"
#include "Safety/McpSafeOperationsAssetSave.h"
#include "UObject/Package.h"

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

/** Whether a numeric default of a wheel class holds Value as SetNumber writes it (a float field holds its float). */
bool HoldsWheelNumber(const UObject& Defaults, const TCHAR* Name, double Value)
{
    const FNumericProperty* Field = CastField<FNumericProperty>(Defaults.GetClass()->FindPropertyByName(Name));
    if (!Field)
    {
        return true; // SetNumber writes nothing there either
    }
    const double Held = Field->GetFloatingPointPropertyValue(Field->ContainerPtrToValuePtr<void>(&Defaults));
    return Field->IsA<FFloatProperty>() ? static_cast<float>(Held) == static_cast<float>(Value) : Held == Value;
}

/** Whether a wheel class's defaults hold W's slip force (cornering stiffness, or graph) and friction as TunedWheel
 *  writes them. */
bool HoldsTunedWheel(const UObject& Defaults, const FWheel& W)
{
    const bool bSlip = W.Graph.IsEmpty() ? HoldsWheelNumber(Defaults, TEXT("CorneringStiffness"), W.Stiffness * 1e-4) : HoldsGraph(Defaults, W.Graph);
    return bSlip && HoldsWheelNumber(Defaults, TEXT("FrictionForceMultiplier"), W.Friction);
}

/** The Blueprint at Place when one is there: in memory, else through the asset registry and loaded only then. */
UBlueprint* ExistingTunedWheel(const FTunedWheelPlace& Place)
{
    if (UBlueprint* InMemory = FindObject<UBlueprint>(nullptr, *(Place.PackagePath + TEXT(".") + Place.Name)))
    {
        return InMemory;
    }
    TArray<FAssetData> Assets;
    FAssetRegistryModule::GetRegistry().GetAssetsByPackageName(FName(*Place.PackagePath), Assets);
    for (const FAssetData& Each : Assets)
    {
        if (Each.AssetName.ToString().Equals(Place.Name, ESearchCase::IgnoreCase))
        {
            return Cast<UBlueprint>(Each.GetAsset());
        }
    }
    return nullptr;
}

/** Whether Found is the wheel Place names, made from its parent, holding W's slip force and friction as TunedWheel
 *  writes them; false with Why and Code ASSET_ALREADY_EXISTS otherwise. */
bool IsTunedWheel(const UBlueprint* Found, const FTunedWheelPlace& Place, const FWheel& W, FString& Why, FString& Code)
{
    const bool bWheel = Found && Found->GeneratedClass && Found->GeneratedClass->IsChildOf(Place.Parent);
    if (bWheel && HoldsTunedWheel(*Found->GeneratedClass->GetDefaultObject(), W))
    {
        return true;
    }
    Why = bWheel ? FString::Printf(TEXT("%s holds a wheel made from %s whose slip force or friction is not what its name says (it was changed after it was made), and other cars may run it; name another folder (wheelClassPath)."),
                                   *Place.PackagePath, *Place.Parent->GetPathName())
                 : FString::Printf(TEXT("%s holds an asset that is not a wheel made from %s; name another folder (wheelClassPath)."), *Place.PackagePath, *Place.Parent->GetPathName());
    Code = TEXT("ASSET_ALREADY_EXISTS");
    return false;
}
} // namespace

FCar TunedFrom(const FCar& Car)
{
    FCar Out = Car;
    for (int32 I = 0; I < Out.Model.Wheels.Num(); ++I)
    {
        const UClass* Class = FindObject<UClass>(nullptr, *Car.WheelClasses[I]); // in memory: the car was just read on it
        FString Name = Class ? Class->GetName() : FString();
        Name.RemoveFromEnd(TEXT("_C"));
        if (Class && Class->GetSuperClass() && IsTunedName(Name))
        {
            ReadSlip(*Class->GetSuperClass()->GetDefaultObject(), Out.Model.Wheels[I]);
        }
    }
    return Out;
}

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

bool CanHoldTunedWheel(const FTunedWheelPlace& Place, const FWheel& W, FString& Why, FString& Code)
{
    // the name first, looked at only inside the caller's paths: engine content, another team's folder and a name the
    // engine takes as no package name refuse before anything there is looked up
    if (McpCheckNewAssetPath(Place.PackagePath, Why, Code))
    {
        return true; // room for a new one
    }
    if (Code != TEXT("ASSET_ALREADY_EXISTS"))
    {
        return false;
    }
    if (!IsTunedWheel(ExistingTunedWheel(Place), Place, W, Why, Code))
    {
        return false;
    }
    Why.Reset(), Code.Reset(); // made by an earlier compile: reused as it is
    return true;
}

UClass* TunedWheel(const FTunedWheelPlace& Place, const FWheel& W, bool& bOutMade, bool& bOutSaved, FString& Why, FString& Code)
{
    Why.Reset(), Code.Reset();
    UClass& Parent = *Place.Parent;
    bOutMade = false, bOutSaved = false;
    if (UBlueprint* Found = ExistingTunedWheel(Place))
    {
        // reused as it is (CanHoldTunedWheel judged it), or one made by an earlier wheel of this compile
        if (!IsTunedWheel(Found, Place, W, Why, Code))
        {
            return nullptr;
        }
        // one the disk does not hold as it is here (an earlier compile's save failed, or it changed since) is saved, so
        // the car never runs a wheel class that would load otherwise, or not at all
        const UPackage* Package = Found->GetOutermost();
        if (Package->IsDirty() || !McpSafeOperations::McpPackageHasBackingFile(Package->GetName()))
        {
            if (!McpSafeOperations::McpSafeAssetSave(Found))
            {
                Why = FString::Printf(TEXT("The tuned wheel %s, made before and never saved as it is, could not be saved."), *Place.PackagePath), Code = TEXT("SAVE_FAILED");
                return nullptr;
            }
            bOutSaved = true;
        }
        return Found->GeneratedClass;
    }
    UPackage* Package = McpCreatePackageForNewAsset(Place.PackagePath, Why, Code);
    UBlueprint* Blueprint = Package ? McpNewBlueprint(Package, *Place.Name, &Parent) : nullptr;
    if (!Blueprint || !Blueprint->GeneratedClass || !Blueprint->GeneratedClass->IsChildOf(&Parent))
    {
        // the package's own refusal (a path code, PACKAGE_ERROR) as it gave it, else the Blueprint could not be made
        Why = Why.IsEmpty() ? FString::Printf(TEXT("A wheel Blueprint made from %s could not be made at %s."), *Parent.GetPathName(), *Place.PackagePath) : Why;
        Code = Code.IsEmpty() ? TEXT("CREATE_FAILED") : Code;
        return nullptr;
    }
    FAssetRegistryModule::AssetCreated(Blueprint);
    bOutMade = true;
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
    bOutSaved = true;
    return Blueprint->GeneratedClass;
}

bool PlanTunedWheels(const TSharedPtr<FJsonObject>& Payload, const FCar& Car, FCar& Planned, TArray<FTunedWheelPlace>& Places, FString& Why, FString& Code)
{
    for (int32 I = 0; I < Car.Model.Wheels.Num(); ++I)
    {
        FWheel& W = Planned.Model.Wheels[I];
        W.Stiffness = NamePrecision(W.Stiffness * 1e-4) * 1e4, W.Friction = NamePrecision(W.Friction); // what the class's name holds
        UClass* Parent = FindObject<UClass>(nullptr, *Car.WheelClasses[I]); // in memory: the car was just read on it
        if (!Parent)
        {
            Why = FString::Printf(TEXT("Wheel %d's class %s is not loaded."), I, *Car.WheelClasses[I]), Code = TEXT("CREATE_FAILED");
            return false;
        }
        const FString Folder = Payload->HasTypedField<EJson::String>(TEXT("wheelClassPath")) ? Payload->GetStringField(TEXT("wheelClassPath"))
                                                                                             : FPackageName::GetLongPackagePath(Parent->GetOutermost()->GetName());
        Places.Add(PlaceTunedWheel(*Parent, Folder, W));
        if (!CanHoldTunedWheel(Places.Last(), W, Why, Code))
        {
            return false;
        }
    }
    return true;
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
