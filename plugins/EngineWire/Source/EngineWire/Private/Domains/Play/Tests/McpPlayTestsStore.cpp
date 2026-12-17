// Copyright (c) 2025 EngineWire Contributors
//
// Play tests (McpPlayTests.h): the tests kept as JSON under Tests/EngineWire/PlayTests, and specs and results as JSON.

#include "Domains/Play/Tests/McpPlayTests.h"

#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/BridgeHelpers/Security/McpProjectFileWrite.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Policies/PrettyJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace McpPlayTests
{
namespace
{
TArray<TSharedPtr<FJsonValue>> DroppedToJson(const TArray<FDropped>& Dropped)
{
    TArray<TSharedPtr<FJsonValue>> Out;
    for (const FDropped& Each : Dropped)
    {
        TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("assertion"), Each.Assertion);
        Row->SetStringField(TEXT("why"), Each.Why);
        Out.Add(MakeShared<FJsonValueObject>(Row));
    }
    return Out;
}
} // namespace

FString Folder()
{
    return FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("Tests/EngineWire/PlayTests"));
}

TSharedPtr<FJsonObject> SpecToJson(const FSpec& Spec)
{
    TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    Out->SetStringField(TEXT("id"), Spec.Id);
    Out->SetStringField(TEXT("level"), Spec.Level);
    Out->SetArrayField(TEXT("expect"), McpHandlerUtils::ToJsonStringArray(Spec.Expect));
    Out->SetArrayField(TEXT("invariants"), McpHandlerUtils::ToJsonStringArray(Spec.Invariants));
    Out->SetArrayField(TEXT("dropped"), DroppedToJson(Spec.Dropped));
    Out->SetNumberField(TEXT("warmupSeconds"), Spec.WarmupSeconds);
    Out->SetNumberField(TEXT("holdSeconds"), Spec.HoldSeconds);
    Out->SetNumberField(TEXT("sampleSeconds"), Spec.SampleSeconds);
    Out->SetNumberField(TEXT("fps"), Spec.Fps);
    if (Spec.Spawns.Num() > 0)
    {
        Out->SetArrayField(TEXT("spawn"), SpawnsToJson(Spec.Spawns));
    }
    if (Spec.Inputs.Num() > 0)
    {
        Out->SetArrayField(TEXT("input"), InputsToJson(Spec.Inputs));
    }
    if (Spec.Origin.IsValid())
    {
        Out->SetObjectField(TEXT("origin"), Spec.Origin);
    }
    return Out;
}

TSharedPtr<FJsonObject> ResultToJson(const FResult& Result)
{
    TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    Out->SetStringField(TEXT("id"), Result.Id);
    Out->SetStringField(TEXT("verdict"), Result.Verdict);
    Out->SetStringField(TEXT("message"), Result.Message);
    TArray<TSharedPtr<FJsonValue>> Rows;
    for (const FRow& Row : Result.Rows)
    {
        TSharedPtr<FJsonObject> Item = MakeShared<FJsonObject>();
        Item->SetStringField(TEXT("assertion"), Row.Assertion);
        Item->SetStringField(TEXT("verdict"), Row.Verdict);
        Item->SetStringField(TEXT("actual"), Row.Actual);
        Item->SetNumberField(TEXT("samples"), Row.Samples);
        if (Row.FailedAtSeconds >= 0.0)
        {
            Item->SetNumberField(TEXT("failedAt"), Row.FailedAtSeconds);
        }
        if (Row.NextCall.IsValid())
        {
            Item->SetObjectField(TEXT("nextCall"), Row.NextCall);
        }
        Rows.Add(MakeShared<FJsonValueObject>(Item));
    }
    Out->SetArrayField(TEXT("assertions"), Rows);
    Out->SetArrayField(TEXT("dropped"), DroppedToJson(Result.Dropped));
    Out->SetArrayField(TEXT("scriptErrors"), McpHandlerUtils::ToJsonStringArray(Result.ScriptErrors));
    Out->SetNumberField(TEXT("gameSeconds"), Result.GameSeconds);
    Out->SetNumberField(TEXT("frames"), Result.Frames);
    Out->SetNumberField(TEXT("fps"), Result.Fps);
    return Out;
}

bool Save(const FSpec& Spec, FString& OutPath, FString& OutError)
{
    FString Json;
    const TSharedRef<TJsonWriter<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>> Writer = TJsonWriterFactory<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>::Create(&Json);
    FJsonSerializer::Serialize(SpecToJson(Spec).ToSharedRef(), Writer);
    OutPath = Folder() / (Spec.Id + TEXT(".json"));
    return McpWriteProjectText(OutPath, Json, OutError);
}

bool LoadFile(const FString& Path, FSpec& Out, FString& OutError)
{
    FString Json;
    TSharedPtr<FJsonObject> Object;
    if (!FFileHelper::LoadFileToString(Json, *Path))
    {
        OutError = FString::Printf(TEXT("cannot read %s"), *Path);
        return false;
    }
    const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Json);
    if (!FJsonSerializer::Deserialize(Reader, Object) || !Object.IsValid())
    {
        OutError = FString::Printf(TEXT("%s is not valid JSON"), *Path);
        return false;
    }
    Out = FSpec();
    Out.Id = GetJsonStringField(Object, TEXT("id"), FPaths::GetBaseFilename(Path));
    Out.Level = GetJsonStringField(Object, TEXT("level"));
    Out.Expect = McpHandlerUtils::GetStringArrayField(Object, TEXT("expect"));
    Out.Invariants = McpHandlerUtils::GetStringArrayField(Object, TEXT("invariants"));
    const TArray<TSharedPtr<FJsonValue>>* Dropped = nullptr;
    if (Object->TryGetArrayField(TEXT("dropped"), Dropped))
    {
        for (const TSharedPtr<FJsonValue>& Item : *Dropped)
        {
            const TSharedPtr<FJsonObject> Row = Item.IsValid() ? Item->AsObject() : nullptr;
            Out.Dropped.Add({GetJsonStringField(Row, TEXT("assertion")), GetJsonStringField(Row, TEXT("why"))});
        }
    }
    Out.WarmupSeconds = FMath::Clamp(GetJsonNumberField(Object, TEXT("warmupSeconds"), 0.5), 0.0, 30.0);
    Out.HoldSeconds = FMath::Clamp(GetJsonNumberField(Object, TEXT("holdSeconds"), 3.0), Out.WarmupSeconds, 60.0);
    Out.SampleSeconds = FMath::Clamp(GetJsonNumberField(Object, TEXT("sampleSeconds"), 0.25), 0.05, 10.0);
    Out.Fps = FMath::Clamp(GetJsonNumberField(Object, TEXT("fps"), 20.0), 10.0, 120.0);
    const TArray<TSharedPtr<FJsonValue>>* Spawns = nullptr;
    const TArray<TSharedPtr<FJsonValue>>* Inputs = nullptr;
    if ((Object->TryGetArrayField(TEXT("spawn"), Spawns) && !ReadSpawns(Spawns, Out.Spawns, OutError)) ||
        (Object->TryGetArrayField(TEXT("input"), Inputs) && !ReadInputs(Inputs, Out.Inputs, OutError)))
    {
        OutError = FString::Printf(TEXT("%s: %s"), *Path, *OutError);
        return false;
    }
    const TSharedPtr<FJsonObject>* Origin = nullptr;
    Out.Origin = Object->TryGetObjectField(TEXT("origin"), Origin) && Origin ? *Origin : nullptr;
    if (Out.Expect.Num() + Out.Invariants.Num() == 0)
    {
        OutError = FString::Printf(TEXT("%s holds no assertion"), *Path);
        return false;
    }
    return true;
}

namespace
{
// The file a kept test's id names, when the id is one and the file is there.
bool KeptFile(const FString& Id, FString& OutPath, FString& OutError)
{
    for (const TCHAR Char : Id)
    {
        if (!FChar::IsAlnum(Char) && Char != TEXT('_') && Char != TEXT('-'))
        {
            OutError = FString::Printf(TEXT("'%s' is not a play test id (PT_ and hex digits)"), *Id);
            return false;
        }
    }
    OutPath = Folder() / (Id + TEXT(".json"));
    if (Id.IsEmpty() || !FPaths::FileExists(OutPath))
    {
        OutError = FString::Printf(TEXT("No play test '%s' is kept in Tests/EngineWire/PlayTests (control_editor list_play_tests lists them)."), *Id);
        return false;
    }
    return true;
}
} // namespace

bool Load(const FString& Id, FSpec& Out, FString& OutError)
{
    FString Path;
    return KeptFile(Id, Path, OutError) && LoadFile(Path, Out, OutError);
}

TArray<FSpec> LoadAll(TArray<FUnloadable>& OutUnloadable)
{
    TArray<FString> Files;
    IFileManager::Get().FindFiles(Files, *(Folder() / TEXT("*.json")), true, false);
    Files.Sort();
    TArray<FSpec> Out;
    for (const FString& File : Files)
    {
        FSpec Spec;
        FString Error;
        if (LoadFile(Folder() / File, Spec, Error))
        {
            Out.Add(MoveTemp(Spec));
        }
        else
        {
            // LoadFile has read the level by the time a spawn or an input fails, so the run of that level reports it.
            OutUnloadable.Add({FPaths::GetBaseFilename(File), Spec.Level, Error});
        }
    }
    return Out;
}

bool Delete(const FString& Id, FString& OutError)
{
    // Not loaded first: a test whose file no longer loads is one to delete too.
    FString Path;
    if (!KeptFile(Id, Path, OutError))
    {
        return false;
    }
    if (!IFileManager::Get().Delete(*Path))
    {
        OutError = FString::Printf(TEXT("could not delete %s.json"), *Id);
        return false;
    }
    return true;
}
} // namespace McpPlayTests
