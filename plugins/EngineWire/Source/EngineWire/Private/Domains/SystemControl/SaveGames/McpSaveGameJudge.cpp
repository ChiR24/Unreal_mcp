// Copyright (c) 2025 EngineWire Contributors
//
// audit_save_games (McpSaveGameAudit.h): what was read, judged by rule set save_games, and the findings rendered.

#include "Domains/SystemControl/SaveGames/McpSaveGameAudit.h"

#include "Foundation/Datalog/McpRuleSets.h"
#include "UObject/UnrealType.h"

namespace McpSaveGameAudit
{
namespace
{
FFinding Field(const FRead& Read, const FString& Kind, int32 Class, const FString& Name, int32 Prop)
{
    const FString Subject = Read.Classes[Class] + TEXT(":") + Name;
    if (Kind == TEXT("delegate_field"))
    {
        return {TEXT("classes"), Kind, Subject, TEXT("a delegate is saved as an object path and function name: its binding comes back only if that object resolves"), false};
    }
    if (Kind == TEXT("instanced_object"))
    {
        return {TEXT("classes"), Kind, Subject, TEXT("an instanced subobject is saved as a path under the save object, and loading makes the save object anew under another name: it comes back empty"), true};
    }
    if (Kind == TEXT("actor_reference"))
    {
        const FObjectPropertyBase* Object = CastField<FObjectPropertyBase>(Read.PropOf[Prop]);
        return {TEXT("classes"), Kind, Subject, FString::Printf(TEXT("a %s is saved as its path name: it resolves only to a placed one of that name in a loaded level, never to a spawned one; save an ID or a soft path"),
                                                                *Object->PropertyClass->GetName()), true};
    }
    return {TEXT("classes"), Kind, Read.Classes[Class], TEXT("no number field names a version: a later change to the class cannot tell old saves from new ones"), false};
}

FFinding File(const FRead& Read, const FString& Kind, int32 Save, int32 Broken)
{
    const FString& Slot = Read.Slots[Save];
    if (Kind == TEXT("unreadable_save"))
    {
        return {TEXT("files"), Kind, Slot, TEXT("the file's save header does not read")};
    }
    if (Kind == TEXT("untagged_save"))
    {
        return {TEXT("files"), Kind, Slot, TEXT("the save has no SAVG header: it predates versioned saves and is unlikely to load"), false};
    }
    if (Kind == TEXT("saved_by_newer_engine"))
    {
        return {TEXT("files"), Kind, Slot, FString::Printf(TEXT("saved by %s, newer than this editor"), *Read.SlotEngine[Save]), false};
    }
    if (Kind == TEXT("save_class_missing"))
    {
        return {TEXT("files"), Kind, Slot, FString::Printf(TEXT("it was saved from %s, which no longer exists: LoadGameFromSlot returns nothing"), *Read.SlotClass[Save])};
    }
    return {TEXT("files"), Kind, Slot, FString::Printf(TEXT("it saved a reference to %s, which resolves to nothing now: it loads as empty"), *Read.Broken[Save][Broken])};
}
} // namespace

TArray<FFinding> Judge(const FRead& Read, FString* OutError)
{
    TArray<FFinding> Out;
    McpDatalog::FEngine Rules;
    FString Error;
    if (!McpRuleSets::Run(TEXT("save_games"), Read.Facts, Rules, Error))
    {
        if (OutError)
        {
            *OutError = Error;
        }
        return Out;
    }
    for (const TArray<McpDatalog::FValue>& Row : McpRuleSets::Sorted(Rules, TEXT("finding")))
    {
        const int32 Index = int32(Row[1].Int);
        Out.Add(Row[0].Int == 0 ? Field(Read, Row[4].Text, Index, Row[5].Text, int32(Row[6].Int)) : File(Read, Row[4].Text, Index, int32(Row[3].Int)));
    }
    return Out;
}
} // namespace McpSaveGameAudit
