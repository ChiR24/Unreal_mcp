// Copyright (c) 2025 EngineWire Contributors
//
// audit_save_games' class reader (McpSaveGameAudit.h): a SaveGame class's own fields and every type they reach through
// containers and structs, exported as facts; rule set save_games walks them as a slot writes them (all but transient
// fields) and judges each.

#include "Domains/SystemControl/SaveGames/McpSaveGameAudit.h"

#include "Components/ActorComponent.h"
#include "GameFramework/Actor.h"
#include "GameFramework/SaveGame.h"
#include "UObject/UnrealType.h"

namespace McpSaveGameAudit
{
namespace
{
int32 Export(const FProperty* Property, FRead& Read);

const TCHAR* KindOf(const FProperty* Property)
{
    if (Property->IsA<FArrayProperty>()) return TEXT("array");
    if (Property->IsA<FSetProperty>()) return TEXT("set");
    if (Property->IsA<FMapProperty>()) return TEXT("map");
    if (Property->IsA<FStructProperty>()) return TEXT("struct");
    if (Property->IsA<FDelegateProperty>() || Property->IsA<FMulticastDelegateProperty>()) return TEXT("delegate");
    const FObjectPropertyBase* Object = CastField<FObjectPropertyBase>(Property);
    return Object && !Property->IsA<FSoftObjectProperty>() && Object->PropertyClass ? TEXT("object") : TEXT("other");
}

int32 ExportStruct(const UStruct* Struct, FRead& Read)
{
    using McpDatalog::FValue;
    if (const int32* Known = Read.Structs.Find(Struct))
    {
        return *Known;
    }
    const int32 Id = Read.Structs.Add(Struct, Read.Structs.Num());
    int32 K = 0;
    for (TFieldIterator<FProperty> It(Struct); It; ++It)
    {
        Read.Facts.Add(TEXT("member"), {FValue::Number(Id), FValue::Number(K++), FValue::Number(Export(*It, Read))});
    }
    return Id;
}

int32 Export(const FProperty* Property, FRead& Read)
{
    using McpDatalog::FValue;
    if (const int32* Known = Read.Props.Find(Property))
    {
        return *Known;
    }
    const int32 Id = Read.PropOf.Add(Property);
    Read.Props.Add(Property, Id);
    const auto N = [](int64 V) { return FValue::Number(V); };
    const TCHAR* Kind = KindOf(Property);
    Read.Facts.Add(TEXT("prop"), {N(Id), FValue::Symbol(Property->GetName()), FValue::Symbol(Kind), N(Property->HasAnyPropertyFlags(CPF_Transient))});
    if (Property->IsA<FNumericProperty>())
    {
        Read.Facts.Add(TEXT("numeric"), {N(Id)});
    }
    if (const FArrayProperty* Array = CastField<FArrayProperty>(Property))
    {
        Read.Facts.Add(TEXT("inner"), {N(Id), N(0), N(Export(Array->Inner, Read))});
    }
    else if (const FSetProperty* Set = CastField<FSetProperty>(Property))
    {
        Read.Facts.Add(TEXT("inner"), {N(Id), N(0), N(Export(Set->ElementProp, Read))});
    }
    else if (const FMapProperty* Map = CastField<FMapProperty>(Property))
    {
        Read.Facts.Add(TEXT("inner"), {N(Id), N(0), N(Export(Map->KeyProp, Read))});
        Read.Facts.Add(TEXT("inner"), {N(Id), N(1), N(Export(Map->ValueProp, Read))});
    }
    else if (const FStructProperty* Struct = CastField<FStructProperty>(Property))
    {
        Read.Facts.Add(TEXT("struct_of"), {N(Id), N(ExportStruct(Struct->Struct, Read))});
    }
    else if (FCString::Strcmp(Kind, TEXT("object")) == 0)
    {
        const UClass* Class = CastField<FObjectPropertyBase>(Property)->PropertyClass;
        Read.Facts.Add(TEXT("object"), {N(Id), N(Property->HasAnyPropertyFlags(CPF_InstancedReference | CPF_PersistentInstance)),
                                        N(Class->IsChildOf(AActor::StaticClass()) || Class->IsChildOf(UActorComponent::StaticClass()))});
    }
    return Id;
}
} // namespace

void ReadClass(const UClass& Class, FRead& Read)
{
    using McpDatalog::FValue;
    const int32 C = Read.Classes.Add(Class.GetPathName());
    Read.Facts.Add(TEXT("class"), {FValue::Number(C)});
    int32 K = 0;
    for (TFieldIterator<FProperty> It(&Class); It; ++It)
    {
        if (It->GetOwnerClass() && !It->GetOwnerClass()->IsChildOf(USaveGame::StaticClass()))
        {
            continue; // UObject's own
        }
        Read.Facts.Add(TEXT("top"), {FValue::Number(C), FValue::Number(K++), FValue::Number(Export(*It, Read))});
    }
}
} // namespace McpSaveGameAudit
