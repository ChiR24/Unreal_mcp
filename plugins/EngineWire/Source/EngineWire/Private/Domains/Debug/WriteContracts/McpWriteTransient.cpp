// Copyright (c) 2025 EngineWire Contributors
//
// A transient property (a Blueprint's compile Status, a cache, a preview) is the editor's state about an object, not
// what a call wrote into it: it is never saved, and it moves with things no request names (a compile warning turns
// BS_UpToDate into BS_UpToDateWithWarnings). The miner leaves such values out of what it reads, whatever run recorded
// them, by asking the live class layout: a value is transient when any property on its path is. An identity (a GUID such
// as ActorGuid) is left out the same way: it is minted, not written, and its parts tick with the clock.
//
// The live classes also give the default of a value inside an object the walk reached through a reference (a widget's
// parent panel, its child text, a graph's node): a trace stores the named object's class defaults only, and a value of
// the parent panel read against the widget's own class default object is never at its default, though no call moved it.

#include "Domains/Debug/WriteContracts/Mining/McpWriteMineParts.h"

#include "Misc/ScopeLock.h"
#include "UObject/GarbageCollection.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectIterator.h"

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
        if (Path.FindChar(TEXT('#'), Hash)) Path.LeftInline(Hash); // the traces key a layout as Archetype#hash
        // An object's key names its archetype (a class default object, a component template), whose class is the layout;
        // an inner object's names its class itself.
        const UObject* Found = StaticFindObject(UObject::StaticClass(), nullptr, *Path);
        const UStruct* Layout = Cast<UStruct>(Found);
        Class = &Classes.Add(ClassKey, Layout ? Layout : Found ? Found->GetClass() : nullptr);
    }
    return Known.Add(Id, Walk(Class->Get(), Sub));
}

namespace
{
// A class by the short name the walk records at @class (the runtime class, which a property's declared class may be a
// base of: a material's EditorOnlyData is declared as the interface's and is a UMaterialEditorOnlyData).
FString ClassPathNamed(const FString& ClassName)
{
    static FCriticalSection Mutex;
    static TMap<FString, FString> Paths;
    FScopeLock Lock(&Mutex);
    if (const FString* Found = Paths.Find(ClassName)) return *Found;
    FGCScopeGuard NoCollection;
#if MCP_HAS_FIND_FIRST_OBJECT
    const UClass* Class = FindFirstObject<UClass>(*ClassName, EFindFirstObjectOptions::NativeFirst);
#else
    const UClass* Class = nullptr; // the first so named, a native one before any other, as NativeFirst finds it
    for (TObjectIterator<UClass> It; It; ++It)
    {
        if (It->GetName() != ClassName || (Class && !It->HasAnyClassFlags(CLASS_Native))) continue;
        Class = *It;
        if (Class->HasAnyClassFlags(CLASS_Native)) break;
    }
#endif
    return Paths.Add(ClassName, Class ? Class->GetPathName() : FString());
}

// A native class's default object, by its short name. A Blueprint class has none here: its default object is itself
// what the calls write (a widget Blueprint's CDO), and it changes with each compile.
const TSharedPtr<FJsonValue>* NativeDefault(const FString& ClassName, const FString& Sub)
{
    static FCriticalSection Mutex;
    static TMap<FString, FFlat> Defaults;
    const FString Path = ClassPathNamed(ClassName);
    FScopeLock Lock(&Mutex);
    const FFlat* Found = Defaults.Find(ClassName);
    if (!Found)
    {
        FGCScopeGuard NoCollection;
        const UClass* Class = Path.IsEmpty() ? nullptr : FindObject<UClass>(nullptr, *Path);
        UObject* Default = Class && Class->HasAnyClassFlags(CLASS_Native) ? Class->GetDefaultObject(false) : nullptr;
        FFlat Flat;
        FlattenObject(Default, Flat);
        Found = &Defaults.Add(ClassName, MoveTemp(Flat));
    }
    return Found->Find(Sub);
}
} // namespace

bool InsideInner(const FStoredSample& Sample, const FString& Key, const FString& Sub)
{
    for (int32 Dot = Sub.Len() - 1; Dot > 0; --Dot)
    {
        if (Sub[Dot] == TEXT('.') && Sample.Get(Key + TEXT("/") + Sub.Left(Dot) + TEXT(".@class"))) return true;
    }
    return false;
}

const TSharedPtr<FJsonValue>* InnerDefault(const FStoredSample& Sample, const FString& Key, const FString& Sub)
{
    for (int32 Dot = Sub.Len() - 1; Dot > 0; --Dot)
    {
        if (Sub[Dot] != TEXT('.')) continue;
        const TSharedPtr<FJsonValue>* Class = Sample.Get(Key + TEXT("/") + Sub.Left(Dot) + TEXT(".@class"));
        if (Class && Class->IsValid() && (*Class)->Type == EJson::String) return NativeDefault((*Class)->AsString(), Sub.Mid(Dot + 1));
    }
    return nullptr;
}

// A value is transient by the root's layout, or by the runtime class of any object on its path (Values records each at
// <prefix>.@class): a GUID under a material input's expression is found only through the expression's own class.
void DropTransient(const FString& ClassKey, FFlat& Values, const FFlat* Defaults)
{
    TMap<FString, FString> Inner; // object prefix -> its class path; a trace leaves a class at its default out of Values
    for (const FFlat* Flat : {Defaults, static_cast<const FFlat*>(&Values)})
    {
        if (!Flat) continue;
        for (const auto& Pair : *Flat)
        {
            FString Name;
            if (Pair.Key.EndsWith(TEXT(".@class")) && Pair.Value.IsValid() && Pair.Value->TryGetString(Name))
            {
                Inner.Add(Pair.Key.LeftChop(7), ClassPathNamed(Name));
            }
        }
    }
    // A Blueprint's generated class may be gone by the time of a mine (a test deletes its asset); its default object
    // (CDO, read by the observer) still has the layout of the class it derives from, which the Blueprint names.
    FString* Generated = Inner.Find(TEXT("CDO"));
    for (const FFlat* Flat : {static_cast<const FFlat*>(&Values), Defaults})
    {
        const TSharedPtr<FJsonValue>* Parent = Flat ? Flat->Find(TEXT("ParentClass")) : nullptr;
        FString Path;
        if (Generated && Generated->IsEmpty() && Parent && Parent->IsValid() && (*Parent)->TryGetString(Path)) *Generated = Path;
    }
    for (auto It = Values.CreateIterator(); It; ++It)
    {
        bool bTransient = IsTransientState(ClassKey, It.Key());
        for (int32 Dot = It.Key().Len() - 1; Dot > 0 && !bTransient && Inner.Num() > 0; --Dot)
        {
            const FString* Class = It.Key()[Dot] == TEXT('.') ? Inner.Find(It.Key().Left(Dot)) : nullptr;
            bTransient = Class && !Class->IsEmpty() && IsTransientState(*Class, It.Key().Mid(Dot + 1));
        }
        if (bTransient) It.RemoveCurrent();
    }
}
} // namespace McpWriteContracts::Mining
