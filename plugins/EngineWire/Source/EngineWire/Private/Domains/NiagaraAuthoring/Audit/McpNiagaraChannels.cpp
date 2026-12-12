// Copyright (c) 2025 EngineWire Contributors
//
// audit_niagara's data_channels reader (McpNiagaraAudit.h). Each Niagara Data Channel asset under path, with what reads
// and writes it: a system through a Data Channel Read or Write interface (any object in its package, so the emitters'
// scripts too), a Blueprint through the data channel nodes and functions. Everything that references a channel is
// looked at, wherever it lives. Members are read by name, as the data channel types are internal and new in 5.3.

#include "Domains/NiagaraAuthoring/Audit/McpNiagaraAudit.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "EdGraph/EdGraphPin.h"
#include "Engine/Blueprint.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsHeldAssets.h"
#include "K2Node_CallFunction.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "NiagaraDataInterface.h"
#include "NiagaraSystem.h"
#include "UObject/UObjectHash.h"

namespace McpNiagaraAudit
{
namespace
{
constexpr int32 MaxReferencers = 1000;

struct FUse
{
    TArray<FString> Readers;
    TArray<FString> Writers;
};

UObject* ObjectMember(const UObject* Owner, const TCHAR* Name)
{
    const FObjectPropertyBase* Property = FindFProperty<FObjectPropertyBase>(Owner->GetClass(), Name);
    return Property ? Property->GetObjectPropertyValue_InContainer(Owner) : nullptr;
}

struct FChannels
{
    TMap<const UObject*, FUse> Uses;
    TSet<FName> Scanned;

    void Note(const UObject* Channel, const FString& Who, bool bRead, bool bWrite)
    {
        FUse* Use = Channel ? Uses.Find(Channel) : nullptr;
        if (Use && bRead)
        {
            Use->Readers.AddUnique(Who);
        }
        if (Use && bWrite)
        {
            Use->Writers.AddUnique(Who);
        }
    }

    // Every data channel interface in the system's package: its class says read or write, its Channel the asset.
    void ScanSystem(const UNiagaraSystem* System)
    {
        TArray<UObject*> Objects;
        GetObjectsWithPackage(System->GetOutermost(), Objects, MCP_GET_OBJECTS_NESTED);
        for (const UObject* Object : Objects)
        {
            const FString Class = Object && Object->IsA<UNiagaraDataInterface>() ? Object->GetClass()->GetName() : FString();
            const bool bRead = Class.Contains(TEXT("DataChannelRead"));
            const bool bWrite = Class.Contains(TEXT("DataChannelWrite"));
            if (bRead || bWrite)
            {
                Note(ObjectMember(Object, TEXT("Channel")), System->GetPathName(), bRead, bWrite);
            }
        }
    }

    // The data channel nodes keep their asset in DataChannel; a library call names it on its Channel pin. The
    // function's name says which side it is on; a handler lookup can be either, so it counts as both.
    void ScanBlueprint(UBlueprint* Blueprint)
    {
        TArray<UEdGraph*> Graphs;
        Blueprint->GetAllGraphs(Graphs);
        for (const UEdGraph* Graph : Graphs)
        {
            for (const UEdGraphNode* Node : Graph ? Graph->Nodes : TArray<TObjectPtr<UEdGraphNode>>())
            {
                const UK2Node_CallFunction* Call = Cast<UK2Node_CallFunction>(Node);
                const UEdGraphPin* Pin = Call ? Call->FindPin(TEXT("Channel")) : nullptr;
                const UObject* Channel = Node ? ObjectMember(Node, TEXT("DataChannel")) : nullptr;
                Channel = Channel ? Channel : Pin ? Pin->DefaultObject.Get() : nullptr;
                if (!Channel)
                {
                    continue;
                }
                const FString Function = Call ? Call->FunctionReference.GetMemberName().ToString() : Node->GetClass()->GetName();
                const bool bWrite = Function.Contains(TEXT("Write"));
                const bool bRead = !bWrite && (Function.Contains(TEXT("Read")) || Function.Contains(TEXT("Subscribe")) || Function.Contains(TEXT("ElementCount")));
                Note(Channel, Blueprint->GetPathName(), bRead || !bWrite, bWrite || !bRead);
            }
        }
    }

    void Scan(const FAssetData& Asset)
    {
        if (Scanned.Contains(Asset.PackageName))
        {
            return;
        }
        Scanned.Add(Asset.PackageName);
        const FString Class = MCP_ASSET_DATA_GET_CLASS_PATH(Asset);
        if (Class.EndsWith(TEXT("NiagaraSystem")))
        {
            if (const UNiagaraSystem* System = Cast<UNiagaraSystem>(Asset.GetAsset()))
            {
                ScanSystem(System);
            }
        }
        else if (Class.EndsWith(TEXT("Blueprint")))
        {
            if (UBlueprint* Blueprint = Cast<UBlueprint>(Asset.GetAsset()))
            {
                ScanBlueprint(Blueprint);
            }
        }
    }
};

TArray<TSharedPtr<FJsonValue>> Strings(const TArray<FString>& Lines)
{
    TArray<TSharedPtr<FJsonValue>> Out;
    for (const FString& Line : Lines)
    {
        Out.Add(MakeShared<FJsonValueString>(Line));
    }
    return Out;
}
} // namespace

void ReadChannels(const TArray<UNiagaraSystem*>& Systems, FRead& Read, TArray<TSharedPtr<FJsonValue>>& OutChannels)
{
    using McpDatalog::FValue;
    IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
    FARFilter Filter;
    Filter.PackagePaths.Add(FName(*Read.Root));
    Filter.bRecursivePaths = true;
    MCP_AR_FILTER_ADD_CLASS_PATH(Filter, "/Script/Niagara", "NiagaraDataChannelAsset");
    // The channels, and the assets that use them, the caller may see (the path is /Game when omitted): readers, writers
    // and how many were looked at count no other team's.
    TArray<FAssetData> Assets;
    McpHandlerUtils::GetHeldAssets(Registry, Filter, Assets);
    FChannels Channels;
    TArray<const UObject*> Order;
    for (const FAssetData& Asset : Assets)
    {
        if (const UObject* Channel = Asset.GetAsset())
        {
            Channels.Uses.Add(Channel);
            Order.Add(Channel);
        }
    }
    if (Order.Num() == 0)
    {
        return;
    }
    for (const UNiagaraSystem* System : Systems)
    {
        Channels.Scanned.Add(System->GetOutermost()->GetFName());
        Channels.ScanSystem(System);
    }
    for (const UObject* Channel : Order)
    {
        TArray<FName> Referencers;
        Registry.GetReferencers(Channel->GetOutermost()->GetFName(), Referencers);
        for (const FName Package : Referencers)
        {
            TArray<FAssetData> Found;
            if (McpHandlerUtils::HeldPackage(Package.ToString()))
            {
                Registry.GetAssetsByPackageName(Package, Found);
            }
            for (const FAssetData& Asset : Found)
            {
                if (Read.Looked++ < MaxReferencers)
                {
                    Channels.Scan(Asset);
                }
            }
        }
    }
    for (const UObject* Channel : Order)
    {
        const FUse& Use = Channels.Uses[Channel];
        const int32 C = Read.Channels.Add(Channel->GetPathName());
        Read.Readers.Add(Use.Readers);
        Read.Writers.Add(Use.Writers);
        Read.Facts.Add(TEXT("channel"), {FValue::Number(C)});
        for (const FString& Who : Use.Readers)
        {
            Read.Facts.Add(TEXT("reader"), {FValue::Number(C), FValue::Symbol(Who)});
        }
        for (const FString& Who : Use.Writers)
        {
            Read.Facts.Add(TEXT("writer"), {FValue::Number(C), FValue::Symbol(Who)});
        }
        TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("channel"), Channel->GetPathName());
        Row->SetArrayField(TEXT("readers"), Strings(Use.Readers));
        Row->SetArrayField(TEXT("writers"), Strings(Use.Writers));
        OutChannels.Add(MakeShared<FJsonValueObject>(Row));
    }
    Read.Facts.Add(TEXT("looked"), {FValue::Number(Read.Looked)});
    Read.Facts.Add(TEXT("setting"), {FValue::Symbol(TEXT("max_referencers")), FValue::Number(MaxReferencers)});
}

FFinding ChannelFinding(const FRead& Read, const FString& Kind, int32 Index)
{
    if (Kind == TEXT("referencers_truncated"))
    {
        return {TEXT("data_channels"), Kind, Read.Root, FString::Printf(TEXT("%d assets reference these channels; the first %d were read"), Read.Looked, MaxReferencers), false};
    }
    const TArray<FString>& Readers = Read.Readers[Index];
    const TArray<FString>& Writers = Read.Writers[Index];
    const bool bDefect = Readers.Num() + Writers.Num() > 0;
    return {TEXT("data_channels"), Kind, Read.Channels[Index], bDefect
        ? FString::Printf(TEXT("%s %s it, and no system or Blueprint %s it (C++ game code is not seen)"), *FString::Join(Readers.Num() > 0 ? Readers : Writers, TEXT(", ")),
                          Readers.Num() > 0 ? TEXT("reads") : TEXT("writes"), Readers.Num() > 0 ? TEXT("writes") : TEXT("reads"))
        : FString(TEXT("no system or Blueprint reads or writes it")), bDefect};
}
} // namespace McpNiagaraAudit
