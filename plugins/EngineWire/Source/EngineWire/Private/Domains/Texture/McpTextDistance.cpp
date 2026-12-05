#include "Domains/Texture/McpTextRaster.h"

namespace McpTextureHandlers
{
// Squared Euclidean distance (in pixels) from every pixel to the nearest inked one (coverage at least half), by
// Felzenszwalb and Huttenlocher's two-pass lower envelope: exact, linear in the pixel count.
void McpDistanceToInk(const TArray<FColor>& Coverage, int32 W, int32 H, TArray<float>& OutDist2)
{
    const float Inf = 1e20f;
    TArray<float> F; F.SetNumUninitialized(FMath::Max(W, H));
    TArray<float> D; D.SetNumUninitialized(FMath::Max(W, H));
    TArray<int32> V; V.SetNumUninitialized(FMath::Max(W, H));
    TArray<float> Z; Z.SetNumUninitialized(FMath::Max(W, H) + 1);
    const auto Pass = [&](int32 N)
    {
        int32 K = 0; V[0] = 0; Z[0] = -Inf; Z[1] = Inf;
        for (int32 Q = 1; Q < N; ++Q)
        {
            float S = ((F[Q] + Q * Q) - (F[V[K]] + V[K] * V[K])) / (2.f * Q - 2.f * V[K]);
            while (S <= Z[K]) { --K; S = ((F[Q] + Q * Q) - (F[V[K]] + V[K] * V[K])) / (2.f * Q - 2.f * V[K]); }
            ++K; V[K] = Q; Z[K] = S; Z[K + 1] = Inf;
        }
        K = 0;
        for (int32 Q = 0; Q < N; ++Q) { while (Z[K + 1] < Q) ++K; D[Q] = (Q - V[K]) * (Q - V[K]) + F[V[K]]; }
    };
    OutDist2.SetNumUninitialized(W * H);
    for (int32 I = 0; I < W * H; ++I) OutDist2[I] = Coverage[I].A >= 128 ? 0.f : Inf;
    for (int32 X = 0; X < W; ++X)
    {
        for (int32 Y = 0; Y < H; ++Y) F[Y] = OutDist2[Y * W + X];
        Pass(H);
        for (int32 Y = 0; Y < H; ++Y) OutDist2[Y * W + X] = D[Y];
    }
    for (int32 Y = 0; Y < H; ++Y)
    {
        for (int32 X = 0; X < W; ++X) F[X] = OutDist2[Y * W + X];
        Pass(W);
        for (int32 X = 0; X < W; ++X) OutDist2[Y * W + X] = D[X];
    }
}
} // namespace McpTextureHandlers
