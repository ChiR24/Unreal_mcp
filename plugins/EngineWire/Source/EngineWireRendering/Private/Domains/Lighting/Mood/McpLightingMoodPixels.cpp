// Copyright (c) 2025 EngineWire Contributors
// The frame's pixels, placed. Sky: where no surface lies within SkyDepth the Sky Atmosphere (or nothing) is drawn; a
// dome or sphere drawn as sky (McpDrawsSky: its materials marked Is Sky) is a surface to the depth buffer, though, so
// those primitives are drawn alone too and a pixel is theirs where nothing nearer covers them. A painted dome made for
// a dim, non-physical rig is a sky of about one nit, black once a sun of real illuminance sets the exposure: the audit
// holds the sky to the key, and these are the actors it names. Which actor draws a pixel: the actors that draw are
// numbered and drawn alone by halves, one depth render per bit of their number, each pixel's number read off where each
// half's nearest surface is the frame's own (as an id pass, but from what the renderer drew: a trace along the pixel's
// ray meets collision, which a trim or band without any lets through to what lies behind it). A decal writes no depth:
// it is placed on the surface it lies on.
#include "Domains/Lighting/Mood/McpLightingMood.h"
#include "Domains/Inspect/View/McpInspectViewIds.h"

#include "Components/PrimitiveComponent.h"
#include "EngineUtils.h"
#include "GameFramework/Actor.h"
#include "Materials/Material.h"
#include "Materials/MaterialInterface.h"

namespace McpLightingMood {

namespace {
// Whether the game draws Primitive (the editor's icons and shapes hidden in game are not drawn).
bool DrawsInGame(const UPrimitiveComponent &Primitive) {
  return Primitive.IsVisible() && !Primitive.bHiddenInGame && !Primitive.IsEditorOnly();
}

// The actor's label, with its material where it draws with one ("Floor (MI_Floor)").
FString DrawerName(const AActor &Actor) {
  TSet<const UMaterialInterface *> Materials;
  TInlineComponentArray<UPrimitiveComponent *> Primitives(&Actor);
  for (const UPrimitiveComponent *Primitive : Primitives) {
    for (int32 Slot = 0; DrawsInGame(*Primitive) && Slot < Primitive->GetNumMaterials(); ++Slot) {
      Materials.Add(Primitive->GetMaterial(Slot));
    }
  }
  const UMaterialInterface *One = Materials.Num() == 1 ? *Materials.CreateConstIterator() : nullptr;
  return Actor.GetActorLabel() + (One ? FString::Printf(TEXT(" (%s)"), *One->GetName()) : FString());
}
} // namespace

TBitArray<> SkyPixels(UWorld &World, const FView &View, const TArray<FLinearColor> &Depth, TArray<FString> &OutDrawn) {
  TBitArray<> Sky(false, Depth.Num());
  for (int32 I = 0; I < Depth.Num(); ++I) {
    Sky[I] = Depth[I].R >= SkyDepth;
  }
  TArray<AActor *> Domes;
  for (TActorIterator<AActor> It(&World); It; ++It) {
    AActor *Actor = *It;
    if (Actor->IsHidden()) {
      continue;
    }
    TInlineComponentArray<UPrimitiveComponent *> Primitives(Actor);
    for (const UPrimitiveComponent *Primitive : Primitives) {
      if (Primitive->IsVisible() && McpInspectHandlers::McpDrawsSky(*Primitive)) {
        Domes.Add(Actor);
        const UMaterial *Drawn = Primitive->GetMaterial(0)->GetMaterial(); // McpDrawsSky: every slot has one
        OutDrawn.Add(FString::Printf(TEXT("%s (%s)"), *Actor->GetActorLabel(), *Drawn->GetName()));
        break;
      }
    }
  }
  if (Domes.Num() == 0) {
    return Sky;
  }
  const TArray<FLinearColor> Alone =
      McpInspectHandlers::McpCapturePass(&World, View.Location, View.Rotation, float(View.Fov), View.Size, SCS_SceneDepth, 0.f, &Domes);
  for (int32 I = 0; I < Depth.Num() && Alone.Num() == Depth.Num(); ++I) {
    // Theirs where the full frame's nearest surface is no nearer than their own (a hundredth for depth precision).
    Sky[I] = Sky[I] || (Alone[I].R < SkyDepth && Depth[I].R >= 0.99f * Alone[I].R);
  }
  return Sky;
}

TArray<FString> DrawnAt(UWorld &World, const FView &View, const TArray<int32> &Pixels, int32 Max) {
  TArray<AActor *> Drawers; // the actors that draw something as the game does, numbered from 1 in this order
  for (TActorIterator<AActor> It(&World); It; ++It) {
    TInlineComponentArray<UPrimitiveComponent *> Primitives(*It);
    if (!It->IsHidden() && Primitives.ContainsByPredicate([](const UPrimitiveComponent *P) { return DrawsInGame(*P); })) {
      Drawers.Add(*It);
    }
  }
  const auto Depth = [&](const TArray<AActor *> *Only) {
    return McpInspectHandlers::McpCapturePass(&World, View.Location, View.Rotation, float(View.Fov), View.Size, SCS_SceneDepth, 0.f, Only);
  };
  const TArray<FLinearColor> Nearest = Depth(nullptr);
  TArray<int32> Code;
  Code.Init(0, Pixels.Num());
  // Bit B of a pixel's number: whether the actors whose number has it drawn alone put their nearest surface exactly
  // where the whole frame's is (the drawer is among them), or farther (it is not).
  for (int32 Bit = 0; Nearest.Num() && (1 << Bit) <= Drawers.Num(); ++Bit) {
    TArray<AActor *> Half;
    for (int32 A = 0; A < Drawers.Num(); ++A) {
      if ((A + 1) & (1 << Bit)) {
        Half.Add(Drawers[A]);
      }
    }
    const TArray<FLinearColor> Alone = Depth(&Half);
    for (int32 I = 0; I < Pixels.Num() && Alone.Num() == Nearest.Num(); ++I) {
      const float Near = Nearest[Pixels[I]].R;
      Code[I] |= (FMath::Abs(Alone[Pixels[I]].R - Near) <= 1e-4f * Near ? 1 << Bit : 0);
    }
  }
  TMap<int32, int32> PerNumber;
  for (const int32 Number : Code) {
    ++PerNumber.FindOrAdd(Number >= 1 && Number <= Drawers.Num() ? Number : 0);
  }
  TMap<FString, int32> Counts;
  for (const TPair<int32, int32> &Each : PerNumber) {
    Counts.FindOrAdd(Each.Key ? DrawerName(*Drawers[Each.Key - 1]) : FString(TEXT("what no actor draws"))) += Each.Value;
  }
  Counts.ValueSort(TGreater<int32>());
  TArray<FString> Out;
  for (const TPair<FString, int32> &Each : Counts) {
    // mcp-cap: sample (the reply says "most on" and gives each its share of the pixels)
    if (Out.Num() == Max || Each.Value * 10 < Pixels.Num()) {
      break;
    }
    Out.Add(FString::Printf(TEXT("%s %.0f%%"), *Each.Key, 100.0 * Each.Value / Pixels.Num()));
  }
  return Out;
}
} // namespace McpLightingMood
