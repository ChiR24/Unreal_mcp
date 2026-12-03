// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Hash/Blake3.h"

// A Merkle tree over an append-only log, as Certificate Transparency defines it (RFC 6962 section 2.1, RFC 9162
// section 2.1), with BLAKE3 in place of SHA-256. A leaf is H(0x00 || entry bytes) and an inner node H(0x01 || left ||
// right), so no leaf can pose as a node. The root of n leaves splits at the largest power of two below n. A client that
// kept an earlier root can be shown the log only grew (a consistency proof) and that an entry is in it (an inclusion
// proof), with log2(n) hashes each and without reading the log.
namespace McpMerkle
{
FBlake3Hash LeafHash(const uint8* Data, int64 Size);
FBlake3Hash NodeHash(const FBlake3Hash& Left, const FBlake3Hash& Right);

/** The tree head of these leaf hashes; the hash of no bytes for an empty log. */
FBlake3Hash Root(TConstArrayView<FBlake3Hash> Leaves);

/** The audit path of leaf Index in a tree of Leaves.Num() leaves (RFC 6962 PATH). Index must be in range. */
TArray<FBlake3Hash> InclusionProof(TConstArrayView<FBlake3Hash> Leaves, int64 Index);

/** The proof that the first OldSize leaves are a prefix of all of them (RFC 6962 PROOF). 0 < OldSize <= Num. */
TArray<FBlake3Hash> ConsistencyProof(TConstArrayView<FBlake3Hash> Leaves, int64 OldSize);

/** RFC 9162 2.1.3.2: whether Leaf sits at Index of a tree of Size leaves whose head is Root. */
bool VerifyInclusion(const FBlake3Hash& Leaf, int64 Index, int64 Size, TConstArrayView<FBlake3Hash> Proof, const FBlake3Hash& Root);

/** RFC 9162 2.1.4.2: whether a tree of OldSize leaves with head OldRoot is a prefix of one of NewSize with NewRoot. */
bool VerifyConsistency(int64 OldSize, int64 NewSize, const FBlake3Hash& OldRoot, const FBlake3Hash& NewRoot,
                       TConstArrayView<FBlake3Hash> Proof);

/** The head of a growing log kept in O(log n): the roots of its perfect subtrees, largest first, folded on demand. */
class FFrontier
{
public:
    void Append(const FBlake3Hash& Leaf);
    FBlake3Hash Root() const;
    int64 Num() const { return Count; }
    void Reset();
    /** The roots of its perfect subtrees, largest first: with Num(), all it takes to carry the head on. */
    const TArray<FBlake3Hash>& GetPeaks() const { return Peaks; }
    /** The frontier of InCount leaves whose peaks GetPeaks gave; false (and left empty) when they do not fit InCount. */
    bool Restore(int64 InCount, TConstArrayView<FBlake3Hash> InPeaks);

private:
    TArray<FBlake3Hash> Peaks;   // one per set bit of Count, largest subtree first
    TArray<int64> PeakSizes;
    int64 Count = 0;
};

FString ToHex(const FBlake3Hash& Hash);
bool FromHex(const FString& Hex, FBlake3Hash& Out);
}
