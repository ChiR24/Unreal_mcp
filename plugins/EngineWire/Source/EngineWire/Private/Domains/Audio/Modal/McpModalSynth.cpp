// Copyright (c) 2025 EngineWire Contributors

#if MCP_HAS_EIGEN_HEADERS

#include "Domains/Audio/Modal/McpModalSynth.h"

namespace McpModalSynth
{
namespace
{
constexpr double SpeedOfSound = 343.0;
constexpr double Ln1000 = 6.907755278982137; // 60 dB of amplitude

struct FFace
{
    int32 Nodes[4];
    int32 Axis = 0; // outward normal along +-Axis
    double Sign = 1.0;
};
} // namespace

double ContactSpectrum(double Hz, double ContactS)
{
    // F(t) = sin(pi t / T) on [0, T]: |F(w)| = (2T/pi) |cos(wT/2)| / |1 - (wT/pi)^2|, T/2 at wT = pi.
    const double X = 2.0 * Hz * ContactS; // w T / pi
    const double Den = 1.0 - X * X;
    if (FMath::Abs(Den) < 1e-6)
    {
        return 0.5 * ContactS;
    }
    return 2.0 * ContactS / PI * FMath::Abs(FMath::Cos(PI * X / 2.0)) / FMath::Abs(Den);
}

bool Model(const McpModalVoxels::FShape& Shape, const McpModalFem::FResult& Fem, const McpModalFem::FMaterial& Material, const FStrike& Strike,
           double MaxSeconds, double SampleRate, FBank& Out, FString& OutError)
{
    Out = FBank();
    Out.SampleRate = SampleRate;
    Out.ContactS = FMath::Max(Strike.ContactMs, 0.01) / 1000.0;
    const McpModalFem::FVoxels& Voxels = Shape.Voxels;
    const double EdgeCm = Voxels.SizeM * 100.0, FaceArea = Voxels.SizeM * Voxels.SizeM;
    const int32 NX = Voxels.X + 1, NY = Voxels.Y + 1;
    TMap<int32, int32> NodeAt;
    for (int32 N = 0; N < Fem.Nodes.Num(); ++N)
    {
        NodeAt.Add((Fem.Nodes[N].Z * NY + Fem.Nodes[N].Y) * NX + Fem.Nodes[N].X, N);
    }
    auto Node = [&](int32 I, int32 J, int32 K) { const int32* Found = NodeAt.Find((K * NY + J) * NX + I); return Found ? *Found : INDEX_NONE; };

    // The exposed faces: a solid voxel's side with air beyond it.
    TArray<FFace> Faces;
    TSet<int32> Surface;
    for (int32 K = 0; K < Voxels.Z; ++K)
    {
        for (int32 J = 0; J < Voxels.Y; ++J)
        {
            for (int32 I = 0; I < Voxels.X; ++I)
            {
                if (!Voxels.IsSolid(I, J, K))
                {
                    continue;
                }
                for (int32 Axis = 0; Axis < 3; ++Axis)
                {
                    for (int32 Side = 0; Side < 2; ++Side)
                    {
                        FIntVector Step(0, 0, 0);
                        Step[Axis] = Side ? 1 : -1;
                        if (Voxels.IsSolid(I + Step.X, J + Step.Y, K + Step.Z))
                        {
                            continue;
                        }
                        FFace& Face = Faces.AddDefaulted_GetRef();
                        Face.Axis = Axis;
                        Face.Sign = Side ? 1.0 : -1.0;
                        const int32 U = (Axis + 1) % 3, V = (Axis + 2) % 3;
                        for (int32 C = 0; C < 4; ++C)
                        {
                            FIntVector Corner(I, J, K);
                            Corner[Axis] += Side;
                            Corner[U] += C & 1;
                            Corner[V] += (C >> 1) & 1;
                            Face.Nodes[C] = Node(Corner.X, Corner.Y, Corner.Z);
                            Surface.Add(Face.Nodes[C]);
                        }
                    }
                }
            }
        }
    }
    if (Faces.Num() == 0 || Fem.Modes.Num() == 0)
    {
        OutError = TEXT("The body has no modes or no surface.");
        return false;
    }
    // The struck node: the surface node nearest the strike point.
    double Best = TNumericLimits<double>::Max();
    for (const int32 N : Surface)
    {
        const FVector At = Voxels.Origin + EdgeCm * FVector(Fem.Nodes[N]);
        const double Distance = FVector::DistSquared(At, Strike.PointCm);
        if (Out.StrikeNode == INDEX_NONE || Distance < Best)
        {
            Best = Distance;
            Out.StrikeNode = N;
            Out.StrikeAtCm = At;
        }
    }
    if (!Fem.Nodes.IsValidIndex(Out.StrikeNode))
    {
        OutError = TEXT("The body has no surface node to strike.");
        return false;
    }
    const FVector3d Along = FVector3d(Strike.Direction.GetSafeNormal().IsNearlyZero() ? FVector(0, 0, -1) : Strike.Direction.GetSafeNormal());
    const double Radius = FMath::Sqrt(Faces.Num() * FaceArea / (4.0 * PI)); // the sphere of the body's surface area

    struct FRaw { double Hz, Power, Coupling, Efficiency; };
    TArray<FRaw> Raw;
    for (const McpModalFem::FMode& Mode : Fem.Modes)
    {
        if (Mode.Hz < 20.0 || Mode.Hz >= 0.45 * SampleRate) // the band pass clamps its centre to 0.9 of Nyquist
        {
            ++Out.Dropped;
            continue;
        }
        const double Coupling = FMath::Abs(FVector3d::DotProduct(Mode.Shape[Out.StrikeNode], Along));
        double Velocity = 0.0; // sum of face area times squared mean normal displacement
        for (const FFace& Face : Faces)
        {
            double Normal = 0.0;
            for (int32 C = 0; C < 4; ++C)
            {
                Normal += Face.Nodes[C] != INDEX_NONE ? Mode.Shape[Face.Nodes[C]][Face.Axis] : 0.0;
            }
            Velocity += FaceArea * FMath::Square(0.25 * Normal * Face.Sign);
        }
        const double Ka = 2.0 * PI * Mode.Hz * Radius / SpeedOfSound;
        const double Efficiency = Ka * Ka / (1.0 + Ka * Ka);
        // A short force F(t) along the strike leaves mode q ringing as (phi . n) |F(w)| / w sin(w t), so the surface
        // moves at (phi . n) |F(w)| phi; the radiated power is the efficiency times the integral of the squared normal
        // velocity over the surface, and the pressure amplitude its square root.
        const double Amplitude = Coupling * ContactSpectrum(Mode.Hz, Out.ContactS) * FMath::Sqrt(Efficiency * Velocity);
        Raw.Add({Mode.Hz, Amplitude * Amplitude, Coupling, Efficiency});
    }
    Raw.Sort([](const FRaw& A, const FRaw& B) { return A.Hz < B.Hz; });
    for (int32 I = 0; I < Raw.Num();)
    {
        int32 End = I + 1;
        while (End < Raw.Num() && Raw[End].Hz <= Raw[I].Hz * 1.001)
        {
            ++End;
        }
        FTarget Target;
        double Power = 0.0, Weighted = 0.0;
        for (int32 J = I; J < End; ++J)
        {
            Power += Raw[J].Power;
            Weighted += Raw[J].Hz * Raw[J].Power;
            Target.Coupling = FMath::Max(Target.Coupling, Raw[J].Coupling);
            Target.Efficiency = FMath::Max(Target.Efficiency, Raw[J].Efficiency);
        }
        Target.Hz = Power > 0.0 ? Weighted / Power : Raw[I].Hz;
        Target.Amplitude = FMath::Sqrt(Power);
        Target.Merged = End - I;
        Out.Targets.Add(Target);
        I = End;
    }
    double Loudest = 0.0;
    for (const FTarget& Target : Out.Targets)
    {
        Loudest = FMath::Max(Loudest, Target.Amplitude);
    }
    if (Raw.Num() == 0)
    {
        OutError = FString::Printf(TEXT("None of the %d modes solved rings between 20 Hz and %.0f Hz (the lowest at %.2f Hz): nothing to play."), Fem.Modes.Num(), 0.45 * SampleRate,
                                   Fem.Modes.Num() > 0 ? Fem.Modes[0].Hz : 0.0);
        return false;
    }
    if (Loudest <= 0.0)
    {
        OutError = TEXT("The strike reaches no mode: the struck node does not move along the strike in any of them.");
        return false;
    }
    const double MinDecay = Ln1000 / FMath::Max(MaxSeconds, 0.05);
    for (int32 I = Out.Targets.Num() - 1; I >= 0; --I)
    {
        FTarget& Target = Out.Targets[I];
        Target.Amplitude /= Loudest;
        Target.Db = 20.0 * FMath::LogX(10.0, FMath::Max(Target.Amplitude, 1e-12));
        if (Target.Db < -60.0)
        {
            Out.Dropped += Target.Merged;
            Out.Targets.RemoveAt(I);
            continue;
        }
        Target.DecayPerS = PI * Target.Hz * Material.LossFactor;
        if (Target.DecayPerS < MinDecay)
        {
            Target.DecayPerS = MinDecay;
            Out.bCapped = true;
        }
        Target.T60 = Ln1000 / Target.DecayPerS;
        Out.Seconds = FMath::Max(Out.Seconds, Target.T60);
    }
    // The modes start ringing as the contact pulse ends: the sound lasts the pulse and then the slowest decay.
    Out.Seconds += Out.ContactS;
    return true;
}
} // namespace McpModalSynth

#endif
