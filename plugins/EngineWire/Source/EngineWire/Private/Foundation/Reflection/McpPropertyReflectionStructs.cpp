// McpPropertyReflectionStructs.cpp — a struct read as an object of its fields, and such an object made ready for the engine's own
// converter. A quarter of all property reads answered an engine struct as its export text, "(Origin=(X=0,...),BoxExtent=(...))",
// which neither a script nor a small model reads a field of.

#include "Foundation/Reflection/McpPropertyReflectionPrivate.h"

namespace McpPropertyReflection
{
namespace Private
{
namespace
{
bool IsPlace(const UScriptStruct* Struct) { return Struct && Struct->GetFName() == FName(TEXT("Vector")); }
bool IsTurn(const UScriptStruct* Struct) { return Struct && Struct->GetFName() == FName(TEXT("Rotator")); }

TSharedPtr<FJsonValue> ForEngine(const TSharedPtr<FJsonValue>& Value, const FProperty* Property)
{
    const FStructProperty* const Inner = CastField<FStructProperty>(Property);
    const FArrayProperty* const List = CastField<FArrayProperty>(Property);
    if (Value->IsNull() && CastField<FObjectPropertyBase>(Property))
    {
        return MakeShared<FJsonValueString>(TEXT("None")); // a null is skipped, and the reference that was there stayed
    }
    if (const TSharedPtr<FJsonObject> Fields = Inner ? StructFields(Value, Inner->Struct) : nullptr)
    {
        return MakeShared<FJsonValueObject>(StructJsonForEngine(Fields, Inner->Struct));
    }
    if (List && Value->Type == EJson::Array)
    {
        TArray<TSharedPtr<FJsonValue>> Each;
        for (const TSharedPtr<FJsonValue>& Item : Value->AsArray())
        {
            Each.Add(Item.IsValid() ? ForEngine(Item, List->Inner) : Item);
        }
        return MakeShared<FJsonValueArray>(Each);
    }
    return Value;
}
} // namespace

// The fields by the names a write takes, those of a Blueprint struct by the authored ones, where its export text spelled their
// GUIDs out. A struct that says itself in words of its own (an id, a path, a date, a set of tags) keeps them.
TSharedPtr<FJsonObject> ExportStructFields(const UScriptStruct* Struct, void* Data, bool bEditable)
{
    if (!Struct || !Data || (Struct->StructFlags & STRUCT_ExportTextItemNative) || IsPlace(Struct) || IsTurn(Struct))
    {
        return nullptr;
    }
    const TSharedPtr<FJsonObject> Fields = MakeShared<FJsonObject>();
    for (TFieldIterator<FProperty> It(Struct); It; ++It)
    {
        if (!It->ShouldPort(PPF_None) || (bEditable && !It->HasAnyPropertyFlags(CPF_Edit)))
        {
            continue;
        }
        TArray<TSharedPtr<FJsonValue>> Fixed; // of a field with a fixed count, each at its own place behind the first
        for (int32 At = 0; It->ArrayDim > 1 && At < It->ArrayDim; ++At)
        {
            Fixed.Add(ExportPropertyToJsonValueOrText(It->ContainerPtrToValuePtr<uint8>(Data, At) - It->GetOffset_ForInternal(), *It));
        }
        Fields->SetField(It->GetAuthoredName(), It->ArrayDim > 1 ? TSharedPtr<FJsonValue>(MakeShared<FJsonValueArray>(Fixed)) : ExportPropertyToJsonValueOrText(Data, *It));
    }
    return Fields->Values.Num() > 0 ? Fields : nullptr;
}

TSharedPtr<FJsonObject> StructFields(const TSharedPtr<FJsonValue>& Value, const UScriptStruct* Struct)
{
    if (!Struct || !Value.IsValid() || Value->Type != EJson::Array)
    {
        return Struct && Value.IsValid() && Value->Type == EJson::Object ? Value->AsObject() : nullptr;
    }
    static const TCHAR* const Names[][4] = {{TEXT("X"), TEXT("Y"), TEXT("Z")}, {TEXT("Pitch"), TEXT("Yaw"), TEXT("Roll")}, {TEXT("R"), TEXT("G"), TEXT("B"), TEXT("A")}};
    const bool bColor = Struct == TBaseStructure<FColor>::Get() || Struct == TBaseStructure<FLinearColor>::Get();
    const TArray<TSharedPtr<FJsonValue>>& Items = Value->AsArray();
    const bool bFits = bColor ? Items.Num() == 3 || Items.Num() == 4 : Items.Num() == 3 && (IsPlace(Struct) || IsTurn(Struct));
    const TSharedPtr<FJsonObject> Out = bFits ? MakeShared<FJsonObject>() : TSharedPtr<FJsonObject>();
    for (int32 At = 0; Out.IsValid() && At < Items.Num(); ++At)
    {
        Out->SetField(Names[bColor ? 2 : IsTurn(Struct) ? 1 : 0][At], Items[At]);
    }
    return Out;
}

TSharedRef<FJsonObject> StructJsonForEngine(const TSharedPtr<FJsonObject>& Sent, const UScriptStruct* Struct)
{
    const TSharedRef<FJsonObject> Out = MakeShared<FJsonObject>();
    if (!Sent.IsValid())
    {
        return Out;
    }
    // Inside another struct too, where the engine's converter cut the 0-1 channels of a byte colour to 0 or 1.
    FColor Bytes(0, 0, 0, 255);
    if (Struct == TBaseStructure<FColor>::Get() && TryImportNormalizedColor(Sent, Bytes))
    {
        for (const auto& Field : Sent->Values) // the channels sent, and no other
        {
            const FString Name = FString(*Field.Key).ToUpper();
            Out->SetNumberField(Name, Name == TEXT("R") ? Bytes.R : Name == TEXT("G") ? Bytes.G : Name == TEXT("B") ? Bytes.B : Bytes.A);
        }
        return Out;
    }
    for (const auto& Field : Sent->Values)
    {
        const FString Name(*Field.Key);
        const FProperty* Of = nullptr;
        for (TFieldIterator<FProperty> It(Struct); It && !Of; ++It)
        {
            Of = It->GetAuthoredName().Equals(Name, ESearchCase::IgnoreCase) ? *It : nullptr;
        }
        Out->SetField(Name, Of && Field.Value.IsValid() ? ForEngine(Field.Value, Of) : Field.Value);
    }
    return Out;
}
} // namespace Private
} // namespace McpPropertyReflection
