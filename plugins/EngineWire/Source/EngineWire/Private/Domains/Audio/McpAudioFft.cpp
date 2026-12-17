// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/McpAudioFft.h"

namespace McpAudioFft
{
int32 SizeFor(int32 Count)
{
    int32 Size = 1;
    while (Size < Count)
    {
        Size <<= 1;
    }
    return Size;
}

void Transform(TArray<double>& Re, TArray<double>& Im, bool bInverse)
{
    const int32 Size = Re.Num();
    check(Im.Num() == Size && FMath::IsPowerOfTwo(Size));
    for (int32 I = 1, J = 0; I < Size; ++I)
    {
        int32 Bit = Size >> 1;
        for (; J & Bit; Bit >>= 1)
        {
            J ^= Bit;
        }
        J ^= Bit;
        if (I < J)
        {
            Swap(Re[I], Re[J]);
            Swap(Im[I], Im[J]);
        }
    }
    TArray<double> Cos, Sin;
    Cos.SetNumUninitialized(Size / 2);
    Sin.SetNumUninitialized(Size / 2);
    for (int32 K = 0; K < Size / 2; ++K)
    {
        const double Angle = (bInverse ? 2.0 : -2.0) * PI * K / Size;
        Cos[K] = FMath::Cos(Angle);
        Sin[K] = FMath::Sin(Angle);
    }
    for (int32 Length = 2; Length <= Size; Length <<= 1)
    {
        const int32 Half = Length / 2, Stride = Size / Length;
        for (int32 Start = 0; Start < Size; Start += Length)
        {
            for (int32 K = 0; K < Half; ++K)
            {
                const double C = Cos[K * Stride], S = Sin[K * Stride];
                const int32 A = Start + K, B = A + Half;
                const double R = Re[B] * C - Im[B] * S, I = Re[B] * S + Im[B] * C;
                Re[B] = Re[A] - R;
                Im[B] = Im[A] - I;
                Re[A] += R;
                Im[A] += I;
            }
        }
    }
    if (bInverse)
    {
        const double Scale = 1.0 / Size;
        for (int32 K = 0; K < Size; ++K)
        {
            Re[K] *= Scale;
            Im[K] *= Scale;
        }
    }
}

double BinHz(int32 K, int32 Size, double SampleRate)
{
    return double(FMath::Min(K, Size - K)) * SampleRate / Size;
}
} // namespace McpAudioFft
