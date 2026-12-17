// Copyright (c) 2025 EngineWire Contributors

#if MCP_HAS_EIGEN_HEADERS

#include "Domains/Audio/Modal/McpModalMeasure.h"
#include "Domains/Audio/McpAudioFft.h"

PRAGMA_DEFAULT_VISIBILITY_START
THIRD_PARTY_INCLUDES_START
#include <Eigen/Dense>
THIRD_PARTY_INCLUDES_END
PRAGMA_DEFAULT_VISIBILITY_END

namespace McpModalMeasure
{
namespace
{
constexpr double Ln1000 = 6.907755278982137;

// Hz of the largest bin of Magnitude within [Low, High], placed by a parabola through its log neighbours.
bool PeakNear(const TArray<double>& Magnitude, int32 Size, double SampleRate, double Low, double High, double& OutHz)
{
    const int32 From = FMath::Max(1, FMath::FloorToInt(Low * Size / SampleRate)), To = FMath::Min(Size / 2 - 2, FMath::CeilToInt(High * Size / SampleRate));
    int32 Best = INDEX_NONE;
    for (int32 K = From; K <= To; ++K)
    {
        if (Best == INDEX_NONE || Magnitude[K] > Magnitude[Best])
        {
            Best = K;
        }
    }
    // A peak at the edge of the range is a neighbour's flank, not this mode.
    if (Best == INDEX_NONE || Best == From || Best == To || Magnitude[Best] <= 0.0)
    {
        return false;
    }
    const double A = FMath::Loge(FMath::Max(Magnitude[Best - 1], 1e-300)), B = FMath::Loge(Magnitude[Best]), C = FMath::Loge(FMath::Max(Magnitude[Best + 1], 1e-300));
    const double Den = A - 2.0 * B + C;
    const double Offset = FMath::Abs(Den) > 1e-300 ? FMath::Clamp(0.5 * (A - C) / Den, -0.5, 0.5) : 0.0;
    OutHz = (Best + Offset) * SampleRate / Size;
    return true;
}

// What the fitted modes leave over from Start to the end of the render, and the sound's energy there: each mode carried
// from sample to sample by its complex rotation, set again from its closed form each block so rounding cannot drift.
void Leftover(TConstArrayView<float> Samples, int32 Start, int32 Span, const Eigen::VectorXd& Theta, int32 K, double& OutLeft, double& OutEnergy)
{
    constexpr int32 Block = 4096;
    TArray<double> Model;
    OutLeft = OutEnergy = 0.0;
    for (int32 From = Start; From < Samples.Num(); From += Block)
    {
        const int32 Count = FMath::Min(Block, Samples.Num() - From);
        Model.Init(0.0, Count);
        const double T0 = double(From - Start) / Span;
        for (int32 M = 0; M < K; ++M)
        {
            const double W = Theta(4 * M), G = Theta(4 * M + 1), A = Theta(4 * M + 2), B = Theta(4 * M + 3);
            const double Fade = FMath::Exp(-G * T0), StepFade = FMath::Exp(-G / Span);
            const double StepRe = StepFade * FMath::Cos(W / Span), StepIm = StepFade * FMath::Sin(W / Span);
            double Re = Fade * FMath::Cos(W * T0), Im = Fade * FMath::Sin(W * T0);
            for (int32 N = 0; N < Count; ++N)
            {
                Model[N] += A * Re + B * Im; // e^(-G t) (A cos W t + B sin W t)
                const double NextRe = Re * StepRe - Im * StepIm;
                Im = Re * StepIm + Im * StepRe;
                Re = NextRe;
            }
        }
        for (int32 N = 0; N < Count; ++N)
        {
            const double Sample = Samples[From + N];
            OutLeft += FMath::Square(Sample - Model[N]);
            OutEnergy += Sample * Sample;
        }
    }
}
} // namespace

double PeakDb(const TArray<float>& Samples)
{
    float Peak = 0.f;
    for (const float Sample : Samples)
    {
        Peak = FMath::Max(Peak, FMath::Abs(Sample));
    }
    return 20.0 * FMath::LogX(10.0, FMath::Max(double(Peak), 1e-12));
}

FReading Measure(const FSpan& In, double SampleRate, const TArray<McpModalSynth::FTarget>& Targets)
{
    FReading Reading;
    Reading.Modes.SetNum(Targets.Num());
    const TConstArrayView<float> Samples = In.Samples;
    const int32 Length = FMath::Min(In.SpectrumFrames, Samples.Num()), K = Targets.Num();
    // The fitted span: past the contact pulse and the envelope's easing after it, long enough to part close modes.
    const int32 Start = FMath::CeilToInt32(In.ContactS * SampleRate) + FMath::Min(1024, Length / 8);
    if (K == 0)
    {
        Reading.Unread = TEXT("there are no modes to read");
        return Reading;
    }
    if (Length < 2048 || Length - Start < 1024)
    {
        Reading.Unread = FString::Printf(TEXT("the render holds %d frames past the %.2f ms contact and its easing, too few to read modes from"),
                                         FMath::Max(Samples.Num() - Start, 0), 1000.0 * In.ContactS);
        return Reading;
    }
    // Starting frequencies: the Hann-windowed spectrum's peak near each expected mode, zero padded four times.
    const int32 Fine = McpAudioFft::SizeFor(4 * Length);
    TArray<double> Re, Im;
    Re.Init(0.0, Fine);
    Im.Init(0.0, Fine);
    for (int32 N = 0; N < Length; ++N)
    {
        Re[N] = Samples[N] * 0.5 * (1.0 - FMath::Cos(2.0 * PI * N / (Length - 1)));
    }
    McpAudioFft::Transform(Re, Im, false);
    TArray<double> Magnitude;
    Magnitude.SetNumUninitialized(Fine / 2);
    for (int32 Bin = 0; Bin < Fine / 2; ++Bin)
    {
        Magnitude[Bin] = FMath::Sqrt(Re[Bin] * Re[Bin] + Im[Bin] * Im[Bin]);
    }
    const double Resolution = SampleRate / Length;

    const int32 Span = FMath::Min(Length - Start, K > 32 ? 8192 : 16384);
    const int32 P = 4 * K; // per mode: w, g (frequency and decay over the span), a, b (cosine and sine amplitudes)
    using FMat = Eigen::MatrixXd;
    using FVec = Eigen::VectorXd;
    FVec Theta = FVec::Zero(P);
    for (int32 M = 0; M < K; ++M)
    {
        const McpModalSynth::FTarget& Target = Targets[M];
        const double Below = M > 0 ? Target.Hz - Targets[M - 1].Hz : Target.Hz;
        const double Above = M + 1 < K ? Targets[M + 1].Hz - Target.Hz : SampleRate / 2 - Target.Hz;
        const double Search = FMath::Min(FMath::Max(0.01 * Target.Hz, 4.0 * Resolution), 0.5 * FMath::Min(Below, Above));
        double Hz = Target.Hz;
        PeakNear(Magnitude, Fine, SampleRate, Target.Hz - Search, Target.Hz + Search, Hz);
        Theta(4 * M) = 2.0 * PI * Hz / SampleRate * Span;
        Theta(4 * M + 1) = Target.DecayPerS / SampleRate * Span;
    }
    FVec Y(Span);
    for (int32 N = 0; N < Span; ++N)
    {
        Y(N) = Samples[Start + N];
    }
    if (Y.squaredNorm() <= 0.0)
    {
        Reading.Unread = FString::Printf(TEXT("the render is silent from %.0f ms, past the strike"), 1000.0 * Start / SampleRate);
        return Reading;
    }
    // The model's samples and, with bJacobian, its derivatives in every parameter.
    FMat J(Span, P);
    FVec Model(Span);
    auto Evaluate = [&](const FVec& At, bool bJacobian)
    {
        Model.setZero();
        for (int32 M = 0; M < K; ++M)
        {
            const double W = At(4 * M), G = At(4 * M + 1), A = At(4 * M + 2), B = At(4 * M + 3);
            for (int32 N = 0; N < Span; ++N)
            {
                const double T = double(N) / Span, E = FMath::Exp(-G * T), C = FMath::Cos(W * T), S = FMath::Sin(W * T);
                const double Value = E * (A * C + B * S);
                Model(N) += Value;
                if (bJacobian)
                {
                    J(N, 4 * M) = E * T * (-A * S + B * C);
                    J(N, 4 * M + 1) = -T * Value;
                    J(N, 4 * M + 2) = E * C;
                    J(N, 4 * M + 3) = E * S;
                }
            }
        }
    };
    // The amplitudes for the starting frequencies and decays, by linear least squares.
    {
        Evaluate(Theta, true);
        FMat Basis(Span, 2 * K);
        for (int32 M = 0; M < K; ++M)
        {
            Basis.col(2 * M) = J.col(4 * M + 2);
            Basis.col(2 * M + 1) = J.col(4 * M + 3);
        }
        FMat Normal = Basis.transpose() * Basis;
        Normal.diagonal().array() += 1e-12 * Normal.diagonal().maxCoeff();
        const FVec Ab = Normal.ldlt().solve(Basis.transpose() * Y);
        for (int32 M = 0; M < K; ++M)
        {
            Theta(4 * M + 2) = Ab(2 * M);
            Theta(4 * M + 3) = Ab(2 * M + 1);
        }
    }
    Evaluate(Theta, true);
    double Cost = (Y - Model).squaredNorm(), Lambda = 1e-3;
    for (int32 Iteration = 0; Iteration < 60; ++Iteration)
    {
        const FVec Residual = Y - Model;
        const FMat Normal = J.transpose() * J;
        const FVec Gradient = J.transpose() * Residual;
        bool bStepped = false;
        for (int32 Try = 0; Try < 12 && !bStepped; ++Try)
        {
            FMat Damped = Normal;
            Damped.diagonal().array() += Lambda * Normal.diagonal().array() + 1e-300;
            const FVec Step = Damped.ldlt().solve(Gradient);
            const FVec Next = Theta + Step;
            Evaluate(Next, false);
            const double NextCost = (Y - Model).squaredNorm();
            if (NextCost < Cost)
            {
                const double Gain = (Cost - NextCost) / Cost;
                Theta = Next;
                Cost = NextCost;
                Lambda = FMath::Max(Lambda / 3.0, 1e-12);
                bStepped = true;
                if (Gain < 1e-12)
                {
                    Iteration = 60;
                }
            }
            else
            {
                Lambda *= 4.0;
            }
        }
        if (!bStepped)
        {
            break;
        }
        Evaluate(Theta, true);
    }
    double Unexplained = 0.0, Present = 0.0;
    Leftover(Samples, Start, Span, Theta, K, Unexplained, Present);
    Reading.ResidualShare = Unexplained / Present;
    Reading.FitFromS = Start / SampleRate;
    Reading.FitSeconds = Span / SampleRate;
    Reading.ResidualSeconds = (Samples.Num() - Start) / SampleRate;
    double Loudest = 0.0;
    for (int32 M = 0; M < K; ++M)
    {
        FHeard& Heard = Reading.Modes[M];
        Heard.Hz = Theta(4 * M) / Span * SampleRate / (2.0 * PI);
        Heard.DecayPerS = Theta(4 * M + 1) / Span * SampleRate;
        Heard.T60 = Heard.DecayPerS > 0.0 ? Ln1000 / Heard.DecayPerS : 0.0;
        Heard.Amplitude = FMath::Sqrt(FMath::Square(Theta(4 * M + 2)) + FMath::Square(Theta(4 * M + 3))) * FMath::Exp(Heard.DecayPerS * Start / SampleRate);
        Loudest = FMath::Max(Loudest, Heard.Amplitude);
    }
    for (int32 M = 0; M < K; ++M)
    {
        FHeard& Heard = Reading.Modes[M];
        Heard.bFound = Loudest > 0.0 && Heard.Amplitude >= 1e-3 * Loudest && Heard.DecayPerS > 0.0 && FMath::Abs(Heard.Hz / Targets[M].Hz - 1.0) <= 0.02;
        Heard.Db = Loudest > 0.0 ? 20.0 * FMath::LogX(10.0, FMath::Max(Heard.Amplitude / Loudest, 1e-12)) : -240.0;
    }
    return Reading;
}
} // namespace McpModalMeasure

#endif
