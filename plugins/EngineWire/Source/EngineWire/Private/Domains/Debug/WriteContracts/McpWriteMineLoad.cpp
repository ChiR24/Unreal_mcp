// Copyright (c) 2025 EngineWire Contributors
//
// Reading the trace runs (McpWriteMineParts.h): each line is a traced call, each of its scopes a sample, each object
// stored as what differs from its class default; a sample reads a variable the way the judge reads a live call.

#include "Domains/Debug/WriteContracts/McpWriteMineParts.h"

#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace McpWriteContracts
{
namespace Mining
{
void ReadFlat(const TSharedPtr<FJsonObject>& Object, FFlat& Out)
{
    if (Object.IsValid())
    {
        for (const auto& Pair : Object->Values) Out.Add(FString(*Pair.Key), Pair.Value);
    }
}

void LoadClasses(const FString& File, TMap<FString, FFlat>& Out)
{
    TArray<FString> Lines;
    FFileHelper::LoadFileToStringArray(Lines, *File);
    for (const FString& Line : Lines)
    {
        TSharedPtr<FJsonObject> Row;
        FString Key;
        const TSharedPtr<FJsonObject>* Vars = nullptr;
        if (FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Line), Row) && Row.IsValid() &&
            Row->TryGetStringField(TEXT("class"), Key) && Row->TryGetObjectField(TEXT("vars"), Vars) && Vars)
        {
            FFlat& Defaults = Out.FindOrAdd(Key);
            ReadFlat(*Vars, Defaults);
            DropTransient(Key, Defaults); // a transient value is the editor's, not a write's
        }
    }
}

uint32 SignatureOf(const FFlat& Vars)
{
    TArray<FString> Parts;
    for (const auto& Pair : Vars)
    {
        FString Text;
        if (Pair.Key.StartsWith(TEXT("in.")) && Pair.Value.IsValid())
        {
            const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Text);
            FJsonSerializer::Serialize(Pair.Value, FString(), Writer);
            Parts.Add(Pair.Key + TEXT("=") + Text);
        }
    }
    Parts.Sort();
    return FCrc::StrCrc32(*FString::Join(Parts, TEXT("\n")));
}

void LoadRun(const FString& Run, const FString& Dir, const TMap<FString, FFlat>& Classes, const FMineOptions& Options,
             TMap<FString, FScopes>& Out, FMineReport& Report)
{
    TArray<FString> Files;
    IFileManager::Get().FindFiles(Files, *(Dir / TEXT("*.jsonl")), true, false);
    for (const FString& File : Files)
    {
        TArray<FString> Lines;
        FFileHelper::LoadFileToStringArray(Lines, *(Dir / File));
        for (const FString& Line : Lines)
        {
            TSharedPtr<FJsonObject> Row;
            FString Capability;
            const TArray<TSharedPtr<FJsonValue>>* Scopes = nullptr;
            if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Line), Row) || !Row.IsValid() ||
                !Row->TryGetStringField(TEXT("cap"), Capability) || !Row->TryGetArrayField(TEXT("scopes"), Scopes) || !Scopes ||
                (Options.Capabilities.Num() > 0 && !Options.Capabilities.Contains(Capability)))
            {
                continue;
            }
            ++Report.Lines;
            uint32 RootSignature = 0;
            FFlat RootIn;
            for (const TSharedPtr<FJsonValue>& ScopeValue : *Scopes)
            {
                const TSharedPtr<FJsonObject> Scope = ScopeValue.IsValid() ? ScopeValue->AsObject() : nullptr;
                if (!Scope.IsValid()) continue;
                FStoredSample Sample;
                Sample.Run = Run;
                ReadFlat(Scope->GetObjectField(TEXT("vars")), Sample.Vars);
                // The older frame rule only counted more rows unnamed: its 0 holds under this rule, any other count is
                // unknown (DropCensoredFrames then sets the capability's older zeros aside too).
                int32 Frame = 0;
                Sample.bOlderFrame = !Row->TryGetNumberField(TEXT("frame"), Frame) || Frame < FrameRule;
                const TSharedPtr<FJsonValue>* Unnamed = Sample.Vars.Find(TEXT("@frame/unnamed#"));
                Sample.bFrameSetAside = Sample.bOlderFrame && Unnamed && (*Unnamed)->AsNumber() != 0;
                if (Sample.bFrameSetAside) Sample.Vars.Remove(TEXT("@frame/unnamed#"));
                const TSharedPtr<FJsonObject>* Objects = nullptr;
                if (Scope->TryGetObjectField(TEXT("objects"), Objects) && Objects)
                {
                    for (const auto& Pair : (*Objects)->Values)
                    {
                        const TSharedPtr<FJsonObject> Stored = Pair.Value.IsValid() ? Pair.Value->AsObject() : nullptr;
                        if (!Stored.IsValid()) continue;
                        FStoredObject& Object = Sample.Objects.AddDefaulted_GetRef();
                        Object.Key = FString(*Pair.Key);
                        Stored->TryGetStringField(TEXT("path"), Object.Path);
                        const FString Class = Stored->GetStringField(TEXT("class"));
                        Object.Defaults = Classes.Find(Class);
                        ReadFlat(Stored->GetObjectField(TEXT("set")), Object.Set);
                        DropTransient(Class, Object.Set, Object.Defaults);
                        const TArray<TSharedPtr<FJsonValue>>* Missing = nullptr;
                        if (Stored->TryGetArrayField(TEXT("missing"), Missing) && Missing)
                        {
                            for (const TSharedPtr<FJsonValue>& Name : *Missing) Object.Missing.Add(Name->AsString());
                        }
                        const TSharedPtr<FJsonObject>* Pre = nullptr;
                        Object.bHasPre = Stored->TryGetObjectField(TEXT("pre"), Pre) && Pre;
                        if (Object.bHasPre) ReadFlat(*Pre, Object.Pre);
                        if (Object.bHasPre) DropTransient(Class, Object.Pre, Object.Defaults);
                        Object.bPreAll = Stored->HasTypedField<EJson::Boolean>(TEXT("preAll")) && Stored->GetBoolField(TEXT("preAll"));
                    }
                }
                const FString Path = Scope->GetStringField(TEXT("path"));
                for (FStoredObject& Object : Sample.Objects) Object.PathValue = MakeShared<FJsonValueString>(Object.Path);
                if (Path.IsEmpty()) RootIn.Reset();
                for (const auto& Pair : Path.IsEmpty() ? Sample.Vars : FFlat())
                {
                    if (Pair.Key.StartsWith(TEXT("in."))) RootIn.Add(TEXT("root.") + Pair.Key, Pair.Value);
                }
                if (!Path.IsEmpty()) Sample.Vars.Append(RootIn);
                Sample.SentValue = SentOf(Sample.Vars);
                // An element's call is the request it sits in: same request, same element, same call made again.
                Sample.Call = Report.Lines;
                Sample.Signature = Path.IsEmpty() ? (RootSignature = SignatureOf(Sample.Vars)) : HashCombine(RootSignature, SignatureOf(Sample.Vars));
                Out.FindOrAdd(Capability).FindOrAdd(Path).Add(MoveTemp(Sample));
                ++Report.Samples;
            }
        }
    }
}

void DropCensoredFrames(TMap<FString, FScopes>& ByCapability)
{
    // An older line's count was kept only when it read 0, so where any was set aside the zeros left are the runs
    // selected by their outcome: "always 0" would be read off them. The capability then has no older counts at all.
    for (TPair<FString, FScopes>& Capability : ByCapability)
    {
        TArray<FStoredSample>* Roots = Capability.Value.Find(FString());
        if (!Roots || !Roots->ContainsByPredicate([](const FStoredSample& S) { return S.bFrameSetAside; }))
        {
            continue;
        }
        for (FStoredSample& Sample : *Roots)
        {
            if (Sample.bOlderFrame) Sample.Vars.Remove(TEXT("@frame/unnamed#"));
        }
    }
}
} // namespace Mining

const TSharedPtr<FJsonValue>* FStoredSample::Get(const FString& Var) const
{
    if (const TSharedPtr<FJsonValue>* Own = Vars.Find(Var))
    {
        return Own;
    }
    if (!Var.StartsWith(TEXT("@")))
    {
        return nullptr;
    }
    if (Var == SentVar)
    {
        return SentValue.IsValid() ? &SentValue : nullptr;
    }
    for (const FStoredObject& Object : Objects)
    {
        if (Var.Len() <= Object.Key.Len() + 1 || !Var.StartsWith(Object.Key, ESearchCase::CaseSensitive) || Var[Object.Key.Len()] != TEXT('/'))
        {
            continue;
        }
        const FString Sub = Var.Mid(Object.Key.Len() + 1);
        if (Sub == TEXT("@path")) return Object.Path.IsEmpty() ? nullptr : &Object.PathValue;
        if (Sub.StartsWith(TEXT("pre/")))
        {
            const FString Before = Sub.Mid(4);
            const TSharedPtr<FJsonValue>* Value = Object.bHasPre ? Object.Pre.Find(Before) : nullptr;
            const TSharedPtr<FJsonValue>* Default = Object.bHasPre && !Value && Object.Defaults ? Object.Defaults->Find(Before) : nullptr;
            return Value ? Value : Default && Default->IsValid() && (Object.bPreAll || (*Default)->Type == EJson::Number) ? Default : nullptr;
        }
        if (const TSharedPtr<FJsonValue>* Value = Object.Set.Find(Sub)) return Value;
        return Object.Missing.Contains(Sub) || !Object.Defaults ? nullptr : Object.Defaults->Find(Sub);
    }
    return nullptr;
}
} // namespace McpWriteContracts
