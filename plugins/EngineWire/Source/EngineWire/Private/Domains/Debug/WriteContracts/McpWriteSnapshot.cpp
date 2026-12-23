// Copyright (c) 2025 EngineWire Contributors
//
// system_control snapshot_objects (McpWriteContractsHandlers.h).

#include "Domains/Debug/WriteContracts/McpWriteContractsHandlers.h"

#include "Algo/AllOf.h"
#include "Domains/Debug/WriteContracts/McpWriteContracts.h"
#include "Domains/Debug/WriteContracts/McpWriteContractsTypes.h"
#include "EngineWireSubsystem.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsResponses.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace McpWriteContracts
{
namespace
{
constexpr int32 MaxSnapshotObjects = 64;
constexpr int32 MaxDifferences = 100;

bool IsSnapshotName(const FString& Name)
{
    return !Name.IsEmpty() && Name.Len() <= 64 && Algo::AllOf(Name, [](TCHAR C) { return FChar::IsAlnum(C) || C == TEXT('-') || C == TEXT('_'); });
}

// A reference into the session's transient package names a different object after every start: no difference.
bool SessionOnly(const TSharedPtr<FJsonValue>& Value)
{
    FString Text;
    return Value.IsValid() && Value->TryGetString(Text) && Text.StartsWith(TEXT("/Engine/Transient"));
}

void Compare(const TSharedPtr<FJsonObject>& Then, const TSharedRef<FJsonObject>& Now, TArray<TSharedPtr<FJsonValue>>& Out, int32& OutCount)
{
    for (const auto& Object : Then->Values)
    {
        const TSharedPtr<FJsonObject>* NowObject = nullptr;
        const TSharedPtr<FJsonObject> ThenVars = Object.Value->AsObject()->GetObjectField(TEXT("vars"));
        TSharedPtr<FJsonObject> NowVars;
        if (Now->TryGetObjectField(Object.Key, NowObject) && NowObject) NowVars = (*NowObject)->GetObjectField(TEXT("vars"));
        for (const auto& Var : ThenVars->Values)
        {
            const TSharedPtr<FJsonValue> After = NowVars.IsValid() ? NowVars->TryGetField(Var.Key) : nullptr;
            if ((After.IsValid() && SameValue(Var.Value, After)) || (SessionOnly(Var.Value) && SessionOnly(After)))
            {
                continue;
            }
            ++OutCount;
            if (Out.Num() < MaxDifferences)
            {
                TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
                Row->SetStringField(TEXT("object"), Object.Key);
                Row->SetStringField(TEXT("variable"), Var.Key);
                Row->SetField(TEXT("before"), Var.Value);
                Row->SetField(TEXT("after"), After.IsValid() ? After : MakeShared<FJsonValueString>(NowVars.IsValid() ? TEXT("<missing>") : TEXT("<object not found>")));
                Out.Add(MakeShared<FJsonValueObject>(Row));
            }
        }
    }
}
} // namespace

bool HandleSnapshot(UEngineWireSubsystem& Subsystem, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    const TArray<FString> Names = PayloadStrings(Payload, TEXT("objects"));
    FString Name, CompareWith;
    if (Payload.IsValid()) Payload->TryGetStringField(TEXT("name"), Name);
    if (Payload.IsValid()) Payload->TryGetStringField(TEXT("compareWith"), CompareWith);
    if (Names.Num() == 0 || Names.Num() > MaxSnapshotObjects || !IsSnapshotName(Name) || (!CompareWith.IsEmpty() && !IsSnapshotName(CompareWith)))
    {
        Subsystem.SendAutomationError(Socket, RequestId, TEXT("snapshot_objects needs objects (1 to 64 asset paths or actor names) and a name (letters, digits, - and _; compareWith the same)."), TEXT("INVALID_ARGUMENT"));
        return true;
    }
    if (CompareWith == Name)
    {
        Subsystem.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("compareWith names the snapshot being taken (%s); name an earlier snapshot."), *Name), TEXT("INVALID_ARGUMENT"));
        return true;
    }
    const FString Dir = ContractsDir() / TEXT("Snapshots");
    // The earlier snapshot is read and checked before anything is written, so a refused compare leaves the
    // snapshot files as they were.
    TSharedPtr<FJsonObject> Then;
    if (!CompareWith.IsEmpty())
    {
        FString ThenText;
        if (!FFileHelper::LoadFileToString(ThenText, *(Dir / CompareWith + TEXT(".json"))) ||
            !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(ThenText), Then) || !Then.IsValid() || !Then->HasTypedField<EJson::Object>(TEXT("objects")))
        {
            Subsystem.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("No snapshot named %s to compare with."), *CompareWith), TEXT("NOT_FOUND"));
            return true;
        }
        // The earlier snapshot may be another caller's: its values are read only where this caller's paths reach.
        for (const auto& Row : Then->GetObjectField(TEXT("objects"))->Values)
        {
            const TSharedPtr<FJsonObject> Stored = Row.Value.IsValid() ? Row.Value->AsObject() : nullptr;
            FString Path;
            if (!Stored.IsValid() || !Stored->TryGetStringField(TEXT("path"), Path) ||
                !McpCapabilityPrincipal::ActiveRequestPermitsPath(FPackageName::ObjectPathToPackageName(Path)))
            {
                Subsystem.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("Snapshot %s holds objects outside the paths this caller may read."), *CompareWith), TEXT("PATH_NOT_PERMITTED"));
                return true;
            }
        }
    }
    TSharedRef<FJsonObject> Objects = MakeShared<FJsonObject>();
    TArray<TSharedPtr<FJsonValue>> NotFound;
    int32 Values = 0;
    for (const FString& ObjectName : Names)
    {
        UObject* Object = ResolveName(ObjectName, {}); // binds only what the caller's paths reach
        if (!Object && ObjectName.StartsWith(TEXT("/")) && McpCapabilityPrincipal::ActiveRequestPermitsPath(FPackageName::ObjectPathToPackageName(ObjectName)))
        {
            Object = LoadObject<UObject>(nullptr, *ObjectName, nullptr, LOAD_NoWarn | LOAD_Quiet); // after a restart nothing is loaded yet
        }
        if (!Object || !McpCapabilityPrincipal::ActiveRequestPermitsObject(Object))
        {
            NotFound.Add(MakeShared<FJsonValueString>(ObjectName));
            continue;
        }
        FFlat Flat;
        FlattenObject(Object, Flat, 4000, true);
        Values += Flat.Num();
        TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("path"), Object->GetPathName());
        Row->SetObjectField(TEXT("vars"), FlatToObject(Flat));
        Objects->SetObjectField(ObjectName, Row);
    }
    TSharedRef<FJsonObject> Snapshot = MakeShared<FJsonObject>();
    Snapshot->SetStringField(TEXT("name"), Name);
    Snapshot->SetObjectField(TEXT("objects"), Objects);
    FString Text;
    FJsonSerializer::Serialize(Snapshot, TJsonWriterFactory<>::Create(&Text));
    if (!FFileHelper::SaveStringToFile(Text, *(Dir / Name + TEXT(".json")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
    {
        Subsystem.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("Could not write %s."), *(Dir / Name + TEXT(".json"))), TEXT("WRITE_FAILED"));
        return true;
    }
    TSharedPtr<FJsonObject> Data = McpHandlerUtils::CreateResultObject();
    Data->SetNumberField(TEXT("objects"), Objects->Values.Num());
    Data->SetNumberField(TEXT("values"), Values);
    Data->SetArrayField(TEXT("notFound"), NotFound);
    Data->SetStringField(TEXT("path"), Dir / Name + TEXT(".json"));
    FString Message = FString::Printf(TEXT("Snapshot %s: %d object(s), %d saved value(s)."), *Name, Objects->Values.Num(), Values);
    if (Then.IsValid())
    {
        TArray<TSharedPtr<FJsonValue>> Differences;
        int32 Count = 0;
        Compare(Then->GetObjectField(TEXT("objects")), Objects, Differences, Count);
        Data->SetArrayField(TEXT("differences"), Differences);
        Data->SetNumberField(TEXT("differenceCount"), Count);
        Data->SetBoolField(TEXT("unchanged"), Count == 0);
        Message += Count == 0 ? FString::Printf(TEXT(" Same as %s."), *CompareWith)
                              : FString::Printf(TEXT(" %d value(s) differ from %s."), Count, *CompareWith);
    }
    Subsystem.SendAutomationResponse(Socket, RequestId, true, Message, Data);
    return true;
}
} // namespace McpWriteContracts
