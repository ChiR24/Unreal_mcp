// Copyright (c) 2025 EngineWire Contributors
// The caustic read back from what the three lights draw: their light-function instances and the texture they sample
// (McpGlass.h, ReadCaustic).
#include "Domains/Glass/McpGlass.h"

#include "Components/DirectionalLightComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/Texture2D.h"
#include "Materials/MaterialInstanceConstant.h"

namespace McpGlass {
namespace GlassReadback {
bool Finite(const FLinearColor &C) { return FMath::IsFinite(C.R) && FMath::IsFinite(C.G) && FMath::IsFinite(C.B) && FMath::IsFinite(C.A); }
} // namespace GlassReadback

bool ReadCaustic(const TArray<ADirectionalLight *> &Lights, FCaustic &Out, FString &OutWhy) {
  // The projection (the plane, its axes and the grid on it) and the texture are one caustic's, written alike to all three
  // light functions: each is read with its lookup checked, and all three must agree before the texture is decoded, so
  // the prediction is what every light draws. Only each channel's mask and peak are its own.
  const TCHAR *const Frame[4] = {TEXT("Origin"), TEXT("Ux"), TEXT("Vx"), TEXT("Box")};
  FLinearColor First[4];
  UTexture *Shared = nullptr;
  for (int32 C = 0; C < 3; ++C) {
    const ADirectionalLight *Light = Lights.IsValidIndex(C) ? Lights[C] : nullptr;
    const UDirectionalLightComponent *D = Light ? Cast<UDirectionalLightComponent>(Light->GetLightComponent()) : nullptr;
    const UMaterialInstanceConstant *Mi = D ? Cast<UMaterialInstanceConstant>(D->LightFunctionMaterial) : nullptr;
    FLinearColor Read[4], Mask(ForceInit);
    UTexture *Tex = nullptr;
    bool bRead = Mi && Mi->GetTextureParameterValue(FHashedMaterialParameterInfo(TEXT("Caustic")), Tex) && Tex &&
                 Mi->GetVectorParameterValue(FHashedMaterialParameterInfo(TEXT("Mask")), Mask);
    for (int32 K = 0; K < 4 && bRead; ++K) {
      bRead = Mi->GetVectorParameterValue(FHashedMaterialParameterInfo(Frame[K]), Read[K]) && GlassReadback::Finite(Read[K]);
    }
    const FString Name = Light ? Light->GetActorNameOrLabel() : FString(TEXT("a caustic light"));
    if (!bRead) {
      OutWhy = FString::Printf(TEXT("%s has lost its light function or its caustic parameters: compile the glass again"), *Name);
      return false;
    }
    if (C == 0) {
      Shared = Tex;
      for (int32 K = 0; K < 4; ++K) {
        First[K] = Read[K];
      }
    }
    bool bSame = Tex == Shared;
    for (int32 K = 0; K < 4; ++K) {
      bSame &= Read[K] == First[K];
    }
    const bool bMask = Mask.R == (C == 0 ? 1.f : 0.f) && Mask.G == (C == 1 ? 1.f : 0.f) && Mask.B == (C == 2 ? 1.f : 0.f) && FMath::IsFinite(Mask.A) && Mask.A >= 0;
    if (!bSame || !bMask) {
      OutWhy = FString::Printf(TEXT("%s %s: compile the glass again"), *Name,
                               bSame ? TEXT("reads another channel of the caustic than its own, or a peak that is no number")
                                     : TEXT("projects another texture or grid than the glass's other caustic lights"));
      return false;
    }
    Out.Max[C] = Mask.A;
  }
  const FLinearColor &Box = First[3];
  Out.Origin = FVector3d(First[0].R, First[0].G, First[0].B);
  Out.U = FVector3d(First[1].R, First[1].G, First[1].B);
  Out.V = FVector3d(First[2].R, First[2].G, First[2].B);
  Out.U0 = Box.R, Out.V0 = Box.G, Out.Size = Box.B;
  // The texel count is whole and the grid's side positive: a grid of zero side would divide every lookup by zero.
  if (!(Box.B > 0) || Box.A < 4 || Box.A > 4096 || Box.A != FMath::RoundToFloat(Box.A) || Out.U.IsNearlyZero() || Out.V.IsNearlyZero()) {
    OutWhy = TEXT("the caustic lights' grid is not one compile_glass writes (a side above 0, a whole texel count): compile the glass again");
    return false;
  }
  Out.Texels = FMath::RoundToInt(Box.A);
  UTexture2D *Texture = Cast<UTexture2D>(Shared);
  TArray64<uint8> Data;
  if (!Texture || !Texture->Source.GetMipData(Data, 0) || Texture->Source.GetFormat() != TSF_RGBA16F ||
      Data.Num() != int64(Out.Texels) * Out.Texels * int64(sizeof(FFloat16Color))) {
    OutWhy = TEXT("the caustic texture is missing or not the one the lights were set for: compile the glass again");
    return false;
  }
  const FFloat16Color *Texels = reinterpret_cast<const FFloat16Color *>(Data.GetData());
  Out.Share.SetNumUninitialized(Out.Texels * Out.Texels);
  for (int32 I = 0; I < Out.Share.Num(); ++I) {
    Out.Share[I] = Texels[I].GetFloats();
  }
  return true;
}
} // namespace McpGlass
