// Copyright (c) 2025 EngineWire Contributors

#include "Foundation/Ledger/McpMerkle.h"

#include "Misc/StringBuilder.h"

namespace McpMerkle
{
namespace
{
// The largest power of two strictly below N (N >= 2).
int64 SplitPoint(int64 N)
{
    int64 K = 1;
    while (K * 2 < N)
    {
        K *= 2;
    }
    return K;
}

FBlake3Hash SubRoot(TConstArrayView<FBlake3Hash> Leaves, int64 Begin, int64 End)
{
    const int64 N = End - Begin;
    if (N == 1)
    {
        return Leaves[Begin];
    }
    const int64 K = SplitPoint(N);
    return NodeHash(SubRoot(Leaves, Begin, Begin + K), SubRoot(Leaves, Begin + K, End));
}

void Path(TConstArrayView<FBlake3Hash> Leaves, int64 Index, int64 Begin, int64 End, TArray<FBlake3Hash>& Out)
{
    const int64 N = End - Begin;
    if (N <= 1)
    {
        return;
    }
    const int64 K = SplitPoint(N);
    if (Index < K)
    {
        Path(Leaves, Index, Begin, Begin + K, Out);
        Out.Add(SubRoot(Leaves, Begin + K, End));
    }
    else
    {
        Path(Leaves, Index - K, Begin + K, End, Out);
        Out.Add(SubRoot(Leaves, Begin, Begin + K));
    }
}

void SubProof(TConstArrayView<FBlake3Hash> Leaves, int64 M, int64 Begin, int64 End, bool bWhole, TArray<FBlake3Hash>& Out)
{
    const int64 N = End - Begin;
    if (M == N)
    {
        if (!bWhole)
        {
            Out.Add(SubRoot(Leaves, Begin, End));
        }
        return;
    }
    const int64 K = SplitPoint(N);
    if (M <= K)
    {
        SubProof(Leaves, M, Begin, Begin + K, bWhole, Out);
        Out.Add(SubRoot(Leaves, Begin + K, End));
    }
    else
    {
        SubProof(Leaves, M - K, Begin + K, End, false, Out);
        Out.Add(SubRoot(Leaves, Begin, Begin + K));
    }
}

}

FBlake3Hash LeafHash(const uint8* Data, int64 Size)
{
    FBlake3 Hasher;
    const uint8 Prefix = 0;
    Hasher.Update(&Prefix, 1);
    Hasher.Update(Data, Size);
    return Hasher.Finalize();
}

FBlake3Hash NodeHash(const FBlake3Hash& Left, const FBlake3Hash& Right)
{
    FBlake3 Hasher;
    const uint8 Prefix = 1;
    Hasher.Update(&Prefix, 1);
    Hasher.Update(Left.GetBytes(), sizeof(FBlake3Hash::ByteArray));
    Hasher.Update(Right.GetBytes(), sizeof(FBlake3Hash::ByteArray));
    return Hasher.Finalize();
}

FBlake3Hash Root(TConstArrayView<FBlake3Hash> Leaves)
{
    if (Leaves.Num() == 0)
    {
        return FBlake3::HashBuffer(nullptr, 0);
    }
    return SubRoot(Leaves, 0, Leaves.Num());
}

TArray<FBlake3Hash> InclusionProof(TConstArrayView<FBlake3Hash> Leaves, int64 Index)
{
    TArray<FBlake3Hash> Out;
    if (Index >= 0 && Index < Leaves.Num())
    {
        Path(Leaves, Index, 0, Leaves.Num(), Out);
    }
    return Out;
}

TArray<FBlake3Hash> ConsistencyProof(TConstArrayView<FBlake3Hash> Leaves, int64 OldSize)
{
    TArray<FBlake3Hash> Out;
    if (OldSize > 0 && OldSize <= Leaves.Num())
    {
        SubProof(Leaves, OldSize, 0, Leaves.Num(), true, Out);
    }
    return Out;
}

void FFrontier::Append(const FBlake3Hash& Leaf)
{
    Peaks.Add(Leaf);
    PeakSizes.Add(1);
    // Two perfect subtrees of one size merge, as a binary counter carries.
    while (PeakSizes.Num() >= 2 && PeakSizes.Last() == PeakSizes.Last(1))
    {
        const FBlake3Hash Right = Peaks.Pop();
        const int64 Size = PeakSizes.Pop();
        Peaks.Last() = NodeHash(Peaks.Last(), Right);
        PeakSizes.Last() = Size * 2;
    }
    ++Count;
}

FBlake3Hash FFrontier::Root() const
{
    if (Peaks.Num() == 0)
    {
        return FBlake3::HashBuffer(nullptr, 0);
    }
    // RFC 6962 splits at the largest power of two, which is the first peak: the root is the peaks folded from the right.
    FBlake3Hash R = Peaks.Last();
    for (int32 I = Peaks.Num() - 2; I >= 0; --I)
    {
        R = NodeHash(Peaks[I], R);
    }
    return R;
}

void FFrontier::Reset()
{
    Peaks.Reset();
    PeakSizes.Reset();
    Count = 0;
}

bool FFrontier::Restore(int64 InCount, TConstArrayView<FBlake3Hash> InPeaks)
{
    Reset();
    // One peak per set bit of the count, the largest subtree first, as Append leaves them.
    TArray<int64> Sizes;
    for (int32 Bit = 62; Bit >= 0 && InCount > 0; --Bit)
    {
        if (InCount & (int64(1) << Bit))
        {
            Sizes.Add(int64(1) << Bit);
        }
    }
    if (InCount < 0 || Sizes.Num() != InPeaks.Num())
    {
        return false;
    }
    Peaks = TArray<FBlake3Hash>(InPeaks.GetData(), InPeaks.Num());
    PeakSizes = MoveTemp(Sizes);
    Count = InCount;
    return true;
}

FString ToHex(const FBlake3Hash& Hash)
{
    return BytesToHex(Hash.GetBytes(), sizeof(FBlake3Hash::ByteArray)).ToLower();
}

bool FromHex(const FString& Hex, FBlake3Hash& Out)
{
    if (Hex.Len() != 64)
    {
        return false;
    }
    for (const TCHAR C : Hex)
    {
        if (!FChar::IsHexDigit(C))
        {
            return false;
        }
    }
    HexToBytes(Hex, Out.GetBytes());
    return true;
}
}
