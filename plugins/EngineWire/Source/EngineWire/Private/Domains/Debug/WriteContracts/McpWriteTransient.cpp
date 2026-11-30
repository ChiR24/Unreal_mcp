// Copyright (c) 2025 EngineWire Contributors
//
// A transient property (a Blueprint's compile Status, a cache, a preview) is the editor's state about an object, not
// what a call wrote into it: it is never saved, and it moves with things no request names (a compile warning turns
// BS_UpToDate into BS_UpToDateWithWarnings). The miner leaves such values out of what it reads, whatever run recorded
// them, by asking the live class layout: a value is transient when any property on its path is. An identity (a GUID such
// as ActorGuid) is left out the same way: it is minted, not written, and its parts tick with the clock.

#include "Domains/Debug/WriteContracts/McpWriteMineParts.h"

#include "Misc/ScopeLock.h"
#include "UObject/GarbageCollection.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"

namespace McpWriteContracts::Mining
{
namespace
{
bool Walk(const UStruct* Struct, const FString& Sub)
{
    TArray<FString> Segments;
    Sub.ParseIntoArray(Segments, TEXT("."));
    for (const FString& Segment : Segments)
    {
        int32 Bracket = INDEX_NONE;
        const int32 End = Segment.FindChar(TEXT('['), Bracket) ? Bracket : Segment.EndsWith(TEXT("#")) ? Segment.Len() - 1 : Segment.Len();
        const FString Name = Segment.Left(End);
        const FProperty* Property = Struct && !Name.StartsWith(TEXT("@")) ? FindFProperty<FProperty>(Struct, *Name) : nullptr;
        if (!Property) return false;
        if (Property->HasAnyPropertyFlags(CPF_Transient)) return true;
        if (const FArrayProperty* Array = CastField<FArrayProperty>(Property)) Property = Array->Inner;
        const FStructProperty* Inner = CastField<FStructProperty>(Property);
        if (Inner && Inner->Struct == TBaseStructure<FGuid>::Get()) return true;
        if (Inner) Struct = Inner->Struct;
        else if (const FObjectPropertyBase* Object = CastField<FObjectPropertyBase>(Property)) Struct = Object->PropertyClass;
        else Struct = nullptr;
    }
    return false;
}
} // namespace

bool IsTransientState(const FString& ClassKey, const FString& Sub)
{
    static FCriticalSection Mutex;
    static TMap<FString, TWeakObjectPtr<const UStruct>> Classes;
    static TMap<FString, bool> Known;
    const FString Id = ClassKey + TEXT("|") + Sub;
    FScopeLock Lock(&Mutex);
    if (const bool* Found = Known.Find(Id)) return *Found;
    FGCScopeGuard NoCollection; // the mine runs off the game thread: no class may go while its layout is read
    TWeakObjectPtr<const UStruct>* Class = Classes.Find(ClassKey);
    if (!Class)
    {
        FString Path = ClassKey;
        int32 Hash = INDEX_NONE;
        if (Path.FindChar(TEXT('#'), Hash)) Path.LeftInline(Hash); // the traces key a layout as Class#hash
        Class = &Classes.Add(ClassKey, Cast<UStruct>(StaticFindObject(UStruct::StaticClass(), nullptr, *Path)));
    }
    return Known.Add(Id, Walk(Class->Get(), Sub));
}

void DropTransient(const FString& ClassKey, FFlat& Values)
{
    for (auto It = Values.CreateIterator(); It; ++It)
    {
        if (IsTransientState(ClassKey, It.Key())) It.RemoveCurrent();
    }
}
} // namespace McpWriteContracts::Mining
