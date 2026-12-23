// McpMissingReferences.cpp — see the header. Reflection only: no Asset Registry query, so a compile is judged on the
// Blueprint in memory, before any save has updated the registry's dependency lists.

#include "Safety/McpMissingReferences.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Safety/McpSafeOperationsAssetSave.h"
#include "Safety/McpSafeOperationsLog.h"

#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraphSchema_K2.h"
#include "Misc/PackageName.h"
#include "UObject/SoftObjectPtr.h"
#include "UObject/UObjectHash.h"
#include "UObject/UnrealType.h"

namespace McpMissingRefs
{
// Each reference found is counted; the first ten are logged by name and the rest as one count line.
constexpr int32 MaxWarnings = 10;

// FMcpCheckReferencesAfterSaves: how many are alive, and the packages whose check waits for the last of them.
int32 SavesHeld = 0;
TArray<TWeakObjectPtr<UPackage>> SavedMeanwhile;

// Content a project or plugin mounts: not native classes, scratch memory or the transient package.
bool Judged(const FString& Package)
{
    return !Package.IsEmpty() && !Package.StartsWith(TEXT("/Script/")) && !Package.StartsWith(TEXT("/Temp/")) &&
           !Package.StartsWith(TEXT("/Memory/")) && !Package.StartsWith(TEXT("/Engine/Transient"));
}

// Whether a value of this kind can hold a reference: a list of numbers, names or texts is not read item by item.
bool Refers(const FProperty* Property)
{
    return CastField<FObjectPropertyBase>(Property) || CastField<FStructProperty>(Property) || CastField<FArrayProperty>(Property) ||
           CastField<FSetProperty>(Property) || CastField<FMapProperty>(Property);
}

// Every compile and every save is followed by a walk over all a package holds, thousands of nodes for a grown Blueprint. So
// where a value stands (FHolder) is put into words only once something is wrong with it, and the disk is asked about a
// package once: the nodes name the same few classes over and over.
struct FWalk
{
    using FHolder = TFunctionRef<FString()>;
    const UPackage* Self = nullptr;
    EMcpMissingReferenceCheck Check = EMcpMissingReferenceCheck::Compile;
    TArray<TPair<FString, FString>> Found; // what is wrong with the path, what holds it
    TMap<FString, bool> OnDisk;            // by package name: whether it has a file
    TSet<const UPackage*> Kept;            // loaded packages a hard reference may point into

    void Soft(const FSoftObjectPath& Path, FHolder Holder)
    {
        const FString Package = Path.GetLongPackageName();
        if (Path.IsNull() || !Judged(Package))
        {
            return;
        }
        const bool* Known = OnDisk.Find(Package);
        if (Known ? *Known : OnDisk.Add(Package, FPackageName::DoesPackageExist(Package)))
        {
            return;
        }
        if (!FindPackage(nullptr, *Package))
        {
            Found.AddUnique(TPair<FString, FString>(FString::Printf(TEXT("%s, which is not an asset in this project"), *Path.ToString()), Holder()));
        }
        else if (Check == EMcpMissingReferenceCheck::Save)
        {
            Found.AddUnique(TPair<FString, FString>(FString::Printf(TEXT("%s, which exists only in memory (never saved)"), *Path.ToString()), Holder()));
        }
    }

    // A hard reference resolves while its object is loaded; one into a package never saved is gone after a restart.
    void Hard(const UObject* Object, FHolder Holder)
    {
        const UPackage* Package = Object ? Object->GetOutermost() : nullptr;
        if (Check != EMcpMissingReferenceCheck::Save || !Package || Package == Self || Kept.Contains(Package))
        {
            return;
        }
        if (Package == GetTransientPackage() || Package->HasAnyPackageFlags(PKG_PlayInEditor | PKG_CompiledIn) ||
            !Judged(Package->GetName()) || McpSafeOperations::McpPackageHasBackingFile(Package->GetName()))
        {
            Kept.Add(Package);
            return;
        }
        Found.AddUnique(TPair<FString, FString>(FString::Printf(TEXT("%s, which exists only in memory (never saved)"), *Object->GetPathName()), Holder()));
    }

    // Values held by value end (a struct, list, map or set holds no cycle), so every level of them is walked.
    void Walk(const FProperty* Property, const void* Memory, FHolder Holder)
    {
        if (Property->HasAnyPropertyFlags(CPF_Transient | CPF_Deprecated))
        {
            return;
        }
        if (CastField<FSoftObjectProperty>(Property))
        {
            Soft(static_cast<const FSoftObjectPtr*>(Memory)->ToSoftObjectPath(), Holder);
        }
        else if (const FObjectProperty* Reference = CastField<FObjectProperty>(Property))
        {
            Hard(Reference->GetObjectPropertyValue(Memory), Holder);
        }
        else if (const FStructProperty* Struct = CastField<FStructProperty>(Property))
        {
            if (Struct->Struct->IsChildOf(TBaseStructure<FSoftObjectPath>::Get()))
            {
                Soft(*static_cast<const FSoftObjectPath*>(Memory), Holder);
                return;
            }
            for (TFieldIterator<FProperty> It(Struct->Struct); It; ++It)
            {
                Walk(*It, It->ContainerPtrToValuePtr<void>(Memory), [&]() { return Holder() + TEXT(".") + It->GetName(); });
            }
        }
        else if (const FArrayProperty* Array = CastField<FArrayProperty>(Property))
        {
            FScriptArrayHelper Helper(Array, Memory);
            for (int32 Index = 0; Index < Helper.Num() && Refers(Array->Inner); ++Index)
            {
                Walk(Array->Inner, Helper.GetRawPtr(Index), [&]() { return FString::Printf(TEXT("%s[%d]"), *Holder(), Index); });
            }
        }
        else if (const FSetProperty* Set = CastField<FSetProperty>(Property))
        {
            FScriptSetHelper Helper(Set, Memory);
            for (int32 Index = 0, Seen = 0; Seen < Helper.Num() && Refers(Set->ElementProp); ++Index)
            {
                if (Helper.IsValidIndex(Index))
                {
                    Walk(Set->ElementProp, Helper.GetElementPtr(Index), [&]() { return FString::Printf(TEXT("%s{%d}"), *Holder(), Seen); });
                    ++Seen;
                }
            }
        }
        else if (const FMapProperty* Map = CastField<FMapProperty>(Property))
        {
            FScriptMapHelper Helper(Map, Memory);
            for (int32 Index = 0, Seen = 0; Seen < Helper.Num() && (Refers(Map->KeyProp) || Refers(Map->ValueProp)); ++Index)
            {
                if (Helper.IsValidIndex(Index))
                {
                    Walk(Map->KeyProp, Helper.GetKeyPtr(Index), [&]() { return FString::Printf(TEXT("%s{%d}.Key"), *Holder(), Seen); });
                    Walk(Map->ValueProp, Helper.GetValuePtr(Index), [&]() { return FString::Printf(TEXT("%s{%d}.Value"), *Holder(), Seen); });
                    ++Seen;
                }
            }
        }
    }

    // An object or class pin's default: a hard object, else a path the node resolves when it runs.
    void Pins(const UEdGraphNode* Node)
    {
        const UEdGraph* Graph = Node->GetGraph();
        for (const UEdGraphPin* Pin : Node->Pins)
        {
            const FName Category = Pin ? Pin->PinType.PinCategory : NAME_None;
            if (Category != UEdGraphSchema_K2::PC_Object && Category != UEdGraphSchema_K2::PC_Class &&
                Category != UEdGraphSchema_K2::PC_SoftObject && Category != UEdGraphSchema_K2::PC_SoftClass)
            {
                continue;
            }
            const auto Holder = [&]() { return FString::Printf(TEXT("%s graph, node %s, pin %s"), Graph ? *Graph->GetName() : TEXT("?"),
                *Node->GetNodeTitle(ENodeTitleType::ListView).ToString(), *Pin->PinName.ToString()); };
            if (Pin->DefaultObject)
            {
                Hard(Pin->DefaultObject, Holder);
            }
            else if (Pin->DefaultValue.StartsWith(TEXT("/")) && FPackageName::IsValidObjectPath(Pin->DefaultValue))
            {
                Soft(FSoftObjectPath(Pin->DefaultValue), Holder);
            }
        }
    }
};
} // namespace McpMissingRefs

void McpWarnMissingReferences(UObject* Asset, EMcpMissingReferenceCheck Check)
{
    UPackage* Package = Asset ? Asset->GetOutermost() : nullptr;
    if (!Package || !McpMissingRefs::Judged(Package->GetName()))
    {
        return;
    }
    if (Check == EMcpMissingReferenceCheck::Save && McpMissingRefs::SavesHeld > 0)
    {
        McpMissingRefs::SavedMeanwhile.AddUnique(Package);
        return;
    }
    McpMissingRefs::FWalk Walk;
    Walk.Self = Package;
    Walk.Check = Check;
    // Class default objects too (before 5.8 they were left out by default): a Blueprint's variable defaults live on
    // its generated class's default object.
    ForEachObjectWithPackage(Package, [&Walk](UObject* Object)
    {
        for (TFieldIterator<FProperty> It(Object->GetClass()); It; ++It)
        {
            Walk.Walk(*It, It->ContainerPtrToValuePtr<void>(Object), [&]() { return Object->GetName() + TEXT(".") + It->GetName(); });
        }
        if (const UEdGraphNode* Node = Cast<UEdGraphNode>(Object))
        {
            Walk.Pins(Node);
        }
        return true;
    }, MCP_GET_OBJECTS_NESTED, RF_NoFlags);
    const FString Name = Package->GetName();
    for (int32 Index = 0; Index < FMath::Min(Walk.Found.Num(), McpMissingRefs::MaxWarnings); ++Index)
    {
        UE_LOG(LogMcpSafeOperations, Warning, TEXT("%s refers to %s (held by %s): it loads as nothing at runtime. Point it "
            "at an asset that exists (search for it by name) or clear it, and save what it should point at."),
            *Name, *Walk.Found[Index].Key, *Walk.Found[Index].Value);
    }
    if (Walk.Found.Num() > McpMissingRefs::MaxWarnings)
    {
        UE_LOG(LogMcpSafeOperations, Warning, TEXT("%s holds %d more references like these."), *Name,
            Walk.Found.Num() - McpMissingRefs::MaxWarnings);
    }
}

FMcpCheckReferencesAfterSaves::FMcpCheckReferencesAfterSaves()
{
    ++McpMissingRefs::SavesHeld;
}

FMcpCheckReferencesAfterSaves::~FMcpCheckReferencesAfterSaves()
{
    if (--McpMissingRefs::SavesHeld > 0)
    {
        return;
    }
    const TArray<TWeakObjectPtr<UPackage>> Saved = MoveTemp(McpMissingRefs::SavedMeanwhile);
    McpMissingRefs::SavedMeanwhile.Reset();
    for (const TWeakObjectPtr<UPackage>& Package : Saved)
    {
        if (UPackage* Live = Package.Get())
        {
            McpWarnMissingReferences(Live, EMcpMissingReferenceCheck::Save);
        }
    }
}
