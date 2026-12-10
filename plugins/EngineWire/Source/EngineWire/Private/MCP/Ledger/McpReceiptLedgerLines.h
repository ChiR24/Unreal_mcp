// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Foundation/Ledger/McpMerkle.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Containers/StringConv.h"

// How receipts.log lines are written and read (McpReceiptLedger.h), shared by the writer and the checker. Lines are
// read as the bytes on disk, so a leaf is hashed over exactly what was written.
namespace McpLedgerLines
{
inline const TCHAR* LogName = TEXT("receipts.log");
inline const TCHAR* HeadName = TEXT("head.json");

inline FBlake3Hash LeafOf(const FString& Json)
{
    const FTCHARToUTF8 Utf8(*Json);
    return McpMerkle::LeafHash(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length());
}

/** One line of the log: its bytes [Begin, End) without the newline, and its entry, after the tab when it has one
 *  (bShaped), else the whole line. */
struct FLine
{
    int64 Begin = 0;
    int64 End = 0;
    int64 Json = 0;
    bool bShaped = false;

    FBlake3Hash Leaf(const uint8* Data) const { return McpMerkle::LeafHash(Data + Json, End - Json); }

    /** Whether the hex before its tab is Leaf, as written. */
    bool Names(const uint8* Data, const FBlake3Hash& Leaf) const
    {
        const FString Hex = McpMerkle::ToHex(Leaf);
        if (!bShaped || Json - 1 - Begin != Hex.Len())
        {
            return false;
        }
        for (int32 At = 0; At < Hex.Len(); ++At)
        {
            if (Data[Begin + At] != static_cast<uint8>(Hex[At]))
            {
                return false;
            }
        }
        return true;
    }
};

/** Fn(Line) for each line of Data[From, Num) that is not empty, in order. */
template <typename FFn>
void ForEachLine(const uint8* Data, int64 Num, int64 From, FFn&& Fn)
{
    for (int64 Begin = From; Begin < Num;)
    {
        int64 End = Begin;
        int64 Tab = INDEX_NONE;
        for (; End < Num && Data[End] != '\n'; ++End)
        {
            Tab = Tab == INDEX_NONE && Data[End] == '\t' ? End : Tab;
        }
        if (End > Begin)
        {
            FLine Line;
            Line.Begin = Begin;
            Line.End = End;
            Line.bShaped = Tab != INDEX_NONE;
            Line.Json = Line.bShaped ? Tab + 1 : Begin;
            Fn(Line);
        }
        Begin = End + 1;
    }
}

/** Where, inside Line, a whole entry starts that the line's own entry runs into: Line holds the torn start of an entry
 *  whose write the disk cut short, with the next entry (index NextIndex) appended to it before this ledger kept its
 *  lines whole. 0 when Line is not that. */
inline int64 WholeEntryAfterTorn(const uint8* Data, const FLine& Line, int64 NextIndex)
{
    for (int64 Tab = Line.Json + 64; Tab < Line.End; ++Tab)
    {
        if (Data[Tab] != '\t' || Tab + 1 >= Line.End || Data[Tab + 1] != '{')
        {
            continue;
        }
        FLine Inner;
        Inner.Begin = Tab - 64;
        Inner.End = Line.End;
        Inner.Json = Tab + 1;
        Inner.bShaped = true;
        const FString Index = FString::Printf(TEXT("\"index\":%lld,"), NextIndex);
        const FUTF8ToTCHAR Text(reinterpret_cast<const ANSICHAR*>(Data + Inner.Json), static_cast<int32>(Inner.End - Inner.Json));
        if (Inner.Names(Data, Inner.Leaf(Data)) && FString(Text.Length(), Text.Get()).Contains(Index))
        {
            return Inner.Begin;
        }
    }
    return 0;
}

/** The bytes of File from byte From to its end; false when it cannot be read there. */
inline bool ReadFrom(IFileHandle* File, int64 From, TArray<uint8>& Out)
{
    const int64 Size = File ? File->Size() : -1;
    if (Size < From || Size - From > MAX_int32 || !File->Seek(From))
    {
        return false;
    }
    Out.SetNumUninitialized(static_cast<int32>(Size - From));
    return Out.Num() == 0 || File->Read(Out.GetData(), Out.Num());
}

/** The bytes of the file at Path from byte From to its end, read beside an editor that holds it open to append. */
inline bool ReadFrom(const FString& Path, int64 From, TArray<uint8>& Out)
{
    TUniquePtr<IFileHandle> File(FPlatformFileManager::Get().GetPlatformFile().OpenRead(*Path, /*bAllowWrite=*/true));
    return ReadFrom(File.Get(), From, Out);
}

/** The log opened to read and append, by this editor alone. Every editor of the project shares the log, and the engine
 *  opens a file for one writer at a time (on Windows by its sharing mode, elsewhere by a lock the system lets go when
 *  the process ends), so while another editor holds it the open fails: it is tried again for up to two seconds, since
 *  an editor holds the log only while it reads, appends or checks it. Null when it stays held or cannot be written. */
inline TUniquePtr<IFileHandle> OpenToAppend(const FString& Path)
{
    IPlatformFile& Platform = FPlatformFileManager::Get().GetPlatformFile();
    const double Until = FPlatformTime::Seconds() + 2.0;
    for (;;)
    {
        TUniquePtr<IFileHandle> File(Platform.OpenWrite(*Path, /*bAppend=*/true, /*bAllowRead=*/true));
        if (File || !Platform.FileExists(*Path) || Platform.IsReadOnly(*Path) || FPlatformTime::Seconds() >= Until)
        {
            return File;
        }
        FPlatformProcess::SleepNoStats(0.002f);
    }
}
}
