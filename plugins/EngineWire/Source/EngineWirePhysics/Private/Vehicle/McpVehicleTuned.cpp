// Copyright (c) 2025 EngineWire Contributors
//
// What a car's tuned wheels were tuned from (McpVehicleTune.h). A tuned wheel class holds its result: a graph already
// moved by the tuning, and a friction rounded to what the class's name carries. Tuned again from those, a car would
// drift with every compile, so each tuned wheel Blueprint keeps two things the result cannot give back, as JSON in its
// package metadata: the grip limit its axle was tuned to, and the Magic Formula its graph was made from. The next
// compile starts from the wheel class the tuned one came from with that formula on it, and keeps the grip the car has
// unless it is asked for another: a target tuned to before is met by the very wheels made for it then. A tuned wheel
// made before the record was kept has neither: its graph is then the only tyre there is when its parent class has none,
// and is tuned as any graph read off a wheel.

#include "Vehicle/McpVehicleFit.h"
#include "Vehicle/McpVehicleTune.h"

#include "Dom/JsonObject.h"
#include "EditorAssetLibrary.h"
#include "Engine/Blueprint.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace McpVehicle
{
namespace
{
const FName TunedRecordTag(TEXT("EngineWire.Vehicle.TunedFrom"));

/** Wheel I's class when it is a tuned one; null otherwise. */
const UClass* TunedClassOf(const FCar& Car, int32 I)
{
    const UClass* Class = FindObject<UClass>(nullptr, *Car.WheelClasses[I]); // in memory: the car was just read on it
    FString Name = Class ? Class->GetName() : FString();
    Name.RemoveFromEnd(TEXT("_C"));
    return Class && Class->GetSuperClass() && IsTunedName(Name) ? Class : nullptr;
}

/** What KeepTunedRecord kept on a tuned wheel class's Blueprint; false when it holds none that reads. */
bool ReadTunedRecord(const UClass& Class, FTunedRecord& Out)
{
    Out = FTunedRecord();
    UBlueprint* Wheel = UBlueprint::GetBlueprintFromClass(&Class);
    const FString Text = Wheel ? UEditorAssetLibrary::GetMetadataTag(Wheel, TunedRecordTag) : FString();
    TSharedPtr<FJsonObject> Kept;
    if (Text.IsEmpty() || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Kept) || !Kept.IsValid()
        || !Kept->TryGetNumberField(TEXT("limitG"), Out.LimitG))
    {
        return false;
    }
    Out.bTyre = Kept->TryGetNumberField(TEXT("B"), Out.Tyre.B) && Kept->TryGetNumberField(TEXT("C"), Out.Tyre.C) && Kept->TryGetNumberField(TEXT("D"), Out.Tyre.D)
                && Kept->TryGetNumberField(TEXT("E"), Out.Tyre.E) && Kept->TryGetNumberField(TEXT("graphMaxDeg"), Out.TyreMaxDeg);
    return true;
}
} // namespace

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

void KeepTunedRecord(UBlueprint& Wheel, const FTunedRecord& Record)
{
    const TSharedRef<FJsonObject> Kept = MakeShared<FJsonObject>();
    Kept->SetNumberField(TEXT("limitG"), Record.LimitG);
    if (Record.bTyre)
    {
        Kept->SetNumberField(TEXT("B"), Record.Tyre.B);
        Kept->SetNumberField(TEXT("C"), Record.Tyre.C);
        Kept->SetNumberField(TEXT("D"), Record.Tyre.D);
        Kept->SetNumberField(TEXT("E"), Record.Tyre.E);
        Kept->SetNumberField(TEXT("graphMaxDeg"), Record.TyreMaxDeg);
    }
    FString Text;
    FJsonSerializer::Serialize(Kept, TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Text));
    UEditorAssetLibrary::SetMetadataTag(&Wheel, TunedRecordTag, Text);
}

FCar TunedFrom(const FCar& Car)
{
    FCar Out = Car;
    for (int32 I = 0; I < Out.Model.Wheels.Num(); ++I)
    {
        const UClass* Class = TunedClassOf(Car, I);
        if (!Class)
        {
            continue;
        }
        FWheel& W = Out.Model.Wheels[I];
        ReadSlip(*Class->GetSuperClass()->GetDefaultObject(), W);
        FTunedRecord Record;
        if (ReadTunedRecord(*Class, Record) && Record.bTyre)
        {
            PutTyre(W, Record.Tyre, Record.TyreMaxDeg);
        }
        else if (W.Graph.IsEmpty() && !Car.Model.Wheels[I].Graph.IsEmpty())
        {
            W = Car.Model.Wheels[I]; // a tyre whose formula was not kept: its graph is all there is of it
        }
    }
    return Out;
}

void KeepLimits(const FCar& Had, const FCar& Car, const TSharedPtr<FJsonObject>& Tyres, FTuneTargets& Targets)
{
    double Held[2] = {0.0, 0.0}, Given[2] = {0.0, 0.0};
    AxleLimits(ModelAt(Had, Targets.Speed), Held[0], Held[1]);
    AxleLimits(ModelAt(Car, Targets.Speed), Given[0], Given[1]);
    for (int32 I = 0; I < Had.Model.Wheels.Num(); ++I)
    {
        const FWheel& W = Had.Model.Wheels[I];
        const UClass* Class = TunedClassOf(Had, I);
        FTunedRecord Record;
        // the name rounds the friction to 0.001; on another car, or changed since, the class holds another limit
        if (Class && ReadTunedRecord(*Class, Record) && FMath::Abs(Held[W.Axle] - Record.LimitG) * W.Friction <= 0.0006 * Record.LimitG)
        {
            Held[W.Axle] = Record.LimitG;
        }
    }
    Targets.FrontG = Tyres.IsValid() && Tyres->HasField(TEXT("front")) ? Given[0] : Held[0];
    Targets.RearG = Tyres.IsValid() && Tyres->HasField(TEXT("rear")) ? Given[1] : Held[1];
}
} // namespace McpVehicle
