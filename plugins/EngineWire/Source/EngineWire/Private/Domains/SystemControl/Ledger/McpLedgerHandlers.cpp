// Copyright (c) 2025 EngineWire Contributors

#include "Domains/SystemControl/Ledger/McpLedgerHandlers.h"

#include "EngineWireSubsystem.h"
#include "MCP/Gateway/McpNativeGatewayCanonicalJson.h"
#include "MCP/Ledger/McpReceiptLedger.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace McpLedgerHandlers
{
namespace
{
TArray<TSharedPtr<FJsonValue>> HexArray(const TArray<FBlake3Hash>& Hashes)
{
    TArray<TSharedPtr<FJsonValue>> Out;
    for (const FBlake3Hash& Hash : Hashes)
    {
        Out.Add(MakeShared<FJsonValueString>(McpMerkle::ToHex(Hash)));
    }
    return Out;
}

TSharedPtr<FJsonObject> EntryJson(const FMcpLedgerCheck& Check, int32 Index, const FString& Text)
{
    TSharedPtr<FJsonObject> Entry;
    if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Entry) || !Entry.IsValid())
    {
        Entry = MakeShared<FJsonObject>();
        Entry->SetStringField(TEXT("unreadable"), Text.Left(200));
    }
    if (Check.Torn.Contains(Index))
    {
        Entry->SetBoolField(TEXT("torn"), true); // a write the disk cut short, kept as the tree took it in
    }
    Entry->SetNumberField(TEXT("position"), Index);
    Entry->SetStringField(TEXT("leaf"), McpMerkle::ToHex(Check.Leaves[Index]));
    return Entry;
}

TSharedPtr<FJsonObject> Summary(const FMcpLedgerCheck& Check)
{
    TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    Out->SetStringField(TEXT("path"), Check.Path);
    Out->SetNumberField(TEXT("size"), static_cast<double>(Check.Size));
    Out->SetStringField(TEXT("root"), Check.Root);
    Out->SetNumberField(TEXT("liveSize"), static_cast<double>(Check.LiveSize));
    Out->SetStringField(TEXT("liveRoot"), Check.LiveRoot);
    Out->SetBoolField(TEXT("valid"), Check.bValid);
    if (!Check.Torn.IsEmpty())
    {
        // Entries a full disk cut short before the ledger took such writes back off: the tree holds them as the bytes
        // that reached the disk, so they still check, but they are not whole entries.
        TArray<TSharedPtr<FJsonValue>> Torn;
        for (const int64 Index : Check.Torn)
        {
            Torn.Add(MakeShared<FJsonValueNumber>(static_cast<double>(Index)));
        }
        Out->SetArrayField(TEXT("tornEntries"), Torn);
    }
    if (!Check.bValid)
    {
        if (Check.FirstBadIndex >= 0)
        {
            Out->SetNumberField(TEXT("firstBadIndex"), static_cast<double>(Check.FirstBadIndex));
        }
        Out->SetStringField(TEXT("problem"), Check.Problem);
    }
    return Out;
}

// A filter's value as an entry's canonical JSON writes it, without its quotes (empty for no filter).
FString Escaped(const FString& Value)
{
    FString Json;
    TSharedPtr<FJsonObject> Wrapped = MakeShared<FJsonObject>();
    Wrapped->SetStringField(TEXT("v"), Value);
    if (Value.IsEmpty() || !McpCanonicalJsonObject(Wrapped, Json))
    {
        return FString();
    }
    return Json.Mid(6, Json.Len() - 8); // {"v":"...."}
}

bool ReadCount(const TSharedPtr<FJsonObject>& Payload, const TCHAR* Field, int64& Out)
{
    double Value = 0;
    if (!Payload.IsValid() || !Payload->TryGetNumberField(Field, Value))
    {
        return false;
    }
    Out = static_cast<int64>(Value);
    return true;
}
}

bool HandleVerify(UEngineWireSubsystem& Subsystem, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    const FMcpLedgerCheck Check = FMcpReceiptLedger::Get().Check();
    TSharedPtr<FJsonObject> Out = Summary(Check);
    int64 AnchorSize = 0;
    FString AnchorRoot;
    const bool bAnchor = ReadCount(Payload, TEXT("anchorSize"), AnchorSize);
    Payload->TryGetStringField(TEXT("anchorRoot"), AnchorRoot);
    FBlake3Hash AnchorHash;
    if (bAnchor != !AnchorRoot.IsEmpty() || (bAnchor && !McpMerkle::FromHex(AnchorRoot, AnchorHash)))
    {
        Subsystem.SendAutomationError(Socket, RequestId, TEXT("anchorSize and anchorRoot go together: a size the ledger had and the 64-hex-digit root a receipt gave for it."), TEXT("INVALID_ARGUMENT"));
        return true;
    }
    FString Message = Check.bValid
        ? FString::Printf(TEXT("The ledger holds %lld entries and reads intact (root %s)."), Check.Size, *Check.Root.Left(16))
        : FString::Printf(TEXT("The ledger was tampered with: %s."), *Check.Problem);
    if (bAnchor)
    {
        // The anchor was a head the ledger once had: the first AnchorSize entries on disk must still give its root.
        TSharedPtr<FJsonObject> Anchor = MakeShared<FJsonObject>();
        Anchor->SetNumberField(TEXT("size"), static_cast<double>(AnchorSize));
        Anchor->SetStringField(TEXT("root"), AnchorRoot.ToLower());
        const bool bInRange = AnchorSize > 0 && AnchorSize <= Check.Size;
        bool bConsistent = false;
        if (bInRange)
        {
            const TArray<FBlake3Hash> Proof = McpMerkle::ConsistencyProof(Check.Leaves, AnchorSize);
            FBlake3Hash NewRoot;
            McpMerkle::FromHex(Check.Root, NewRoot);
            bConsistent = McpMerkle::VerifyConsistency(AnchorSize, Check.Size, AnchorHash, NewRoot, Proof);
            Anchor->SetArrayField(TEXT("proof"), HexArray(Proof));
        }
        Anchor->SetBoolField(TEXT("consistent"), bConsistent);
        Out->SetObjectField(TEXT("anchor"), Anchor);
        Message += bConsistent
            ? FString::Printf(TEXT(" The anchor (%lld entries) is a prefix of it: nothing before it changed."), AnchorSize)
            : (bInRange ? FString::Printf(TEXT(" The anchor (%lld entries) is NOT a prefix of it: entries it covered were changed."), AnchorSize)
                        : FString::Printf(TEXT(" The anchor names %lld entries but the ledger holds %lld: entries it covered are gone."), AnchorSize, Check.Size));
        if (!bConsistent)
        {
            Out->SetBoolField(TEXT("valid"), false);
        }
    }
    Subsystem.SendAutomationResponse(Socket, RequestId, true, Message, Out);
    return true;
}

bool HandleProve(UEngineWireSubsystem& Subsystem, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    const FMcpLedgerCheck Check = FMcpReceiptLedger::Get().Check();
    int64 Index = -1, FromSize = 0;
    const bool bIndex = ReadCount(Payload, TEXT("index"), Index);
    const bool bFrom = ReadCount(Payload, TEXT("fromSize"), FromSize);
    if ((bIndex && (Index < 0 || Index >= Check.Size)) || (bFrom && (FromSize < 1 || FromSize > Check.Size)))
    {
        Subsystem.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("The ledger holds %lld entries: index runs 0 to %lld and fromSize 1 to %lld."),
            Check.Size, Check.Size - 1, Check.Size), TEXT("OUT_OF_RANGE"));
        return true;
    }
    TSharedPtr<FJsonObject> Out = Summary(Check);
    FString Message = FString::Printf(TEXT("Proofs against the head of %lld entries (root %s)."), Check.Size, *Check.Root.Left(16));
    if (bIndex)
    {
        Out->SetObjectField(TEXT("entry"), EntryJson(Check, static_cast<int32>(Index), Check.Json(static_cast<int32>(Index))));
        Out->SetArrayField(TEXT("inclusion"), HexArray(McpMerkle::InclusionProof(Check.Leaves, Index)));
        Message += FString::Printf(TEXT(" Inclusion of entry %lld: leaf, then each sibling hash up to the root."), Index);
    }
    if (bFrom)
    {
        Out->SetNumberField(TEXT("fromSize"), static_cast<double>(FromSize));
        Out->SetStringField(TEXT("fromRoot"), McpMerkle::ToHex(McpMerkle::Root(TConstArrayView<FBlake3Hash>(Check.Leaves.GetData(), FromSize))));
        Out->SetArrayField(TEXT("consistency"), HexArray(McpMerkle::ConsistencyProof(Check.Leaves, FromSize)));
        Message += FString::Printf(TEXT(" Consistency from %lld entries."), FromSize);
    }
    Subsystem.SendAutomationResponse(Socket, RequestId, true, Message, Out);
    return true;
}

bool HandleRead(UEngineWireSubsystem& Subsystem, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    const FMcpLedgerCheck Check = FMcpReceiptLedger::Get().Check();
    int64 Offset = 0, Limit = 50;
    ReadCount(Payload, TEXT("offset"), Offset);
    ReadCount(Payload, TEXT("limit"), Limit);
    FString Capability, Principal, Status;
    Payload->TryGetStringField(TEXT("capability"), Capability);
    Payload->TryGetStringField(TEXT("principal"), Principal);
    Payload->TryGetStringField(TEXT("status"), Status);
    TArray<TSharedPtr<FJsonValue>> Entries;
    int64 Matched = 0;
    const TArray<FString> Needles = {Escaped(Capability), Escaped(Principal), Escaped(Status)};
    // Newest first: offset counts back from the last entry. With no filter every entry matches and only the page is
    // parsed; with one, an entry whose text lacks a filter's value cannot match it and is not parsed either.
    const bool bFiltered = !Capability.IsEmpty() || !Principal.IsEmpty() || !Status.IsEmpty();
    for (int32 I = Check.Entries.Num() - 1; I >= 0; --I)
    {
        if (!bFiltered)
        {
            if (Matched++ >= Offset && Entries.Num() < Limit)
            {
                Entries.Add(MakeShared<FJsonValueObject>(EntryJson(Check, I, Check.Json(I))));
            }
            continue;
        }
        const FString Text = Check.Json(I);
        if (Needles.ContainsByPredicate([&Text](const FString& Needle) { return !Needle.IsEmpty() && !Text.Contains(Needle, ESearchCase::CaseSensitive); }))
        {
            continue;
        }
        const TSharedPtr<FJsonObject> Entry = EntryJson(Check, I, Text);
        FString Value;
        if ((!Capability.IsEmpty() && !(Entry->TryGetStringField(TEXT("capability"), Value) && (Value == Capability || Value.EndsWith(TEXT(".") + Capability)))) ||
            (!Principal.IsEmpty() && !(Entry->TryGetStringField(TEXT("principal"), Value) && Value == Principal)) ||
            (!Status.IsEmpty() && !(Entry->TryGetStringField(TEXT("status"), Value) && Value == Status)))
        {
            continue;
        }
        if (Matched++ >= Offset && Entries.Num() < Limit)
        {
            Entries.Add(MakeShared<FJsonValueObject>(Entry));
        }
    }
    TSharedPtr<FJsonObject> Out = Summary(Check);
    Out->SetArrayField(TEXT("entries"), Entries);
    Out->SetNumberField(TEXT("matched"), static_cast<double>(Matched));
    Subsystem.SendAutomationResponse(Socket, RequestId, true,
        FString::Printf(TEXT("%d of %lld matching entries (newest first) from a ledger of %lld%s."), Entries.Num(), Matched, Check.Size,
            Check.bValid ? TEXT("") : TEXT(", which was tampered with")), Out);
    return true;
}
}
