// Copyright (c) 2025 EngineWire Contributors

#include "Domains/LookDev/McpLookDev.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"

#include <limits>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpLookDevModelTest, "EngineWire.LookDev.Model", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpLookDevFitTest, "EngineWire.LookDev.Fit", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace McpLookDevTests {
FVector3d Dir(double Theta, double Phi) { return FVector3d(FMath::Sin(Theta) * FMath::Cos(Phi), FMath::Sin(Theta) * FMath::Sin(Phi), FMath::Cos(Theta)); }

// The integral of f cos over the hemisphere of lights, for one view, by midpoint quadrature in (cos theta, phi).
FVector3d Albedo(const McpLookDev::FSlab &S, const FVector3d &V, const McpLookDev::FShading &Sh = McpLookDev::FShading()) {
  constexpr int32 N = 400;
  FVector3d Sum(0);
  for (int32 I = 0; I < N; ++I) {
    const double Mu = (I + 0.5) / N;
    for (int32 J = 0; J < N; ++J) {
      Sum += McpLookDev::EvalSlab(S, Dir(FMath::Acos(Mu), 2 * PI * (J + 0.5) / N), V, Sh) * Mu;
    }
  }
  return Sum * (2 * PI / (double(N) * N));
}
} // namespace McpLookDevTests

// The model as the engine shades it: the GGX albedo table against a direct quadrature of D Vis cos at a texel centre;
// the white furnace (F0 = F90 = 1, no diffuse) closing to 1 once the multiple-scattering term is in; a diffuse-only slab
// reflecting its albedo; and the measurement's change of variables, tabulated and looked up again.
bool FMcpLookDevModelTest::RunTest(const FString &) {
  using namespace McpLookDev;
  using namespace McpLookDevTests;
  for (const FVector2d At : {FVector2d(8.5 / 32, 12.5 / 32), FVector2d(24.5 / 32, 20.5 / 32), FVector2d(16.5 / 32, 28.5 / 32)}) {
    const double NoV = At.X, R = At.Y;
    // Single scattering with F = 1, no energy compensation: the slab's lobe divided by its own weight W.
    FSlab S;
    S.Diffuse = FVector3d(0);
    S.F0 = S.F90 = FVector3d(1);
    S.Roughness = R;
    const FVector3d V(FMath::Sqrt(1 - NoV * NoV), 0, NoV);
    const double Ex = GgxEnergy(NoV, R).X;
    const double W = 1 + (1 - Ex) / Ex;
    const double Direct = Albedo(S, V).X / W;
    TestTrue(FString::Printf(TEXT("albedo table at NoV %.3f, roughness %.3f: %.4f vs quadrature %.4f"), NoV, R, Ex, Direct), FMath::Abs(Ex - Direct) < 0.01);
    // The furnace: with the compensation the lobe reflects all the light.
    const double Furnace = Albedo(S, V).X;
    TestTrue(FString::Printf(TEXT("white furnace at NoV %.3f, roughness %.3f: %.4f"), NoV, R, Furnace), FMath::Abs(Furnace - 1) < 0.015);
  }
  TestTrue(TEXT("a smooth lobe reflects all of F = 1 directly"), GgxEnergy(0.7, 0.05).X > 0.99);
  // Without energy conservation the lobe is single scattering: its albedo is the table's own. At shading quality 0
  // Vis_SmithJointApprox takes it lower (0.8179 at NoV 0.7, roughness 0.5, by a separate 600 x 600 quadrature).
  FShading Single;
  Single.bEnergyConservation = false;
  FShading Sm5 = Single; // the shader model 5 default: blendable, quality 0, no energy conservation
  Sm5.GBuffer = EGBuffer::Blendable;
  Sm5.bApproximate = true;
  FSlab White;
  White.Diffuse = FVector3d(0);
  White.F0 = White.F90 = FVector3d(1);
  White.Roughness = 0.5;
  const FVector3d V7(FMath::Sqrt(1 - 0.49), 0, 0.7);
  const double Exact = Albedo(White, V7, Single).X, Ex = GgxEnergy(0.7, 0.5).X;
  TestTrue(FString::Printf(TEXT("no energy conservation: single scattering %.4f vs table %.4f"), Exact, Ex), FMath::Abs(Exact - Ex) < 0.01);
  FShading Approx = Single;
  Approx.bApproximate = true;
  const double Low = Albedo(White, V7, Approx).X;
  TestTrue(FString::Printf(TEXT("approximate visibility: %.4f vs 0.8179"), Low), FMath::Abs(Low - 0.8179) < 0.005);
  FSlab Lambert;
  Lambert.Diffuse = FVector3d(0.6);
  Lambert.F0 = FVector3d(0.04);
  Lambert.Roughness = 0.6;
  const double Whole = Albedo(Lambert, V7, Sm5).X, Kept = Albedo(Lambert, V7).X;
  TestTrue(FString::Printf(TEXT("no energy conservation: the diffuse is not preserved (%.4f above %.4f)"), Whole, Kept), Whole > Kept + 0.01);
  FSlab Matte;
  Matte.Diffuse = FVector3d(0.8, 0.5, 0.2);
  Matte.F0 = FVector3d(0); // F0 below 2% is micro-occlusion: no specular at all
  const FVector3d A = Albedo(Matte, Dir(0.4, 0));
  TestTrue(FString::Printf(TEXT("Lambertian slab reflects its albedo (%.4f %.4f %.4f)"), A.X, A.Y, A.Z), (A - Matte.Diffuse).GetAbsMax() < 0.005);
  // Rough diffuse (EON): Lambert's albedo at the smoothest roughness, and back-scattering at a rough rim lit from the view.
  FShading Rough;
  Rough.bRoughDiffuse = true;
  FSlab Smooth = Matte;
  Smooth.Roughness = MinRoughness;
  const FVector3d SmoothA = Albedo(Smooth, Dir(0.4, 0), Rough);
  TestTrue(FString::Printf(TEXT("EON at the smoothest roughness is Lambert (%.4f)"), SmoothA.X), (SmoothA - Matte.Diffuse).GetAbsMax() < 0.01);
  FSlab Clay = Matte;
  Clay.Roughness = 0.8;
  const FVector3d Rim = Dir(FMath::DegreesToRadians(80), 0), Near = Dir(FMath::DegreesToRadians(75), 0);
  const double Retro = EvalSlab(Clay, Near, Rim, Rough).X, Flat = EvalSlab(Clay, Near, Rim).X;
  TestTrue(FString::Printf(TEXT("EON back-scatters at a rough rim (%.4f vs Lambert %.4f)"), Retro, Flat), Retro > 1.3 * Flat);
  // The blendable GBuffer: a plain dielectric and a plain metal pass through; haze lerps into the roughness.
  FSlab Plain;
  Plain.Diffuse = FVector3d(0.5, 0.3, 0.1);
  Plain.F0 = FVector3d(0.04);
  const FSlab Back = Blendable(Plain, 0.7);
  TestTrue(TEXT("blendable: a dielectric keeps its diffuse and F0"), (Back.Diffuse - Plain.Diffuse).GetAbsMax() < 1e-9 && (Back.F0 - Plain.F0).GetAbsMax() < 1e-9);
  FSlab Metal;
  Metal.Diffuse = FVector3d(0);
  Metal.F0 = FVector3d(0.95, 0.64, 0.54);
  Metal.HazeWeight = 0.25;
  Metal.Roughness = 0.2;
  Metal.HazeRoughness = 0.6;
  const FSlab MetalBack = Blendable(Metal, 0.7);
  TestTrue(TEXT("blendable: a metal keeps its F0 and loses its diffuse"), (MetalBack.F0 - Metal.F0).GetAbsMax() < 1e-9 && MetalBack.Diffuse.GetAbsMax() < 1e-9);
  TestTrue(TEXT("blendable: haze lerped into one roughness"), FMath::Abs(MetalBack.Roughness - 0.3) < 1e-9 && MetalBack.HazeWeight == 0);
  // The change of variables: a slab tabulated on the database's grid reads back near itself away from the bins' edges.
  FSlab Glossy;
  Glossy.Roughness = 0.45;
  Glossy.F0 = FVector3d(0.9, 0.6, 0.3);
  FMerl Merl;
  Merl.Tabulate([&Glossy](const FVector3d &L, const FVector3d &V) { return EvalSlab(Glossy, L, V); }, TEXT("synthetic"));
  double Worst = 0;
  for (int32 K = 0; K < 200; ++K) {
    const FVector3d L = Dir(FMath::DegreesToRadians(5 + 0.35 * K), 0.1 * K), V = Dir(FMath::DegreesToRadians(70 - 0.3 * K), 2.0 + 0.07 * K);
    FVector3d Got;
    if (Merl.Eval(L, V, Got)) {
      const FVector3d Want = EvalSlab(Glossy, L, V);
      Worst = FMath::Max(Worst, (Got - Want).GetAbsMax() / Want.GetMax());
    }
  }
  TestTrue(FString::Printf(TEXT("measurement lookup within a bin's change of a rough slab (worst %.3f)"), Worst), Worst < 0.08);
  // The theta_d bins a frame reads: 5 degrees is the 2.5 degree slice, bin 2's centre; 5.1 reads bins 2 and 3; 15 reads 7.
  TestTrue(TEXT("5 degrees reads bin 2 alone"), FMerl::ThetaDBins(5) == FIntPoint(2, 2));
  TestTrue(TEXT("5.1 degrees reads bins 2 and 3"), FMerl::ThetaDBins(5.1) == FIntPoint(2, 3));
  TestTrue(TEXT("15 degrees reads bin 7 alone"), FMerl::ThetaDBins(15) == FIntPoint(7, 7));
  TestTrue(TEXT("85 degrees reads bin 42 alone (its centre in double precision)"), FMerl::ThetaDBins(85) == FIntPoint(42, 42));
  TestTrue(TEXT("160 degrees reads bins 79 and 80"), FMerl::ThetaDBins(160) == FIntPoint(79, 80));
  // A proof frame sees the sphere in perspective: at 15 degrees its views lie 7.07 degrees either way, theta_d 3.96 to
  // 11.04, bins 3 to 11; clear of the default training slices (5: bin 2, 25: bin 12), not of a training angle of 10.
  TestTrue(FString::Printf(TEXT("the proof's views spread %.3f degrees"), ProofSpread()), FMath::Abs(ProofSpread() - 7.072) < 0.01);
  TestTrue(TEXT("a proof frame at 15 degrees reads bins 3 to 11"), FMerl::ThetaDBins(15, ProofSpread()) == FIntPoint(3, 11));
  TestTrue(TEXT("a training angle of 10 reads bins 4 and 5, inside it"), FMerl::ThetaDBins(10) == FIntPoint(4, 5));
  const FFitOptions Defaults;
  for (const double Held : Defaults.HeldOutAngles) {
    for (const double Train : Defaults.TrainAngles) {
      const FIntPoint H = FMerl::ThetaDBins(Held, ProofSpread()), T = FMerl::ThetaDBins(Train);
      TestFalse(FString::Printf(TEXT("the default proof frame at %g shares no bin with training at %g"), Held, Train), H.X <= T.Y && T.X <= H.Y);
    }
  }
  // The lookup against a file laid out by hand, as the database publishes it (three int32 sizes 90, 90, 180, then every
  // red, every green and every blue double over its channel's scale, sample (theta_h, theta_d, phi_d) at
  // phi_d + 180 (theta_d + 90 theta_h)): a flat half everywhere but at four bins, so a lookup that read the axes in
  // another order, or the channels from the wrong block, reads a half where a bin's own value should be.
  static constexpr int32 Samples = 90 * 90 * 180;
  TArray<uint8> Bytes;
  Bytes.SetNumZeroed(12 + 3 * Samples * 8);
  const int32 Sizes[3] = {90, 90, 180};
  FMemory::Memcpy(Bytes.GetData(), Sizes, sizeof(Sizes));
  const auto Put = [&Bytes](int32 Ih, int32 Id, int32 Ip, const FVector3d &Rgb) {
    const double Scales[3] = {1.0 / 1500.0, 1.15 / 1500.0, 1.66 / 1500.0};
    for (int32 C = 0; C < 3; ++C) {
      const double Raw = Rgb[C] / Scales[C];
      FMemory::Memcpy(Bytes.GetData() + 12 + (int64(C) * Samples + Ip + 180 * (Id + 90 * Ih)) * 8, &Raw, sizeof(Raw));
    }
  };
  for (int32 I = 0; I < Samples; ++I) {
    Put(I / (90 * 180), (I / 180) % 90, I % 180, FVector3d(0.5));
  }
  Put(10, 20, 30, FVector3d(0.11, 0.12, 0.13));
  Put(40, 5, 100, FVector3d(0.21, 0.22, 0.23));
  Put(30, 30, 179, FVector3d(0.31, 0.32, 0.33)); // the last phi_d bin, beside the first across the seam
  Put(30, 30, 0, FVector3d(0.71, 0.72, 0.73));
  FMerl Fixture;
  FString Why;
  TestTrue(TEXT("a file laid out by hand reads"), Fixture.Read(Bytes, TEXT("fixture.binary"), Why));
  // A light and view at (theta_h, theta_d, phi_d) in Rusinkiewicz's frame (1998), the half vector turned 1.1 rad about z.
  const auto ReadAt = [&Fixture](double Th, double Td, double Pd, FVector3d &Out) {
    const FVector3d D = Dir(Td, Pd), H(FMath::Sin(Th), 0, FMath::Cos(Th));
    const FVector3d L(D.X * FMath::Cos(Th) + D.Z * FMath::Sin(Th), D.Y, -D.X * FMath::Sin(Th) + D.Z * FMath::Cos(Th));
    const FQuat Turn(FVector::UpVector, 1.1);
    return Fixture.Eval(Turn.RotateVector(L), Turn.RotateVector(H * (2 * (L | H)) - L), Out);
  };
  // Bin centres at the database's exact angles: the engine's PI is a float, 3e-8 off, which puts a centre a millionth of a
  // bin beside it and blends in a little of the flat half around it.
  static constexpr double Pi = 3.141592653589793238462643383279502884, HalfPi = Pi / 2;
  const auto Centre = [](int32 Ih, int32 Id, double Ip) { return FVector3d(FMath::Square((Ih + 0.5) / 90) * HalfPi, (Id + 0.5) / 90 * HalfPi, (Ip + 0.5) / 180 * Pi); };
  const TPair<FVector3d, FVector3d> Cases[3] = {{Centre(10, 20, 30), FVector3d(0.11, 0.12, 0.13)}, {Centre(40, 5, 100), FVector3d(0.21, 0.22, 0.23)},
                                                {Centre(30, 30, 179.25), FVector3d(0.41, 0.42, 0.43)}}; // a quarter of the way across the seam
  for (const TPair<FVector3d, FVector3d> &Case : Cases) {
    FVector3d Got;
    const bool bRead = ReadAt(Case.Key.X, Case.Key.Y, Case.Key.Z, Got);
    TestTrue(FString::Printf(TEXT("the bin at %.4f %.4f %.4f reads %.2f %.2f %.2f (got %.4f %.4f %.4f)"), Case.Key.X, Case.Key.Y, Case.Key.Z, Case.Value.X, Case.Value.Y,
                             Case.Value.Z, Got.X, Got.Y, Got.Z), bRead && (Got - Case.Value).GetAbsMax() < 1e-6);
  }
  // A negative sample is the database's mark for one not measured and still reads; one that is not a finite number is
  // refused, since the fit would turn it into an infinite cost and keep a slab from it.
  Put(50, 50, 50, FVector3d(-1.0));
  FMerl Marked;
  TestTrue(TEXT("a sample marked not measured (negative) still reads"), Marked.Read(Bytes, TEXT("fixture.binary"), Why));
  for (const double Bad : {std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN()}) {
    Put(60, 10, 90, FVector3d(0.5, Bad, 0.5));
    FMerl Refused;
    FString RefusedWhy;
    const bool bRead = Refused.Read(Bytes, TEXT("fixture.binary"), RefusedWhy);
    TestTrue(FString::Printf(TEXT("a sample of %f is refused (%s)"), Bad, *RefusedWhy), !bRead && RefusedWhy.Contains(TEXT("not a finite number")));
    Put(60, 10, 90, FVector3d(0.5));
  }
  return true;
}

// Levenberg-Marquardt recovers a slab from its own tabulated measurement (two lobes, coloured F0, tinted diffuse), and
// the held-out error of the recovered slab is no more than the truth's own.
bool FMcpLookDevFitTest::RunTest(const FString &) {
  using namespace McpLookDev;
  FSlab Truth;
  Truth.Diffuse = FVector3d(0.35, 0.12, 0.05);
  Truth.F0 = FVector3d(0.05, 0.05, 0.06);
  Truth.F90 = FVector3d(1, 1, 1);
  Truth.Roughness = 0.18;
  Truth.HazeWeight = 0.3;
  Truth.HazeRoughness = 0.55;
  FMerl Merl;
  Merl.Tabulate([&Truth](const FVector3d &L, const FVector3d &V) { return EvalSlab(Truth, L, V); }, TEXT("synthetic"));
  FFitOptions Options;
  FFitReport Report;
  FString Why;
  TestTrue(TEXT("fit runs"), Fit(Merl, Options, Report, Why));
  const FSlab &S = Report.Slab;
  const FString Got = FString::Printf(TEXT("fit: %d samples, %d starts, %d iterations, %.2f s; train %.5f, held out %.5f; diffuse %.3f %.3f %.3f, F0 %.3f, roughness %.3f, haze %.3f at %.3f"),
                          Report.Samples, Report.Starts, Report.Iterations, Report.Seconds, Report.TrainError, Report.HeldOutError, S.Diffuse.X, S.Diffuse.Y, S.Diffuse.Z, S.F0.Y,
                          S.Roughness, S.HazeWeight, S.HazeRoughness);
  AddInfo(Got);
  // The floor is the truth's own error against its table: the engine's slab is not reciprocal (its energy terms follow
  // the view alone), while the database stores one sample for a light and view and for the two swapped.
  const double Floor = McpLookDev::Error(Merl, Truth, Options.HeldOutAngles, Options.Tau, Options.Shading);
  TestTrue(FString::Printf(TEXT("held-out error at the truth's own floor %.5f: "), Floor) + Got, Report.HeldOutError <= Floor * 1.02 + 1e-3);
  TestTrue(TEXT("diffuse recovered: ") + Got, (S.Diffuse - Truth.Diffuse).GetAbsMax() < 0.02);
  // The two lobes are interchangeable (weight w at r2 is weight 1 - w at r1): either labelling is the same slab.
  const bool bSame = FMath::Abs(S.Roughness - Truth.Roughness) < 0.02 && FMath::Abs(S.HazeWeight - Truth.HazeWeight) < 0.05 && FMath::Abs(S.HazeRoughness - Truth.HazeRoughness) < 0.05;
  const bool bSwapped = FMath::Abs(S.HazeRoughness - Truth.Roughness) < 0.02 && FMath::Abs(1 - S.HazeWeight - Truth.HazeWeight) < 0.05 && FMath::Abs(S.Roughness - Truth.HazeRoughness) < 0.05;
  TestTrue(TEXT("lobes recovered: ") + Got, bSame || bSwapped);
  // On the blendable GBuffer (as shader model 5 shades it) a metal's F0 and its one roughness come back from its own table.
  FFitOptions OnBlendable;
  OnBlendable.Shading.GBuffer = EGBuffer::Blendable;
  OnBlendable.Shading.bEnergyConservation = false;
  OnBlendable.Shading.bApproximate = true;
  FSlab Metal;
  Metal.Diffuse = FVector3d(0);
  Metal.F0 = FVector3d(0.91, 0.62, 0.48);
  Metal.Roughness = 0.3;
  FMerl MetalTable;
  MetalTable.Tabulate([&Metal, &OnBlendable](const FVector3d &L, const FVector3d &V) { return EvalSlab(Metal, L, V, OnBlendable.Shading); }, TEXT("synthetic-metal"));
  FFitReport MetalFit;
  TestTrue(TEXT("blendable fit runs"), Fit(MetalTable, OnBlendable, MetalFit, Why));
  const FString MetalGot = FString::Printf(TEXT("F0 %.3f %.3f %.3f, roughness %.3f, starts %d"), MetalFit.Slab.F0.X, MetalFit.Slab.F0.Y, MetalFit.Slab.F0.Z, MetalFit.Slab.Roughness, MetalFit.Starts);
  TestTrue(TEXT("blendable metal recovered: ") + MetalGot, (MetalFit.Slab.F0 - Metal.F0).GetAbsMax() < 0.03 && FMath::Abs(MetalFit.Slab.Roughness - Metal.Roughness) < 0.02 && MetalFit.Starts == 4);
  return true;
}
#endif
