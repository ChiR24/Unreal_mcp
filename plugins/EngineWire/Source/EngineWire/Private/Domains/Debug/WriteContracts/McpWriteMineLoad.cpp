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

bool BoundByClassLabel(const FString& Value, const FString& ClassKey, const FString& Path)
{
    // A class key is the archetype's path and a hash (/Script/Engine.Default__Actor#1a2b3c4d); an actor that is no
    // class's instance straight (a template's copy) has no default label to read off it.
    FString Archetype = ClassKey;
    int32 Hash = INDEX_NONE;
    if (Archetype.FindLastChar(TEXT('#'), Hash)) Archetype.LeftInline(Hash);
    int32 Dot = INDEX_NONE;
    if (!Archetype.FindLastChar(TEXT('.'), Dot)) return false;
    FString Label = Archetype.Mid(Dot + 1);
    if (!Label.RemoveFromStart(TEXT("Default__"))) return false;
    Label.RemoveFromEnd(TEXT("_C"), ESearchCase::CaseSensitive); // AActor::GetDefaultActorLabel drops a Blueprint's suffix
    int32 Last = INDEX_NONE;
    const FString Own = Path.FindLastChar(TEXT('.'), Last) ? Path.Mid(Last + 1) : Path;
    return !Value.Contains(TEXT("/")) && Value.Equals(Label, ESearchCase::IgnoreCase) && !Value.Equals(Own, ESearchCase::IgnoreCase) &&
           !Value.Equals(Path, ESearchCase::IgnoreCase);
}

TSet<FString> MadeUpNames(const FStoredSample& Sample)
{
    // The observer looks a request name up before the call (McpWriteObserve.cpp Bind) and keeps what it found as the
    // object's "pre": a request name bound after the call with nothing read before named nothing then, so the call made
    // the object under a name the caller made up. A reply's names were never looked up before: unknown, kept.
    TSet<FString> Names;
    for (const FStoredObject& Object : Sample.Objects)
    {
        if (!Object.bHasPre && Object.Key.StartsWith(TEXT("@in."))) Names.Add(Object.Key.Mid(1));
    }
    return Names;
}

uint32 SignatureOf(const FFlat& Vars, const TSet<FString>& MadeUp)
{
    TArray<FString> Parts;
    for (const auto& Pair : Vars)
    {
        FString Text;
        // A name made up for what the call makes is new every call by construction: eight requests that differ only by
        // it are one request made eight times over one fixture, and say no more of a constant than one does.
        if (MadeUp.Contains(Pair.Key)) continue;
        if ((Pair.Key.StartsWith(TEXT("in.")) || Pair.Key.StartsWith(EnvPrefix)) && Pair.Value.IsValid()) // the same request under other settings is another call
        {
            const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Text);
            FJsonSerializer::Serialize(Pair.Value, FString(), Writer);
            Parts.Add(Pair.Key + TEXT("=") + Text);
        }
    }
    Parts.Sort();
    return FCrc::StrCrc32(*FString::Join(Parts, TEXT("\n")));
}

namespace
{
// Bind rule 3 (McpWriteContractsTypes.h BindRule) binds less than the rule an older line was read by, so what it bound
// the newer rule would not is taken out of the sample (its state is none of the call's) and its @exists set aside:
// an object bound only by its class's default label, and an editor actor read where the call's own objects were the
// play world's (the request's actor name found the editor's copy, the reply's path the one the call moved).
void SetAsideMisbound(FStoredSample& Sample)
{
    const bool bPlay = Sample.Objects.ContainsByPredicate([](const FStoredObject& O) { return O.Path.Contains(TEXT("/UEDPIE_")); });
    Sample.Objects.RemoveAll([&Sample, bPlay](const FStoredObject& Object) {
        const TSharedPtr<FJsonValue>* Sent = Sample.Vars.Find(Object.Key.Mid(1)); // @in.actorName names in.actorName
        FString Value;
        if (!Sent || !Sent->IsValid() || !(*Sent)->TryGetString(Value)) return false;
        const bool bEditorCopy = bPlay && !Value.StartsWith(TEXT("/")) && Object.Path.Contains(TEXT(":PersistentLevel.")) &&
                                 !Object.Path.Contains(TEXT("/UEDPIE_"));
        if (!bEditorCopy && !BoundByClassLabel(Value, Object.ClassKey, Object.Path)) return false;
        Sample.SetAside.Add(Object.Key + TEXT("/@exists"), 3);
        return true;
    });
    for (const TPair<FString, int32>& Var : Sample.SetAside) Sample.Vars.Remove(Var.Key);
}
} // namespace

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
            uint32 RootSignature = 0, RootNamed = 0;
            FFlat RootIn;
            TSharedPtr<FJsonValue> RootReplied;
            for (const TSharedPtr<FJsonValue>& ScopeValue : *Scopes)
            {
                const TSharedPtr<FJsonObject> Scope = ScopeValue.IsValid() ? ScopeValue->AsObject() : nullptr;
                if (!Scope.IsValid()) continue;
                FStoredSample Sample;
                Sample.Run = Run;
                ReadFlat(Scope->GetObjectField(TEXT("vars")), Sample.Vars);
                // An older rule's reading is kept where this rule would read the same (a frame count of 0, a root name
                // that was found) and set aside where it might not (DropCensored then sets aside the rest of it too).
                int32 Frame = 0, Bind = 0, Ids = 0;
                Sample.bIds = Row->TryGetNumberField(TEXT("ids"), Ids) && Ids >= IdRule;
                Sample.FrameRead = Row->TryGetNumberField(TEXT("frame"), Frame) ? Frame : 0;
                Sample.BindRead = Row->TryGetNumberField(TEXT("bind"), Bind) ? Bind : 0;
                const TSharedPtr<FJsonValue>* Unnamed = Sample.Vars.Find(TEXT("@frame/unnamed#"));
                if (Sample.FrameRead < FrameRule && Unnamed && (*Unnamed)->AsNumber() != 0) Sample.SetAside.Add(TEXT("@frame/unnamed#"), FrameRule);
                bool bExists = true;
                // Bind rule 2's change: a root name found by it was found before it too; one not found might be now.
                for (const auto& Pair : Sample.BindRead < 2 && Scope->GetStringField(TEXT("path")).IsEmpty() ? Sample.Vars : FFlat())
                {
                    if (Pair.Key.EndsWith(TEXT("/@exists")) && Pair.Value.IsValid() && Pair.Value->TryGetBool(bExists) && !bExists) Sample.SetAside.Add(Pair.Key, 2);
                }
                for (const TPair<FString, int32>& Var : Sample.SetAside) Sample.Vars.Remove(Var.Key);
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
                        Object.ClassKey = Class;
                        ReadFlat(Stored->GetObjectField(TEXT("set")), Object.Set);
                        for (auto It = Object.Set.CreateIterator(); It; ++It)
                        {
                            if (!It.Key().EndsWith(TEXT(".@id"))) continue;
                            FString Path;
                            if (It.Value().IsValid() && It.Value()->TryGetString(Path)) Object.Ids.Add(It.Key().LeftChop(3), Path);
                            It.RemoveCurrent();
                        }
                        DropTransient(Class, Object.Set, Object.Defaults);
                        const TArray<TSharedPtr<FJsonValue>>* Missing = nullptr;
                        if (Stored->TryGetArrayField(TEXT("missing"), Missing) && Missing)
                        {
                            for (const TSharedPtr<FJsonValue>& Name : *Missing) Object.Missing.Add(Name->AsString());
                        }
                        const TSharedPtr<FJsonObject>* Pre = nullptr;
                        Object.bHasPre = Stored->TryGetObjectField(TEXT("pre"), Pre) && Pre;
                        if (Object.bHasPre) ReadFlat(*Pre, Object.Pre);
                        for (auto It = Object.Pre.CreateIterator(); It; ++It) if (It.Key().EndsWith(TEXT(".@id"))) It.RemoveCurrent();
                        if (Object.bHasPre) DropTransient(Class, Object.Pre, Object.Defaults);
                        Object.bPreAll = Stored->HasTypedField<EJson::Boolean>(TEXT("preAll")) && Stored->GetBoolField(TEXT("preAll"));
                    }
                }
                if (Sample.BindRead < 3) SetAsideMisbound(Sample);
                const FString Path = Scope->GetStringField(TEXT("path"));
                for (FStoredObject& Object : Sample.Objects) Object.PathValue = MakeShared<FJsonValueString>(Object.Path);
                if (Path.IsEmpty()) RootIn.Reset();
                for (const auto& Pair : Path.IsEmpty() ? Sample.Vars : FFlat())
                {
                    if (Pair.Key.StartsWith(TEXT("in."))) RootIn.Add(TEXT("root.") + Pair.Key, Pair.Value);
                }
                if (!Path.IsEmpty()) Sample.Vars.Append(RootIn);
                Sample.SentValue = SentOf(Sample.Vars);
                // The reply is the root's (out.* and the journal are read there only); an element took the branch its
                // request did.
                if (Path.IsEmpty()) RootReplied = RepliedOf(Sample.Vars);
                Sample.RepliedValue = RootReplied;
                // An element's call is the request it sits in: same request, same element, same call made again.
                Sample.Call = Report.Lines;
                const uint32 Own = SignatureOf(Sample.Vars, MadeUpNames(Sample));
                Sample.Signature = Path.IsEmpty() ? (RootSignature = Own) : HashCombine(RootSignature, Own);
                const uint32 Named = SignatureOf(Sample.Vars, TSet<FString>());
                Sample.NamedSignature = Path.IsEmpty() ? (RootNamed = Named) : HashCombine(RootNamed, Named);
                Out.FindOrAdd(Capability).FindOrAdd(Path).Add(MoveTemp(Sample));
                ++Report.Samples;
            }
        }
    }
}

void DropCensored(TMap<FString, FScopes>& ByCapability)
{
    // An older reading kept only where it read one way leaves the runs selected by their outcome ("always 0", "always
    // there" would be read off them): wherever any was set aside, the capability keeps none of the readings of it made
    // by the rules before the one whose change set it aside. Lines of that rule or later read it as now and stay.
    for (TPair<FString, FScopes>& Capability : ByCapability)
    {
        TArray<FStoredSample>* Roots = Capability.Value.Find(FString());
        if (!Roots) continue;
        TMap<FString, int32> Censored;
        for (const FStoredSample& Sample : *Roots)
        {
            for (const TPair<FString, int32>& Var : Sample.SetAside)
            {
                int32& Rule = Censored.FindOrAdd(Var.Key, 0);
                Rule = FMath::Max(Rule, Var.Value);
            }
        }
        for (FStoredSample& Sample : *Roots)
        {
            for (const TPair<FString, int32>& Var : Censored)
            {
                if ((Var.Key == TEXT("@frame/unnamed#") ? Sample.FrameRead : Sample.BindRead) < Var.Value) Sample.Vars.Remove(Var.Key);
            }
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
    if (Var == RepliedVar)
    {
        return RepliedValue.IsValid() ? &RepliedValue : nullptr;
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
