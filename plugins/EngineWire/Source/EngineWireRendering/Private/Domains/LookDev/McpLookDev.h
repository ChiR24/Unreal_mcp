// Copyright (c) 2025 EngineWire Contributors
// Measured materials (build_environment compile_measured_material, audit_measured_material): a measured BRDF from the
// MERL database (Matusik et al. 2003) fitted to a Substrate slab and held to the measurement in the frame.
//  - The measurement: 90 x 90 x 180 samples per channel over Rusinkiewicz's half and difference angles (theta_h on a
//    square-root scale, theta_d, phi_d over half a turn by reciprocity), each channel's published scale, read
//    trilinearly between bin centres.
//  - The model: the slab as Unreal 5.8 shades it under a directional light with Substrate on, on the renderer's own
//    path (FShading): Lambert diffuse, or with rough diffuse on the engine's EON (energy-preserving Oren-Nayar,
//    Portsmouth et al. 2025) at 0.4 the slab's roughness; a GGX lobe (D_GGX; the exact height-correlated Smith
//    visibility, or its linear approximation at shading quality 0; Schlick between F0 and F90 with F90 scaled by the
//    specular micro-occlusion saturate(50 max(F0))); with energy conservation, its multiple-scattering compensation and
//    energy preservation from the GGX directional albedo (Kulla and Conty 2017, as the engine tabulates it, computed
//    here by quadrature over the visible normals; per channel, or from max(F0) at shading quality 0); a second GGX lobe
//    (haze) lerped in by its weight; the diffuse scaled by the lerped specular's energy preservation.
//  - The fit: Levenberg-Marquardt (Marquardt 1963, diagonal scaling) over the slab's parameters, each mapped to its range
//    by a logistic, from several starts, minimising per channel the difference of log(1 + f cos(theta_i) / Tau) between
//    model and measurement over the pixels of sphere frames lit at the training light angles only (the angle between
//    light and view: each such frame, seen from far away, is one theta_d slice of the measurement), each sample weighted
//    by the pixels it stands for.
//  - The proof: a sphere drawn by the engine with the fitted material under one directional light at each held-out
//    light angle, in a preview scene with nothing else in it, against the measurement drawn per pixel (the sphere's
//    normal and view known exactly), and against the model drawn the same way: HDR-FLIP of each. The camera sees the
//    sphere in perspective, so a proof frame reads theta_d over its angle +- ProofSpread / 2: held out means none of
//    those bins is one a training slice reads. The threshold is the measurement's own: the FLIP of its frame against
//    itself an exposure tolerance brighter.
#pragma once

#include "CoreMinimal.h"

class FJsonObject;
class FJsonValue;
class UEngineWireSubsystem;
class FMcpBridgeWebSocket;
class UMaterial;
class UMaterialInstanceConstant;

namespace McpLookDev {
inline const TCHAR *const Folder = TEXT("/Game/EngineWire/LookDev");

// A MERL measurement: linear BRDF (1/sr) per channel.
class FMerl {
public:
  bool Load(const FString &Path, FString &OutWhy);
  // Load's reading of the file's bytes (Path names it in OutWhy and gives the material's name).
  bool Read(TConstArrayView<uint8> Bytes, const FString &Path, FString &OutWhy);
  // The BRDF for unit directions toward the light (L) and the viewer (V) in the surface frame (z up); false where the
  // measurement holds no sample there (either below the surface, or a sample the database marks missing).
  bool Eval(const FVector3d &L, const FVector3d &V, FVector3d &Out) const;
  const FString &Name() const { return MaterialName; }
  // The theta_d bins Eval reads for light and view LightAngle degrees apart (the theta_d = LightAngle / 2 slice): X to
  // Y, one bin at a bin's centre, else the two either side; Spread widens it to every angle within Spread of LightAngle.
  // Frames whose bins overlap share measured data.
  static FIntPoint ThetaDBins(double LightAngle, double Spread = 0);
  // A measurement tabulated from a BRDF at the centre of each of the database's bins (a synthetic material, for tests).
  void Tabulate(TFunctionRef<FVector3d(const FVector3d &L, const FVector3d &V)> Brdf, const FString &Name);

private:
  TArray<double> Data; // 3 x 90 x 90 x 180
  FString MaterialName;
};

// The slab's parameters, as the material takes them.
struct FSlab {
  FVector3d Diffuse = FVector3d(0.5), F0 = FVector3d(0.04), F90 = FVector3d(1);
  double Roughness = 0.5, HazeWeight = 0, HazeRoughness = 0.5;
};
constexpr double MinRoughness = 0.02; // SUBSTRATE_MIN_GGX_ROUGHNESS

// How the engine carries the slab from the base pass to its lights. Adaptive: the slab itself (the bitstream GBuffer of
// shader model 6 desktop platforms). Blendable: the legacy GBuffer (shader model 5 and mobile), the slab exported as
// one lobe (haze lerped into the roughness, F90 baked into F0 at the pixel's view, F0 split into metallic and specular,
// base colour lerped from the diffuse to F0 by metallic) and read back as a slab with F90 = 1.
enum class EGBuffer : uint8 { Adaptive, Blendable };
// The renderer's path for the slab: its GBuffer; energy conservation (USE_ENERGY_CONSERVATION: on with the adaptive
// GBuffer, on the blendable one only where the project sets r.Material.EnergyConservation); and the shading quality
// (r.Substrate.ShadingQuality 0, approximate: Vis_SmithJointApprox and achromatic energy terms); and rough diffuse
// (r.Substrate.RoughDiffuse, on by default on desktop platforms: EON in place of Lambert).
struct FShading {
  EGBuffer GBuffer = EGBuffer::Adaptive;
  bool bEnergyConservation = true;
  bool bApproximate = false;
  bool bRoughDiffuse = false;
};
// The path this editor's renderer takes.
FShading PlatformShading();
const TCHAR *GBufferName(EGBuffer G);
const TCHAR *QualityName(const FShading &Sh);
// The slab as the blendable GBuffer gives it back for a view at NoV.
FSlab Blendable(const FSlab &S, double NoV);

// The GGX directional albedo with F = 1 (x) and its Schlick weight (y) at (NoV, roughness), as the engine's table holds it.
FVector2d GgxEnergy(double NoV, double Roughness);
// The slab's BRDF (1/sr, without the cosine) for unit L and V in the surface frame.
FVector3d EvalSlab(const FSlab &S, const FVector3d &L, const FVector3d &V, const FShading &Sh = FShading());

struct FFitOptions {
  TArray<double> TrainAngles = {5, 25, 45, 65, 85}; // degrees between the light and the view
  TArray<double> HeldOutAngles = {15, 35, 55, 75};  // never seen by the fit
  double Tau = 0.001;
  int32 MaxIterations = 60;
  FShading Shading; // the path the fit is made to
};
struct FFitReport {
  FSlab Slab;
  double TrainError = 0, HeldOutError = 0; // RMS of the compressed residual
  int32 Samples = 0, HeldOutSamples = 0, Iterations = 0, Starts = 0;
  double Seconds = 0;
};
// False, with why, when the fit has nothing to stand on or its best cost is not a finite number (nothing to keep).
bool Fit(const FMerl &Merl, const FFitOptions &Options, FFitReport &Out, FString &OutWhy);
// The compressed residual of a slab against the measurement, RMS over the pixels of the frames at the given light angles
// that hold measured samples (a frame with none is no measurement of zero error; OutSamples counts the samples).
double Error(const FMerl &Merl, const FSlab &Slab, const TArray<double> &Angles, double Tau, const FShading &Sh, int32 *OutSamples = nullptr);
// Every frame at Angles (Field names them) holds measured samples whose compressed values are finite numbers at Tau;
// false with OutWhy naming the first angle that does not, as nothing measured there could be fitted or judged.
bool FramesMeasured(const FMerl &Merl, const TArray<double> &Angles, double Tau, const TCHAR *Field, FString &OutWhy);

// Materials: the shared slab parent (made or brought up to date) and the kept instance, MI_Measured_<Name, - as _>.
// False, with why, where the engine has no Substrate slab with a haze lobe or the project has Substrate off.
bool SlabAvailable(FString &OutWhy);
FString SlabParentPackage();
FString SlabInstancePackage(const FString &Name);
// Whether compile may keep Name's instance: nothing at its path, or an instance of M_LookDevSlab an earlier compile
// kept; anything else there is refused (OutCode ASSET_EXISTS, or McpCheckNewAssetPath's), never written over.
bool SlabInstanceFree(const FString &Name, FString &OutWhy, FString &OutCode);
UMaterial *SlabParent(FString &OutWhy);
// The kept instance, made in memory when missing (bOutMade).
UMaterialInstanceConstant *SlabInstance(const FString &Name, bool &bOutMade, FString &OutWhy);
// The slab written to Mi as an instance of Parent and saved. When the save fails Mi is put back as it was (one bMade
// is dropped again) and the answer is false.
bool KeepSlab(UMaterialInstanceConstant &Mi, bool bMade, UMaterial &Parent, const FSlab &Slab);
void WriteSlab(UMaterialInstanceConstant &Mi, const FSlab &Slab);
bool ReadSlab(const UMaterialInstanceConstant &Mi, FSlab &Out);

// The proof frames: per held-out light angle, the engine's sphere, the measurement's and the model's, judged by HDR-FLIP.
struct FFrameJudge {
  double Angle = 0;
  double FlipTolerance = 0;                 // the measurement against itself ExposureTolerance brighter
  double FlipMeasured = 0, FlipModel = 0;   // mean HDR-FLIP of the engine's frame against the measurement and the model
  double FlipModelVsMeasured = 0;           // the fit's own error, drawn
  double Ratio = 0;                         // engine over model radiance, summed over the sphere
  int32 Pixels = 0;
  TArray<FString> Files;                    // the frames written, engine, measured and model
};
// The proof frame's camera sees the sphere in perspective: its pixels' views lie within this many degrees of the
// camera's axis, so the light and the view of a frame at Angle are Angle +- ProofSpread() apart.
double ProofSpread();
// What the proof draws at each held-out light (McpLookDevRequest.cpp, ReadJudge).
struct FJudgeOptions {
  TArray<double> Angles = {15, 35, 55, 75};
  double Tolerance = 0.1, Threshold = -1; // Threshold below 0: each frame's own (the measurement Tolerance brighter)
  double Tau = 0.001;
  int32 Size = 256;
  FString FramesDir; // empty: no frame written
};
// FramesDir set: the three frames are written there as linear PFM, <measurement>_<Index>_<angle>_engine/measured/model.
bool Judge(UMaterialInstanceConstant &Mi, const FMerl &Merl, const FSlab &Slab, const FShading &Sh, int32 Index, const FJudgeOptions &Options, FFrameJudge &Out, FString &OutWhy);

// The audit of Payload's material against Merl, the measurement already loaded (compile proves the fit against the very
// measurement it was fitted to); Audit loads Payload's measurement first.
TSharedPtr<FJsonObject> AuditAgainst(const FMerl &Merl, const TSharedPtr<FJsonObject> &Payload, FString &OutWhy, FString &OutCode);
TSharedPtr<FJsonObject> Audit(const TSharedPtr<FJsonObject> &Payload, FString &OutWhy, FString &OutCode);

// McpLookDevRequest.cpp: what both actions read and report.
namespace Request {
TSharedPtr<FJsonValue> Json3(const FVector3d &V);
TSharedPtr<FJsonObject> DescribeSlab(const FSlab &S);
// The renderer's path the model follows.
void DescribeShading(FJsonObject &O, const FShading &Sh);
// At most this many light angles a list: the fit's samples, its Jacobian per start and the proof's renders grow with each.
constexpr int32 MaxAngles = 16;
// Field's light angles in degrees (1 to 160, each once, at most MaxAngles), Out kept when it is absent.
bool ReadAngles(const TSharedPtr<FJsonObject> &Payload, const TCHAR *Field, TArray<double> &Out, FString &OutWhy);
// The proof's options, each held to its range (refused, never clamped): exposureTolerance, flipThreshold, frameSize,
// tau, heldOutLightAngles and framesDir. Both actions read them before anything is fitted, drawn or written.
bool ReadJudge(const TSharedPtr<FJsonObject> &Payload, FJudgeOptions &Out, FString &OutWhy, FString &OutCode);
// 1 to 64 letters, digits, '_' and '-'.
bool ValidName(const FString &Name);
// The MERL file named by measurement; OutCode says what is wrong with it. A path-restricted caller reads only a file
// inside the project folder (PATH_NOT_PERMITTED).
bool LoadMeasurement(const TSharedPtr<FJsonObject> &Payload, FMerl &Out, FString &OutWhy, FString &OutCode);
// framesDir as a folder in the project (project-relative, or absolute inside the project folder), empty when not given;
// outside the project, false with OutWhy and OutCode SECURITY_VIOLATION. The frames' writer makes it when missing.
bool ReadFramesDir(const TSharedPtr<FJsonObject> &Payload, FString &OutDir, FString &OutWhy, FString &OutCode);
// Field as a whole number from Min to Max, InOut kept when it is absent; false with OutWhy otherwise.
bool ReadWhole(const TSharedPtr<FJsonObject> &Payload, const TCHAR *Field, int32 Min, int32 Max, int32 &InOut, FString &OutWhy);
} // namespace Request
} // namespace McpLookDev

namespace McpLookDevHandlers {
bool HandleLookDev(UEngineWireSubsystem &Bridge, const FString &RequestId, const TSharedPtr<FJsonObject> &Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
}
