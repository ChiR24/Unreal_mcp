// Copyright (c) 2025 EngineWire Contributors

#include "MCP/Ledger/McpReceiptLedger.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "MCP/Ledger/McpReceiptLedgerLines.h"

#include "Containers/StringConv.h"
#include "EngineWireLog.h"
#include "Foundation/BridgeHelpers/Security/McpCapToken.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "MCP/Gateway/McpNativeGatewayCanonicalJson.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"

namespace
{
// BLAKE3 of Prefix followed by the canonical JSON of Object.
FString Digest(const TSharedPtr<FJsonObject>& Object, const FString& Prefix = FString())
{
    FString Canonical;
    if (!McpCanonicalJsonObject(Object.IsValid() ? Object : MakeShared<FJsonObject>(), Canonical, /*bAllowFractions=*/true))
    {
        return FString();
    }
    const FTCHARToUTF8 Utf8(*(Prefix + Canonical));
    return McpMerkle::ToHex(FBlake3::HashBuffer(Utf8.Get(), Utf8.Length()));
}
}

FMcpReceiptLedger& FMcpReceiptLedger::Get()
{
    static FMcpReceiptLedger Ledger;
    return Ledger;
}

FString FMcpReceiptLedger::Directory()
{
    return FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("EngineWire"), TEXT("Ledger")));
}

FString FMcpReceiptLedger::DirectoryLocked() const
{
    return DirectoryOverride.IsEmpty() ? Directory() : DirectoryOverride;
}

void FMcpReceiptLedger::SetDirectoryForTests(const FString& InDirectory)
{
    FScopeLock Lock(&Mutex);
    DirectoryOverride = InDirectory;
    bLoaded = false;
}

void FMcpReceiptLedger::FailNextAppendForTests(int32 BytesWritten)
{
    FScopeLock Lock(&Mutex);
    FailNextAppendBytes = BytesWritten;
}

FString FMcpReceiptLedger::ParamsDigest(const TSharedPtr<FJsonObject>& Params, const FString& Nonce)
{
    return Digest(Params, Nonce);
}

void FMcpReceiptLedger::WriteHeadLocked()
{
    TSharedPtr<FJsonObject> Head = MakeShared<FJsonObject>();
    Head->SetNumberField(TEXT("size"), static_cast<double>(Frontier.Num()));
    Head->SetStringField(TEXT("root"), McpMerkle::ToHex(Frontier.Root()));
    Head->SetNumberField(TEXT("bytes"), static_cast<double>(LogBytes));
    TArray<TSharedPtr<FJsonValue>> Peaks;
    for (const FBlake3Hash& Peak : Frontier.GetPeaks())
    {
        Peaks.Add(MakeShared<FJsonValueString>(McpMerkle::ToHex(Peak)));
    }
    Head->SetArrayField(TEXT("peaks"), Peaks);
    TArray<TSharedPtr<FJsonValue>> Found;
    for (const FString& Problem : Problems)
    {
        Found.Add(MakeShared<FJsonValueString>(Problem));
    }
    Head->SetArrayField(TEXT("problems"), Found);
    FString Text;
    FJsonSerializer::Serialize(Head.ToSharedRef(), TJsonWriterFactory<>::Create(&Text));
    // Written aside and moved over, so a crash leaves the old head rather than half a file.
    const FString Dir = DirectoryLocked();
    const FString Temp = FPaths::Combine(Dir, TEXT("head.json.tmp"));
    if (FFileHelper::SaveStringToFile(Text, *Temp, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
    {
        IFileManager::Get().Move(*FPaths::Combine(Dir, McpLedgerLines::HeadName), *Temp, /*Replace=*/true);
    }
}

FMcpLedgerHead FMcpReceiptLedger::Append(const FMcpLedgerEntryInput& Input)
{
    TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
    Entry->SetStringField(TEXT("time"), FDateTime::UtcNow().ToIso8601());
    Entry->SetStringField(TEXT("principal"), Input.Principal);
    Entry->SetStringField(TEXT("capability"), Input.CapabilityId);
    Entry->SetStringField(TEXT("tool"), Input.Tool);
    Entry->SetStringField(TEXT("action"), Input.Action);
    Entry->SetStringField(TEXT("effect"), Input.Effect);
    Entry->SetStringField(TEXT("status"), Input.Status);
    if (!Input.ErrorCode.IsEmpty())
    {
        Entry->SetStringField(TEXT("errorCode"), Input.ErrorCode);
    }
    if (!Input.CorrelationId.IsEmpty())
    {
        Entry->SetStringField(TEXT("correlationId"), Input.CorrelationId);
    }
    TArray<FString> Keys;
    if (Input.Params.IsValid())
    {
        for (const auto& Pair : Input.Params->Values)
        {
            Keys.Add(McpJsonKey(Pair.Key));
        }
        // subAction is stamped by the gateway, not sent by the caller: the digest is over what the caller sent.
        Keys.Remove(TEXT("subAction"));
        Keys.Sort();
    }
    TSharedPtr<FJsonObject> Sent = MakeShared<FJsonObject>();
    for (const FString& Key : Keys)
    {
        Sent->SetField(Key, Input.Params->TryGetField(Key));
    }
    FMcpLedgerHead Head;
    Head.ParamsNonce = McpCapabilityTokenStore::GenerateRandomToken();
    Entry->SetStringField(TEXT("params"), Digest(Sent, Head.ParamsNonce));
    TArray<TSharedPtr<FJsonValue>> KeyValues;
    for (const FString& Key : Keys)
    {
        KeyValues.Add(MakeShared<FJsonValueString>(Key));
    }
    Entry->SetArrayField(TEXT("paramKeys"), KeyValues);
    if (Input.Receipt.IsValid())
    {
        Entry->SetStringField(TEXT("receipt"), Digest(Input.Receipt));
    }

    FScopeLock Lock(&Mutex);
    LoadLocked();
    const FString Dir = DirectoryLocked();
    IFileManager::Get().MakeDirectory(*Dir, /*Tree=*/true);
    const FString ReceiptLogFile = FPaths::Combine(Dir, McpLedgerLines::LogName);
    // Held from here until head.json is written: the lines other editors of the project appended since are folded in
    // first, so the entry names the position it takes, and none of them appends until this one is done.
    TUniquePtr<IFileHandle> File = McpLedgerLines::OpenToAppend(ReceiptLogFile);
    if (File)
    {
        CatchUpLocked(File.Get());
        // Bytes past the last whole line, with the log held, are an append another editor never finished.
        if (File->Size() > LogBytes)
        {
            bLoaded = false;
            File.Reset();
            LoadLocked();
            File = McpLedgerLines::OpenToAppend(ReceiptLogFile);
            CatchUpLocked(File.Get());
        }
    }
    Entry->SetNumberField(TEXT("index"), static_cast<double>(Frontier.Num()));
    FString Json;
    if (!McpCanonicalJsonObject(Entry, Json, /*bAllowFractions=*/true))
    {
        return FMcpLedgerHead();
    }
    const FBlake3Hash Leaf = McpLedgerLines::LeafOf(Json);
    const FString Line = McpMerkle::ToHex(Leaf) + TEXT("\t") + Json + TEXT("\n");
    const FTCHARToUTF8 Written(*Line);
    // The line is written whole or not at all: a write cut short (a full disk) is taken back off the log, or the next
    // line would be appended to its torn half and the two read as one edited entry for good.
    const int64 Before = File && File->Size() == LogBytes && File->SeekFromEnd(0) ? LogBytes : -1;
    const uint8* Bytes = reinterpret_cast<const uint8*>(Written.Get());
    const int32 CutShort = FailNextAppendBytes;
    FailNextAppendBytes = INDEX_NONE;
    if (Before < 0 || CutShort != INDEX_NONE || !File->Write(Bytes, Written.Length()) || !File->Flush())
    {
        if (File && CutShort != INDEX_NONE)
        {
            File->Write(Bytes, FMath::Clamp(CutShort, 0, Written.Length() - 1));
        }
        const bool bTakenBack = File && CutShort == INDEX_NONE && Before >= 0 && File->Truncate(Before) && File->Flush();
        // When the part written stays, the log ends in bytes this editor does not count: the next call loads the ledger
        // again, which moves them aside, so the next line is not joined to them.
        bLoaded = bLoaded && (!File || bTakenBack);
        UE_LOG(LogEngineWireSubsystem, Warning, TEXT("Receipt ledger: could not append to %s%s"), *ReceiptLogFile,
               File ? (bTakenBack ? TEXT(" (the part written was taken back off)") : TEXT(" and the part written could not be taken back off: the next append moves it aside")) : TEXT(""));
        return FMcpLedgerHead();
    }
    // What Check judged still ends where this line starts: the line joins it, as written here.
    if (VerifiedDigest && VerifiedBytes == LogBytes && VerifiedLeaves.Num() == Frontier.Num())
    {
        VerifiedDigest->Update(Written.Get(), Written.Length());
        VerifiedBytes += Written.Length();
        VerifiedLeaves.Add(Leaf);
    }
    LogBytes += Written.Length();
    Head.Index = Frontier.Num();
    Frontier.Append(Leaf);
    Head.Size = Frontier.Num();
    Head.Root = McpMerkle::ToHex(Frontier.Root());
    WriteHeadLocked();
    File.Reset();
    return Head;
}

FMcpLedgerHead FMcpReceiptLedger::Head()
{
    FScopeLock Lock(&Mutex);
    LoadLocked();
    CatchUpLocked(nullptr);
    FMcpLedgerHead Head;
    Head.Size = Frontier.Num();
    Head.Root = McpMerkle::ToHex(Frontier.Root());
    return Head;
}
