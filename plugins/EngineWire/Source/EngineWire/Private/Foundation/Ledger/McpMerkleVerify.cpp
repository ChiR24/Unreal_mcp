// Copyright (c) 2025 EngineWire Contributors
//
// Proof checking for McpMerkle.h, as RFC 9162 sections 2.1.3.2 and 2.1.4.2 write it: what a client runs against a root
// it kept, needing nothing but the proof.

#include "Foundation/Ledger/McpMerkle.h"

namespace McpMerkle
{
namespace
{
bool Lsb(int64 V) { return (V & 1) != 0; }
}

bool VerifyInclusion(const FBlake3Hash& Leaf, int64 Index, int64 Size, TConstArrayView<FBlake3Hash> Proof, const FBlake3Hash& InRoot)
{
    if (Index < 0 || Index >= Size)
    {
        return false;
    }
    int64 Fn = Index;
    int64 Sn = Size - 1;
    FBlake3Hash R = Leaf;
    for (const FBlake3Hash& P : Proof)
    {
        if (Sn == 0)
        {
            return false;
        }
        if (Lsb(Fn) || Fn == Sn)
        {
            R = NodeHash(P, R);
            if (!Lsb(Fn))
            {
                while (!(Lsb(Fn) || Fn == 0))
                {
                    Fn >>= 1;
                    Sn >>= 1;
                }
            }
        }
        else
        {
            R = NodeHash(R, P);
        }
        Fn >>= 1;
        Sn >>= 1;
    }
    return Sn == 0 && R == InRoot;
}

bool VerifyConsistency(int64 OldSize, int64 NewSize, const FBlake3Hash& OldRoot, const FBlake3Hash& NewRoot,
                       TConstArrayView<FBlake3Hash> Proof)
{
    if (OldSize <= 0 || OldSize > NewSize)
    {
        return false;
    }
    if (OldSize == NewSize)
    {
        return Proof.Num() == 0 && OldRoot == NewRoot;
    }
    TArray<FBlake3Hash> Path(Proof.GetData(), Proof.Num());
    if ((OldSize & (OldSize - 1)) == 0)
    {
        Path.Insert(OldRoot, 0);
    }
    if (Path.Num() == 0)
    {
        return false;
    }
    int64 Fn = OldSize - 1;
    int64 Sn = NewSize - 1;
    while (Lsb(Fn))
    {
        Fn >>= 1;
        Sn >>= 1;
    }
    FBlake3Hash Fr = Path[0];
    FBlake3Hash Sr = Path[0];
    for (int32 I = 1; I < Path.Num(); ++I)
    {
        const FBlake3Hash& C = Path[I];
        if (Sn == 0)
        {
            return false;
        }
        if (Lsb(Fn) || Fn == Sn)
        {
            Fr = NodeHash(C, Fr);
            Sr = NodeHash(C, Sr);
            if (!Lsb(Fn))
            {
                while (!(Lsb(Fn) || Fn == 0))
                {
                    Fn >>= 1;
                    Sn >>= 1;
                }
            }
        }
        else
        {
            Sr = NodeHash(Sr, C);
        }
        Fn >>= 1;
        Sn >>= 1;
    }
    return Sn == 0 && Fr == OldRoot && Sr == NewRoot;
}
}
