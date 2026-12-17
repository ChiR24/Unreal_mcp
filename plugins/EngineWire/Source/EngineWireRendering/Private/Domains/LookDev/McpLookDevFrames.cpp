// Copyright (c) 2025 EngineWire Contributors
// The proof frames (McpLookDev.h). A preview world with nothing in it but a finely tessellated sphere (its vertex normals
// the sphere's own) wearing the fitted instance and one directional light: no sky, no atmosphere, no shadow, a point
// source (no source angle), illuminance pi lux, so a white Lambertian surface reads 1. The engine draws the sphere's
// scene colour, unexposed; for each pixel whose ray meets the sphere (inside 98.5% of its radius, clear of the
// silhouette's facets) the measurement and the model are drawn from the same ray: f(L, V) E cos(theta_i) in the
// sphere's tangent frame there. Pixels the measurement has no sample for are left out of all three.
#include "Domains/LookDev/McpLookDev.h"
#include "Domains/Inspect/Look/McpLookCamera.h"
#include "Foundation/BridgeHelpers/Security/McpProjectFileWrite.h"
#include "Foundation/Image/McpFlip.h"

#include "Components/DirectionalLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Misc/App.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "PreviewScene.h"
#include "StaticMeshAttributes.h"
#include "UObject/Package.h"

namespace McpLookDev {
namespace LookDevFrames {
constexpr double Radius = 50, Distance = 400, Illuminance = PI;
constexpr double OrthoWidth = 2 * Radius / 0.9; // the sphere fills 90% of the parallel-view frame across
constexpr int32 Segments = 256, Rings = 128;

UStaticMesh *Sphere() {
  FMeshDescription Desc;
  FStaticMeshAttributes Attributes(Desc);
  Attributes.Register();
  TVertexAttributesRef<FVector3f> Positions = Attributes.GetVertexPositions();
  TVertexInstanceAttributesRef<FVector3f> Normals = Attributes.GetVertexInstanceNormals(), Tangents = Attributes.GetVertexInstanceTangents();
  TVertexInstanceAttributesRef<float> Signs = Attributes.GetVertexInstanceBinormalSigns();
  TVertexInstanceAttributesRef<FVector2f> Uvs = Attributes.GetVertexInstanceUVs();
  TArray<FVertexID> Ids;
  TArray<FVector3f> Dirs;
  for (int32 R = 0; R <= Rings; ++R) {
    const double Theta = PI * R / Rings;
    for (int32 S = 0; S <= Segments; ++S) {
      const double Phi = 2 * PI * S / Segments;
      const FVector3f N(float(FMath::Sin(Theta) * FMath::Cos(Phi)), float(FMath::Sin(Theta) * FMath::Sin(Phi)), float(FMath::Cos(Theta)));
      Ids.Add(Desc.CreateVertex());
      Positions[Ids.Last()] = N * float(Radius);
      Dirs.Add(N);
    }
  }
  const FPolygonGroupID Group = Desc.CreatePolygonGroup();
  const auto Corner = [&](int32 I) {
    const FVertexInstanceID V = Desc.CreateVertexInstance(Ids[I]);
    const FVector3f N = Dirs[I];
    const FVector3f T = FMath::Abs(N.Z) < 0.999f ? (FVector3f(0, 0, 1) ^ N).GetSafeNormal() : FVector3f(1, 0, 0);
    Normals[V] = N;
    Tangents[V] = T;
    Signs[V] = 1.f;
    Uvs.Set(V, 0, FVector2f(float(I % (Segments + 1)) / Segments, float(I / (Segments + 1)) / Rings));
    return V;
  };
  const auto Triangle = [&](int32 A, int32 B, int32 C) {
    if (Dirs[A] != Dirs[B] && Dirs[B] != Dirs[C] && Dirs[A] != Dirs[C]) {
      Desc.CreateTriangle(Group, {Corner(A), Corner(B), Corner(C)}); // clockwise seen from outside: Unreal's front face
    }
  };
  for (int32 R = 0; R < Rings; ++R) {
    for (int32 S = 0; S < Segments; ++S) {
      const int32 A = R * (Segments + 1) + S, B = A + 1, C = A + Segments + 1, D = C + 1;
      Triangle(A, B, C);
      Triangle(B, D, C);
    }
  }
  UStaticMesh *Mesh = NewObject<UStaticMesh>(GetTransientPackage(), NAME_None, RF_Transient);
  Mesh->GetStaticMaterials().Add(FStaticMaterial());
  UStaticMesh::FBuildMeshDescriptionsParams Params;
  Params.bMarkPackageDirty = false;
  Params.bBuildSimpleCollision = false;
  Params.bCommitMeshDescription = false;
  Params.bFastBuild = true;
  return Mesh->BuildFromMeshDescriptions({&Desc}, Params) ? Mesh : nullptr;
}
// Portable float map: a text header, then rows bottom to top of little-endian RGB floats.
bool WritePfm(const FString &Path, const TArray<FLinearColor> &Pixels, const FIntPoint &Size) {
  const FTCHARToUTF8 Header(*FString::Printf(TEXT("PF\n%d %d\n-1.0\n"), Size.X, Size.Y));
  TArray<uint8> Bytes;
  Bytes.Append(reinterpret_cast<const uint8 *>(Header.Get()), Header.Length());
  for (int32 Y = Size.Y - 1; Y >= 0; --Y) {
    for (int32 X = 0; X < Size.X; ++X) {
      const FLinearColor &C = Pixels[Y * Size.X + X];
      Bytes.Append(reinterpret_cast<const uint8 *>(&C.R), 3 * sizeof(float));
    }
  }
  FString Error;
  return McpWriteProjectFile(Path, Bytes, Error);
}
} // namespace LookDevFrames

bool Judge(UMaterialInstanceConstant &Mi, const FMerl &Merl, const FSlab &Slab, const FShading &Sh, double Angle, double ExposureTolerance, int32 Size, const FString &FramesDir, FFrameJudge &Out, FString &OutWhy) {
  using namespace LookDevFrames;
  if (!FApp::CanEverRender()) {
    OutWhy = TEXT("this editor cannot render (started without rendering)");
    return false;
  }
  UStaticMesh *Mesh = Sphere();
  if (!Mesh) {
    OutWhy = TEXT("the proof sphere could not be built");
    return false;
  }
  FPreviewScene::ConstructionValues Values;
  Values.bDefaultLighting = false;
  Values.bCreatePhysicsScene = false;
  FPreviewScene Scene(Values);
  UWorld *World = Scene.GetWorld();
  UStaticMeshComponent *Body = NewObject<UStaticMeshComponent>(GetTransientPackage(), NAME_None, RF_Transient);
  Body->SetStaticMesh(Mesh);
  Body->SetMaterial(0, &Mi);
  Body->CastShadow = false;
  Scene.AddComponent(Body, FTransform::Identity);
  // The light Angle degrees from the view, turned up toward +z: L in the world, toward the light.
  const double A = FMath::DegreesToRadians(Angle);
  const FVector3d Lw(-FMath::Cos(A), 0, FMath::Sin(A));
  UDirectionalLightComponent *Light = NewObject<UDirectionalLightComponent>(GetTransientPackage(), NAME_None, RF_Transient);
  Light->Intensity = float(Illuminance);
  Light->LightColor = FColor::White;
  Light->bUseTemperature = false;
  Light->CastShadows = false;
  Light->LightSourceAngle = 0.f;
  Light->LightSourceSoftAngle = 0.f;
  Light->SetAtmosphereSunLight(false);
  Scene.AddComponent(Light, FTransform(FRotationMatrix::MakeFromX(-Lw).Rotator()));
  // An orthographic camera on -x looking at the sphere: every pixel reads the same view direction, so one frame really
  // is the measurement's one theta_d slice. Fov is only the equivalent angular scale FLIP weighs pixels by.
  const FVector3d Eye(-Distance, 0, 0);
  const double Half = FMath::Atan((OrthoWidth / 2) / Distance);
  const float Fov = float(FMath::RadiansToDegrees(2 * Half));
  McpLook::FCameraOptions Options;
  Options.bTemporal = false;
  Options.bLensEffects = false;
  Options.bOrthographic = true;
  Options.OrthoWidth = float(OrthoWidth);
  Options.ManualExposureBias = 0.f; // pre-exposure 1: a white Lambertian surface reads 1
  McpLook::FFrameCamera Camera(*World, Eye, FRotator::ZeroRotator, Fov, FIntPoint(Size, Size), Options);
  const FIntPoint Frame = Camera.Size();
  TArray<FLinearColor> Engine = Camera.Draw(SCS_SceneColorHDR, 3);
  if (Engine.IsEmpty()) {
    OutWhy = TEXT("the frame could not be drawn: ") + Camera.NotDrawnWhy();
    return false;
  }
  const TArray<FLinearColor> Drawn = Engine; // as drawn, for the frames written; the judged frame keeps the mask's pixels only
  TArray<FLinearColor> Measured, Model;
  Measured.Init(FLinearColor::Black, Engine.Num());
  Model.Init(FLinearColor::Black, Engine.Num());
  TArray<bool> Mask;
  Mask.Init(false, Engine.Num());
  const double OrthoHeight = OrthoWidth * Frame.Y / Frame.X;
  double SumEngine = 0, SumModel = 0;
  Out = FFrameJudge();
  Out.Angle = Angle;
  for (int32 Y = 0; Y < Frame.Y; ++Y) {
    for (int32 X = 0; X < Frame.X; ++X) {
      const int32 I = Y * Frame.X + X;
      const FVector3d D(1, 0, 0);
      const FVector3d O = Eye + FVector3d(0, (2 * (X + 0.5) / Frame.X - 1) * OrthoWidth / 2,
                                          (1 - 2 * (Y + 0.5) / Frame.Y) * OrthoHeight / 2);
      const double B = O | D, C = O.SizeSquared() - Radius * Radius, Disc = B * B - C;
      if (Disc <= 0 || FMath::Sqrt(FMath::Max(0.0, (O ^ D).SizeSquared())) > 0.985 * Radius) {
        Engine[I] = FLinearColor::Black;
        continue;
      }
      const FVector3d N = (O + D * (-B - FMath::Sqrt(Disc))) / Radius;
      const FVector3d T = FMath::Abs(N.Z) < 0.999 ? (FVector3d(0, 0, 1) ^ N).GetSafeNormal() : FVector3d(1, 0, 0), Bt = N ^ T;
      const auto Local = [&](const FVector3d &W) { return FVector3d(W | T, W | Bt, W | N); };
      const FVector3d L = Local(Lw), V = Local(-D);
      FVector3d F;
      if (L.Z <= 0 || !Merl.Eval(L, V, F)) {
        Engine[I] = FLinearColor::Black; // unlit or unmeasured: left out
        continue;
      }
      const double Scale = Illuminance * L.Z;
      const FVector3d M = F * Scale, S = EvalSlab(Slab, L, V, Sh) * Scale;
      Measured[I] = FLinearColor(float(M.X), float(M.Y), float(M.Z));
      Model[I] = FLinearColor(float(S.X), float(S.Y), float(S.Z));
      Engine[I].A = 1;
      Mask[I] = true;
      ++Out.Pixels;
      SumEngine += Engine[I].R + Engine[I].G + Engine[I].B;
      SumModel += S.X + S.Y + S.Z;
    }
  }
  if (Out.Pixels == 0) {
    OutWhy = TEXT("no pixel of the sphere is both lit and measured");
    return false;
  }
  Out.Ratio = SumModel > 0 ? SumEngine / SumModel : 0;
  if (!FramesDir.IsEmpty()) {
    const FString Stem = FPaths::Combine(FramesDir, FString::Printf(TEXT("%s_%02d_"), *Merl.Name(), FMath::RoundToInt32(Angle)));
    if (!WritePfm(Stem + TEXT("engine.pfm"), Drawn, Frame) || !WritePfm(Stem + TEXT("measured.pfm"), Measured, Frame) || !WritePfm(Stem + TEXT("model.pfm"), Model, Frame)) {
      OutWhy = FString::Printf(TEXT("framesDir: cannot write %s*.pfm"), *Stem);
      return false;
    }
  }
  const double Ppd = McpFlip::PixelsPerDegreeFromFov(Frame.X, Fov);
  const auto MeanOver = [&](const TArray<FLinearColor> &Reference, const TArray<FLinearColor> &Test, double &Mean) {
    McpFlip::FResult R;
    if (!McpFlip::Hdr(Reference, Test, Frame, Ppd, McpFlip::FHdrOptions(), R, OutWhy)) {
      return false;
    }
    double Sum = 0;
    for (int32 I = 0; I < Mask.Num(); ++I) {
      Sum += Mask[I] ? R.Error[I] : 0;
    }
    Mean = Sum / Out.Pixels;
    return true;
  };
  // The threshold the measurement sets itself: its own frame against itself ExposureTolerance brighter.
  TArray<FLinearColor> Brighter = Measured;
  for (FLinearColor &C : Brighter) {
    C *= float(1 + ExposureTolerance);
  }
  return MeanOver(Measured, Engine, Out.FlipMeasured) && MeanOver(Model, Engine, Out.FlipModel) && MeanOver(Measured, Model, Out.FlipModelVsMeasured) &&
         MeanOver(Measured, Brighter, Out.FlipTolerance);
}
} // namespace McpLookDev
