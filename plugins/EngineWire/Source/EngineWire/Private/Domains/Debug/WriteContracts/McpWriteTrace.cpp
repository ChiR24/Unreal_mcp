// Copyright (c) 2025 EngineWire Contributors
//
// Observations on disk (McpWriteContractsTypes.h). An object is stored as the values that differ from its class's
// default object, and the class's defaults once in classes.jsonl, so a trace keeps the whole state in a few hundred
// values: a variable the line leaves out reads its class default (or is missing, when listed under "missing").

#include "Domains/Debug/WriteContracts/McpWriteContractsTypes.h"

#include "Foundation/BridgeHelpers/Security/McpSecretMask.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "UObject/Class.h"
#include "UObject/Package.h"

namespace McpWriteContracts
{
namespace
{
constexpr int64 MaxTraceBytes = 64ll * 1024 * 1024;

struct FClassDefaults
{
    FString Key;
    FFlat Values;
};

FString Condensed(const TSharedRef<FJsonObject>& Object)
{
    FString Out;
    const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Out);
    FJsonSerializer::Serialize(Object, Writer);
    return Out;
}

void Append(const FString& File, const FString& Line)
{
    if (IFileManager::Get().FileSize(*File) < MaxTraceBytes)
    {
        FFileHelper::SaveStringToFile(Line + TEXT("\n"), *File, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM, &IFileManager::Get(), FILEWRITE_Append);
    }
}

// What an object holds before any call writes it: its archetype, the class default object or, for a component an actor
// class makes, that class default's own component (a directional light's is Stationary where the component class says
// Movable). A native one never changes in a session; a Blueprint's changes with each compile, so it is read each time
// and keyed by its content.
const FClassDefaults& DefaultsOf(UObject* Archetype)
{
    static TMap<FString, FClassDefaults> Native;
    static TSet<FString> Written;
    static FClassDefaults Scratch;
    const FString Path = Archetype->GetPathName();
    const bool bNative = Archetype->GetOutermost()->HasAnyPackageFlags(PKG_CompiledIn);
    if (bNative)
    {
        if (const FClassDefaults* Known = Native.Find(Path))
        {
            return *Known;
        }
    }
    FClassDefaults Defaults;
    FlattenObject(Archetype, Defaults.Values);
    const FString Body = Condensed(FlatToObject(Defaults.Values));
    Defaults.Key = FString::Printf(TEXT("%s#%08x"), *Path, FCrc::StrCrc32(*Body));
    if (!Written.Contains(Defaults.Key))
    {
        Written.Add(Defaults.Key);
        Append(ContractsDir() / TEXT("Traces") / TEXT("classes.jsonl"),
               FString::Printf(TEXT("{\"class\":\"%s\",\"vars\":%s}"), *Defaults.Key.ReplaceCharWithEscapedChar(), *Body));
    }
    if (bNative)
    {
        return Native.Add(Path, MoveTemp(Defaults));
    }
    Scratch = MoveTemp(Defaults);
    return Scratch;
}

// ENGINEWIRE_WRITE_TRACES_RUN names the run a session's traces go to (Traces/<run>), so a mine can take some runs and
// leave others out; default.
FString RunName()
{
    FString Run = FPlatformMisc::GetEnvironmentVariable(TEXT("ENGINEWIRE_WRITE_TRACES_RUN"));
    for (TCHAR& C : Run)
    {
        C = FChar::IsAlnum(C) || C == TEXT('-') || C == TEXT('_') ? C : TEXT('_');
    }
    return Run.IsEmpty() ? FString(TEXT("default")) : Run;
}

TSharedRef<FJsonObject> Compressed(const FObjectRead& Read)
{
    TSharedRef<FJsonObject> Out = MakeShared<FJsonObject>();
    UObject* Object = Read.Object.Get();
    if (!Object)
    {
        return Out;
    }
    UObject* Archetype = Object->GetArchetype();
    const FClassDefaults& Defaults = DefaultsOf(Archetype ? Archetype : Object->GetClass()->GetDefaultObject());
    Out->SetStringField(TEXT("class"), Defaults.Key);
    Out->SetStringField(TEXT("path"), Object->GetPathName());
    FFlat Set;
    for (const auto& Pair : Read.Post)
    {
        const TSharedPtr<FJsonValue>* Default = Defaults.Values.Find(Pair.Key);
        if (!Default || !SameValue(*Default, Pair.Value))
        {
            Set.Add(Pair.Key, Pair.Value);
        }
    }
    Out->SetObjectField(TEXT("set"), FlatToObject(Set));
    TArray<TSharedPtr<FJsonValue>> Missing;
    for (const auto& Pair : Defaults.Values)
    {
        if (!Read.Post.Contains(Pair.Key))
        {
            Missing.Add(MakeShared<FJsonValueString>(Pair.Key));
        }
    }
    Out->SetArrayField(TEXT("missing"), Missing);
    if (Read.Pre.Num() > 0)
    {
        FFlat Pre;
        for (const auto& Pair : Read.Pre)
        {
            const TSharedPtr<FJsonValue>* Default = Defaults.Values.Find(Pair.Key);
            if (!Default || !SameValue(*Default, Pair.Value))
            {
                Pre.Add(Pair.Key, Pair.Value);
            }
        }
        Out->SetObjectField(TEXT("pre"), FlatToObject(Pre)); // a value it leaves out read the archetype's
    }
    // Every value before is kept (traces before this kept the numbers only); with no "pre", the object was not there.
    Out->SetBoolField(TEXT("preAll"), true);
    return Out;
}
} // namespace

TSharedRef<FJsonObject> FlatToObject(const FFlat& Flat)
{
    // Each name's own fields by the prefix they share, for a credential named by a sibling ({propertyName, value}).
    const auto Owner = [](const FString& Name) { return Name.Left(Name.FindLastCharByPredicate([](TCHAR C) { return C == TEXT('.') || C == TEXT('/'); }) + 1); };
    TMap<FString, TSharedPtr<FJsonObject>> Fields;
    for (const auto& Pair : Flat)
    {
        TSharedPtr<FJsonObject>& Own = Fields.FindOrAdd(Owner(Pair.Key));
        if (!Own.IsValid()) Own = MakeShared<FJsonObject>();
        Own->SetField(Pair.Key.Mid(Owner(Pair.Key).Len()), Pair.Value);
    }
    static const TCHAR* const Cuts[] = {TEXT("."), TEXT("/"), TEXT("["), TEXT("]")};
    TSharedRef<FJsonObject> Out = MakeShared<FJsonObject>();
    for (const auto& Pair : Flat)
    {
        TArray<FString> Parts;
        Pair.Key.ParseIntoArray(Parts, Cuts, UE_ARRAY_COUNT(Cuts), true);
        const FString Leaf = Pair.Key.Mid(Owner(Pair.Key).Len());
        FString Text;
        if (Parts.ContainsByPredicate([](const FString& Part) { return McpIsSecretKey(Part); }) ||
            (McpIsGenericValueKey(Leaf) && McpNamesCredentialBySibling(Fields[Owner(Pair.Key)])))
        {
            Out->SetStringField(Pair.Key, TEXT("[REDACTED]"));
        }
        else if (Pair.Value.IsValid() && Pair.Value->Type == EJson::String && Pair.Value->TryGetString(Text))
        {
            Out->SetStringField(Pair.Key, McpMaskSecrets(Text));
        }
        else
        {
            Out->SetField(Pair.Key, Pair.Value);
        }
    }
    return Out;
}

void SampleOf(const FScopeRead& Scope, FFlat& OutVars)
{
    OutVars = Scope.Vars;
    for (const FObjectRead& Read : Scope.Objects)
    {
        if (const UObject* Object = Read.Object.Get())
        {
            OutVars.Add(Read.Key + TEXT("/@path"), MakeShared<FJsonValueString>(Object->GetPathName()));
        }
        for (const auto& Pair : Read.Post)
        {
            OutVars.Add(Read.Key + TEXT("/") + Pair.Key, Pair.Value);
        }
        for (const auto& Pair : Read.Pre)
        {
            OutVars.Add(Read.Key + TEXT("/pre/") + Pair.Key, Pair.Value);
        }
    }
}

void WriteTrace(const FString& Capability, const TArray<FScopeRead>& Scopes)
{
    TSharedRef<FJsonObject> Line = MakeShared<FJsonObject>();
    Line->SetStringField(TEXT("cap"), Capability);
    Line->SetNumberField(TEXT("t"), static_cast<double>(FDateTime::UtcNow().ToUnixTimestamp()));
    // The frame rule this line's @frame/unnamed# was counted by: 2 counts what is in a named folder as named.
    Line->SetNumberField(TEXT("frame"), FrameRule);
    Line->SetNumberField(TEXT("bind"), BindRule);
    Line->SetNumberField(TEXT("ids"), IdRule);
    TArray<TSharedPtr<FJsonValue>> Out;
    for (const FScopeRead& Scope : Scopes)
    {
        TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("path"), Scope.Path);
        Row->SetObjectField(TEXT("vars"), FlatToObject(Scope.Vars));
        TSharedRef<FJsonObject> Objects = MakeShared<FJsonObject>();
        for (const FObjectRead& Read : Scope.Objects)
        {
            Objects->SetObjectField(Read.Key, Compressed(Read));
        }
        Row->SetObjectField(TEXT("objects"), Objects);
        Out.Add(MakeShared<FJsonValueObject>(Row));
    }
    Line->SetArrayField(TEXT("scopes"), Out);
    FString File = Capability;
    for (TCHAR& C : File)
    {
        C = FChar::IsAlnum(C) || C == TEXT('.') || C == TEXT('_') ? C : TEXT('_');
    }
    Append(ContractsDir() / TEXT("Traces") / RunName() / (File + TEXT(".jsonl")), Condensed(Line));
}
} // namespace McpWriteContracts
