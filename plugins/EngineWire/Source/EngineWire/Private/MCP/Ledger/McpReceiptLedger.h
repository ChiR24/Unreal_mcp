// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Foundation/Ledger/McpMerkle.h"
#include "HAL/CriticalSection.h"

class IFileHandle;

// The receipt ledger: every execute that reaches the editor, and every call the policy gate refuses, appended as one
// line to <Project>/Saved/EngineWire/Ledger/receipts.log and folded into a BLAKE3 Merkle tree (McpMerkle.h). Each
// receipt names its entry and the tree head after it ({index, size, root}), so a client that keeps one root can later
// have the editor prove its entry is still there and that the log only grew since: an edited, dropped or reordered line
// changes every later root. The line holds no raw parameter value or secret: the call's parameters are kept as a BLAKE3
// commitment, the digest of a fresh 32-byte nonce's 64 hex digits followed by their canonical JSON (keys sorted). The
// nonce goes only to the caller, in its receipt's ledger block, so whoever holds the parameters and that receipt can
// recompute the digest, and a reader of the log cannot recover even a low-entropy value (a flag, an enum) by trying each.
//
// A line is `<leaf hex>\t<entry JSON>`; the leaf is BLAKE3(0x00 || the JSON's UTF-8 bytes exactly as written). head.json
// beside it keeps the last {size, root}, the log's length in bytes then and the tree's frontier (the roots of its perfect
// subtrees), so an editor carries the tree on without reading the log and a cut-off tail shows; and the distinct problems
// found, which stay once seen. Someone able to rewrite both files can forge a new history, which only a root held outside
// the machine (a receipt a client kept) exposes: that is the guarantee.
//
// Every editor of the project shares the one log. An editor holds it open to append while it loads, appends or checks
// it, which the engine allows one process at a time, and first folds in the lines the others appended since it last
// read it: each entry names the position it takes, whichever editor wrote it.
//
// Check reads the log whole, since an edit anywhere must show, but judges line by line only what it has not judged
// before: the bytes it judged are kept as their BLAKE3 digest with their leaves, and while they read the same only the
// lines after them are hashed and parsed. A page of entries is parsed only when it is asked for.
struct FMcpLedgerEntryInput
{
    FString Principal;
    FString CapabilityId;
    FString Tool;
    FString Action;
    FString Effect;
    FString CorrelationId;
    FString Status;       // ok, error, refused
    FString ErrorCode;
    TSharedPtr<FJsonObject> Params;
    TSharedPtr<FJsonObject> Receipt;
};

struct FMcpLedgerHead
{
    int64 Index = -1;  // the entry just appended, -1 when nothing was written
    int64 Size = 0;
    FString Root;
    FString ParamsNonce; // the nonce the entry's params digest starts with (only the caller is given it)
};

struct FMcpLedgerCheck
{
    FString Path;
    int64 Size = 0;            // lines on disk
    FString Root;              // tree head of the lines as they read now
    FString LiveRoot;          // tree head this editor has appended to
    int64 LiveSize = 0;
    bool bValid = true;
    int64 FirstBadIndex = -1;
    FString Problem;           // what broke, in words
    TArray<FBlake3Hash> Leaves;
    TArray<uint8> Bytes;       // the log as read
    struct FSpan
    {
        int64 Begin = 0;
        int64 End = 0;
    };
    TArray<FSpan> Entries;     // per leaf, where its entry JSON sits in Bytes
    TArray<int64> Torn;        // entries a full disk cut short, kept as the tree took them in: not whole JSON
    TArray<int64> SplitAt;     // where a whole entry starts inside the line of a torn one (no newline between)

    /** The entry JSON of leaf Index, as written. */
    FString Json(int32 Index) const;
};

class FMcpReceiptLedger
{
public:
    static FMcpReceiptLedger& Get();

    /** Append one entry and return where it sits and the head after it. Thread-safe; writes and flushes the line. */
    FMcpLedgerHead Append(const FMcpLedgerEntryInput& Input);

    /** The head as this editor holds it. */
    FMcpLedgerHead Head();

    /** Re-read the log from disk and judge it against this editor's own head and head.json. */
    FMcpLedgerCheck Check();

    /** The ledger folder (Saved/EngineWire/Ledger). */
    static FString Directory();

    /** Tests point the ledger at a folder of their own; an empty one goes back to the project's. */
    void SetDirectoryForTests(const FString& InDirectory);

    /** Tests: the next append's write stops after BytesWritten bytes, as a full disk cuts it, and the part written cannot
     *  be taken back off the log. */
    void FailNextAppendForTests(int32 BytesWritten);

    /** BLAKE3 of the nonce's hex digits followed by the canonical JSON (sorted keys) of a call's parameters: what an
     *  entry records instead of their values. */
    static FString ParamsDigest(const TSharedPtr<FJsonObject>& Params, const FString& Nonce);

private:
    void LoadLocked();
    /** Folds in the whole lines appended after the LogBytes this editor knows of (by another editor of the project),
     *  read through Held when this editor holds the log, else from the file. */
    void CatchUpLocked(IFileHandle* Held);
    /** The tree head from the log itself, every line read: when head.json gives no frontier to carry on from. */
    void RebuildLocked(const FString& Dir, bool bHead, int64 HeadSize, const FString& HeadRoot, TArray<FString>& OutFound);
    FString DirectoryLocked() const;
    FMcpLedgerCheck CheckLocked();
    /** Puts back the newline missing at each of Check.SplitAt, so a torn entry and the whole one written after it are
     *  lines of their own again, through Held, the log this editor holds; true when the log was rewritten. */
    bool SplitTornLinesLocked(const FMcpLedgerCheck& Check, IFileHandle* Held);
    void WriteHeadLocked();

    FCriticalSection Mutex;
    McpMerkle::FFrontier Frontier;
    bool bLoaded = false;
    TArray<FString> Problems;  // distinct, in the order found
    FString DirectoryOverride;
    int64 LogBytes = 0;        // the log's length as this editor loaded and appended to it
    int32 FailNextAppendBytes = INDEX_NONE;
    /** What Check judged line by line and found sound: the leaves of the log's first VerifiedBytes bytes and their
     *  digest so far (null before a first Check). */
    TArray<FBlake3Hash> VerifiedLeaves;
    int64 VerifiedBytes = 0;
    TUniquePtr<FBlake3> VerifiedDigest;
};

/** Record one finished or refused execute in the ledger and stamp its receipt with `ledger` {index, size, root,
 *  paramsNonce}. Tool, action and effect come from the capability's record; Status is ok, error or refused. A caller
 *  held to content paths (bCallerHeld) is given paramsNonce alone: the log's index, size and root count every caller's
 *  calls. */
void McpLedgerRecord(const FString& CapabilityId, const FString& Principal, const TSharedPtr<FJsonObject>& Params,
                     const FString& Status, const TSharedPtr<FJsonObject>& Receipt, bool bCallerHeld);
