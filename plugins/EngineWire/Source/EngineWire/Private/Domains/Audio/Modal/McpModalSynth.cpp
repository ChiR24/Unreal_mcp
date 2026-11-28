// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/Modal/McpModalSynth.h"

#include "DSP/Filter.h"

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

// The band pass's impulse response, measured as the engine runs it. Past its first samples it is a damped sinusoid
// A r^n sin(w n + p), which obeys y[n] = 2 r cos(w) y[n-1] - r^2 y[n-2]: least squares on that recursion gives the pole
// the float filter really has (decay -ln r per sample), and least squares on r^n (a cos w n + b sin w n) its amplitude.
void Ring(double Hz, float Bandwidth, double SampleRate, double ExpectedDecay, double& OutDecay, double& OutAmplitude)
{
    const int32 Length = FMath::Clamp(int32(SampleRate * FMath::Min(2.3 / FMath::Max(ExpectedDecay, 1e-3), 0.25)), 256, int32(SampleRate));
    Audio::FBiquadFilter Filter;
    Filter.Init(float(SampleRate), 1, Audio::EBiquadFilter::Bandpass, float(Hz), Bandwidth, 0.f);
    TArray<float> In, Out;
    In.Init(0.f, Length);
    Out.Init(0.f, Length);
    In[0] = 1.f;
    Filter.ProcessAudio(In.GetData(), Length, Out.GetData());
    double S11 = 0.0, S12 = 0.0, S22 = 0.0, R1 = 0.0, R2 = 0.0;
    for (int32 N = 4; N < Length; ++N)
    {
        const double Y = Out[N], Y1 = Out[N - 1], Y2 = Out[N - 2];
        S11 += Y1 * Y1; S12 += Y1 * Y2; S22 += Y2 * Y2; R1 += Y * Y1; R2 += Y * Y2;
    }
    const double Det = S11 * S22 - S12 * S12;
    const double C1 = (R1 * S22 - R2 * S12) / Det, C2 = (S11 * R2 - S12 * R1) / Det; // y = C1 y1 + C2 y2
    const double R = FMath::Sqrt(FMath::Max(-C2, 1e-300));
    const double W = FMath::Acos(FMath::Clamp(C1 / (2.0 * R), -1.0, 1.0));
    double Scc = 0.0, Scs = 0.0, Sss = 0.0, Ryc = 0.0, Rys = 0.0, Decay = 1.0;
    for (int32 N = 0; N < Length; ++N, Decay *= R)
    {
        const double C = Decay * FMath::Cos(W * N), S = Decay * FMath::Sin(W * N);
        if (N >= 4)
        {
            Scc += C * C; Scs += C * S; Sss += S * S; Ryc += Out[N] * C; Rys += Out[N] * S;
        }
    }
    const double D2 = Scc * Sss - Scs * Scs;
    const double A = (Ryc * Sss - Rys * Scs) / D2, B = (Scc * Rys - Scs * Ryc) / D2;
    OutDecay = -FMath::Loge(R) * SampleRate;
    OutAmplitude = FMath::Sqrt(A * A + B * B);
}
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

double PulseSpectrum(double Hz, double ContactS, double SampleRate, double DecayPerS)
{
    const int32 Half = FMath::Max(1, FMath::RoundToInt(0.5 * ContactS * SampleRate));
    double Re = 0.0, Im = 0.0;
    for (int32 N = 0; N < 2 * Half; ++N)
    {
        // A sample m of the pulse starts a ring that, read back to the first sample, is r^-m larger.
        const double Value = (N < Half ? double(N) / Half : 1.0 - double(N - Half) / Half) * FMath::Exp(DecayPerS * N / SampleRate);
        Re += Value * FMath::Cos(2.0 * PI * Hz * N / SampleRate);
        Im -= Value * FMath::Sin(2.0 * PI * Hz * N / SampleRate);
    }
    return FMath::Sqrt(Re * Re + Im * Im);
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
        if (Distance < Best)
        {
            Best = Distance;
            Out.StrikeNode = N;
            Out.StrikeAtCm = At;
        }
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
    return Out.Targets.Num() > 0;
}

void Calibrate(FBank& Bank)
{
    Bank.Resonators.Reset();
    for (const FTarget& Target : Bank.Targets)
    {
        FResonator Resonator;
        Resonator.Hz = float(Target.Hz);
        // Decay grows with bandwidth: bisect its logarithm on the filter itself.
        double Low = FMath::Loge(1e-7), High = FMath::Loge(2.0), Decay = 0.0, Amplitude = 0.0;
        for (int32 Step = 0; Step < 48; ++Step)
        {
            const double Mid = 0.5 * (Low + High);
            Ring(Target.Hz, float(FMath::Exp(Mid)), Bank.SampleRate, Target.DecayPerS, Decay, Amplitude);
            if (FMath::Abs(Decay / Target.DecayPerS - 1.0) < 2e-4)
            {
                Low = High = Mid;
                break;
            }
            (Decay < Target.DecayPerS ? Low : High) = Mid;
        }
        Resonator.Bandwidth = float(FMath::Exp(0.5 * (Low + High)));
        Ring(Target.Hz, Resonator.Bandwidth, Bank.SampleRate, Target.DecayPerS, Decay, Amplitude);
        Resonator.ImpulseAmplitude = Amplitude;
        const double Drive = Amplitude * PulseSpectrum(Target.Hz, Bank.ContactS, Bank.SampleRate, Target.DecayPerS);
        Resonator.Gain = float(Drive > 0.0 ? Target.Amplitude / Drive : 0.0);
        Bank.Resonators.Add(Resonator);
    }
}
} // namespace McpModalSynth
