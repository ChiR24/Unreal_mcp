// Copyright (c) 2025 EngineWire Contributors
//
// The contracts file a mine writes (McpWriteMine.h WriteContractsFile).

#include "Domains/Debug/WriteContracts/Mining/McpWriteMine.h"

#include "Domains/Debug/WriteContracts/McpWriteCheck.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "HAL/FileManager.h"
#include "Misc/EngineVersion.h"
#include "Misc/FileHelper.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace McpWriteContracts
{
bool WriteContractsFile(const FString& Path, const TMap<FString, TArray<FContract>>& Contracts, FMineReport& Report,
                        const TArray<FString>& OnlyCapabilities, FString& OutError)
{
    // A mine of named capabilities replaces only theirs: the rest of the file is copied over unread.
    TSharedPtr<FJsonObject> Earlier;
    if (OnlyCapabilities.Num() > 0 && IFileManager::Get().FileExists(*Path))
    {
        FString EarlierText;
        if (!FFileHelper::LoadFileToString(EarlierText, *Path) || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(EarlierText), Earlier) ||
            !Earlier.IsValid() || !Earlier->HasTypedField<EJson::Object>(TEXT("capabilities")))
        {
            OutError = FString::Printf(TEXT("%s does not read as a contracts file, so the contracts of the capabilities not named could not be kept; nothing was written."), *Path);
            return false;
        }
    }
    TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
    Root->SetNumberField(TEXT("version"), 1);
    TSharedRef<FJsonObject> Mined = MakeShared<FJsonObject>();
    Mined->SetNumberField(TEXT("observations"), Report.Lines);
    Mined->SetNumberField(TEXT("samples"), Report.Samples);
    TArray<TSharedPtr<FJsonValue>> Runs;
    for (const FString& Run : Report.Runs) Runs.Add(MakeShared<FJsonValueString>(Run));
    Mined->SetArrayField(TEXT("runs"), Runs);
    Mined->SetStringField(TEXT("engine"), FEngineVersion::Current().ToString(EVersionComponent::Patch));
    Root->SetObjectField(TEXT("minedFrom"), Mined);
    TSharedRef<FJsonObject> Capabilities = MakeShared<FJsonObject>();
    Report.KeptCapabilities = 0;
    if (Earlier.IsValid())
    {
        for (const auto& Pair : Earlier->GetObjectField(TEXT("capabilities"))->Values)
        {
            if (!OnlyCapabilities.Contains(McpJsonKey(Pair.Key)) && Pair.Value.IsValid() && Pair.Value->Type == EJson::Array)
            {
                Capabilities->SetField(McpJsonKey(Pair.Key), Pair.Value);
                ++Report.KeptCapabilities;
            }
        }
    }
    TArray<FString> Names;
    Contracts.GetKeys(Names);
    Names.Sort();
    for (const FString& Name : Names)
    {
        TArray<TSharedPtr<FJsonValue>> List;
        for (const FContract& C : Contracts[Name]) List.Add(MakeShared<FJsonValueObject>(ContractToJson(C)));
        Capabilities->SetArrayField(Name, List);
    }
    Root->SetObjectField(TEXT("capabilities"), Capabilities);
    FString Text;
    FJsonSerializer::Serialize(Root, TJsonWriterFactory<>::Create(&Text));
    if (!FFileHelper::SaveStringToFile(Text, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
    {
        OutError = FString::Printf(TEXT("Could not write %s."), *Path);
        return false;
    }
    return true;
}
} // namespace McpWriteContracts
