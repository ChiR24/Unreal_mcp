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
    if (Inner && Value->Type == EJson::Object)
    {
        return MakeShared<FJsonValueObject>(StructJsonForEngine(Value->AsObject(), Inner->Struct));
    }
    const TArray<TSharedPtr<FJsonValue>> Items = Value->Type == EJson::Array ? Value->AsArray() : TArray<TSharedPtr<FJsonValue>>();
    if (Inner && Items.Num() == 3 && (IsPlace(Inner->Struct) || IsTurn(Inner->Struct)))
    {
        const TSharedRef<FJsonObject> Named = MakeShared<FJsonObject>();
        const bool bTurn = IsTurn(Inner->Struct);
        Named->SetField(bTurn ? TEXT("Pitch") : TEXT("X"), Items[0]);
        Named->SetField(bTurn ? TEXT("Yaw") : TEXT("Y"), Items[1]);
        Named->SetField(bTurn ? TEXT("Roll") : TEXT("Z"), Items[2]);
        return MakeShared<FJsonValueObject>(Named);
    }
    if (List && Value->Type == EJson::Array)
    {
        TArray<TSharedPtr<FJsonValue>> Each;
        for (const TSharedPtr<FJsonValue>& Item : Items)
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

TSharedRef<FJsonObject> StructJsonForEngine(const TSharedPtr<FJsonObject>& Sent, const UScriptStruct* Struct)
{
    const TSharedRef<FJsonObject> Out = MakeShared<FJsonObject>();
    if (!Sent.IsValid())
    {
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
