// Copyright (c) 2025 EngineWire Contributors
// The pure parts of import cleanup: face orientation, the naming convention, texture roles and unit scale.
#include "Domains/AssetWorkflow/ImportCleanup/McpImportCleanup.h"

#include "Core/Compatibility/McpVersionCompatibility.h"

namespace McpImportCleanup {
namespace {
struct FEdgeUse {
  int32 Triangle;
  bool bForward; // runs the edge from its lower corner to its higher
};

uint64 EdgeKey(int32 A, int32 B) {
  return (static_cast<uint64>(FMath::Min(A, B)) << 32) | static_cast<uint32>(FMath::Max(A, B));
}
} // namespace

TArray<bool> Orient(const TArray<FVector3f> &Positions, const TArray<int32> &Corners) {
  const int32 Triangles = Corners.Num() / 3;
  TArray<int32> Weld;
  Weld.SetNumUninitialized(Corners.Num());
  TMap<FIntVector, int32> Ids;
  for (int32 Each = 0; Each < Corners.Num(); ++Each) {
    const FVector3f P = Positions[Corners[Each]] * 100.0f;
    const FIntVector Key(FMath::RoundToInt(P.X), FMath::RoundToInt(P.Y), FMath::RoundToInt(P.Z));
    const int32 *Found = Ids.Find(Key);
    Weld[Each] = Found ? *Found : Ids.Add(Key, Ids.Num());
  }
  // Each edge with the faces that run it, in welded corners; a face with two corners at one place joins nothing.
  TMap<uint64, TArray<FEdgeUse, TInlineAllocator<2>>> Edges;
  TArray<bool> Degenerate;
  Degenerate.Init(false, Triangles);
  for (int32 T = 0; T < Triangles; ++T) {
    const int32 A = Weld[T * 3], B = Weld[T * 3 + 1], C = Weld[T * 3 + 2];
    Degenerate[T] = A == B || B == C || A == C;
    if (!Degenerate[T]) {
      for (const TPair<int32, int32> &E : {TPair<int32, int32>(A, B), TPair<int32, int32>(B, C), TPair<int32, int32>(C, A)}) {
        Edges.FindOrAdd(EdgeKey(E.Key, E.Value)).Add({T, E.Key < E.Value});
      }
    }
  }
  TArray<bool> Flip, Seen;
  Flip.Init(false, Triangles);
  Seen.Init(false, Triangles);
  for (int32 Start = 0; Start < Triangles; ++Start) {
    if (Seen[Start] || Degenerate[Start]) {
      continue;
    }
    // Spread the start face's winding: a neighbour across a two-face edge must run that edge the other way.
    TArray<int32> Part{Start}, Queue{Start};
    Seen[Start] = true;
    bool bClosed = true;
    while (Queue.Num() > 0) {
      const int32 T = Queue.Pop(MCP_DISALLOW_SHRINKING);
      const int32 V[3] = {Weld[T * 3], Weld[T * 3 + 1], Weld[T * 3 + 2]};
      for (int32 Side = 0; Side < 3; ++Side) {
        const TArray<FEdgeUse, TInlineAllocator<2>> &Uses = Edges[EdgeKey(V[Side], V[(Side + 1) % 3])];
        bClosed &= Uses.Num() == 2;
        if (Uses.Num() != 2) {
          continue;
        }
        const FEdgeUse &Mine = Uses[0].Triangle == T ? Uses[0] : Uses[1];
        const FEdgeUse &Other = Uses[0].Triangle == T ? Uses[1] : Uses[0];
        if (Other.Triangle != T && !Seen[Other.Triangle]) {
          Seen[Other.Triangle] = true;
          Flip[Other.Triangle] = (Mine.bForward != Flip[T]) == Other.bForward;
          Part.Add(Other.Triangle);
          Queue.Add(Other.Triangle);
        }
      }
    }
    // A closed part must enclose a positive volume (as McpMeshCheck measures it); an open one keeps its majority.
    int32 Flipped = 0;
    double Volume = 0.0;
    const FVector O(Positions[Corners[Start * 3]]);
    for (const int32 T : Part) {
      Flipped += Flip[T] ? 1 : 0;
      FVector A(Positions[Corners[T * 3]]), B(Positions[Corners[T * 3 + 1]]), C(Positions[Corners[T * 3 + 2]]);
      if (Flip[T]) {
        Swap(B, C);
      }
      Volume += FVector::DotProduct(A - O, FVector::CrossProduct(C - O, B - O)) / 6.0;
    }
    if (bClosed ? Volume < 0.0 : Flipped * 2 > Part.Num()) {
      for (const int32 T : Part) {
        Flip[T] = !Flip[T];
      }
    }
  }
  return Flip;
}

FString PrefixFor(const FString &ClassName) {
  static const TMap<FString, FString> Prefixes = {
      {TEXT("StaticMesh"), TEXT("SM_")},  {TEXT("SkeletalMesh"), TEXT("SK_")},  {TEXT("Skeleton"), TEXT("SKEL_")},
      {TEXT("PhysicsAsset"), TEXT("PHYS_")}, {TEXT("Texture2D"), TEXT("T_")},    {TEXT("Material"), TEXT("M_")},
      {TEXT("MaterialInstanceConstant"), TEXT("MI_")}, {TEXT("MaterialFunction"), TEXT("MF_")},
      {TEXT("AnimSequence"), TEXT("A_")}, {TEXT("SoundWave"), TEXT("S_")},     {TEXT("Blueprint"), TEXT("BP_")}};
  const FString *Found = Prefixes.Find(ClassName);
  return Found ? *Found : FString();
}

FString ConventionalName(const FString &Name, const FString &Prefix) {
  FString Clean;
  for (const TCHAR Char : Name.TrimStartAndEnd()) {
    Clean.AppendChar(FChar::IsAlnum(Char) || Char == TEXT('_') ? Char : TEXT('_'));
  }
  while (Clean.ReplaceInline(TEXT("__"), TEXT("_")) > 0) {
  }
  // A known prefix in any case (SM_, sm_, T_...) is dropped before the class's own is put on.
  static const TCHAR *const Known[] = {TEXT("SKEL_"), TEXT("PHYS_"), TEXT("SM_"), TEXT("SK_"), TEXT("MI_"), TEXT("MF_"),
                                       TEXT("BP_"), TEXT("T_"), TEXT("M_"), TEXT("A_"), TEXT("S_")};
  for (const TCHAR *Each : Known) {
    if (Clean.StartsWith(Each, ESearchCase::IgnoreCase) && Clean.Len() > FCString::Strlen(Each)) {
      Clean.RightChopInline(FCString::Strlen(Each));
      break;
    }
  }
  Clean.TrimCharInline(TEXT('_'), nullptr);
  return Prefix + (Clean.IsEmpty() ? FString(TEXT("Asset")) : Clean);
}

ERole RoleOf(const FString &Name) {
  int32 Cut = INDEX_NONE;
  const FString Suffix = Name.FindLastChar(TEXT('_'), Cut) ? Name.RightChop(Cut + 1).ToLower() : FString();
  static const TSet<FString> Normals = {TEXT("n"), TEXT("nrm"), TEXT("normal"), TEXT("nor"), TEXT("normalmap")};
  static const TSet<FString> Masks = {TEXT("orm"), TEXT("arm"), TEXT("r"), TEXT("m"), TEXT("ao"), TEXT("rough"),
                                      TEXT("roughness"), TEXT("metal"), TEXT("metallic"), TEXT("mask"), TEXT("h"),
                                      TEXT("height"), TEXT("disp"), TEXT("displacement"), TEXT("occlusion")};
  return Normals.Contains(Suffix) ? ERole::Normal : Masks.Contains(Suffix) ? ERole::Mask : ERole::Color;
}

double UnitScale(double MaxSize, const FSpec &Spec) {
  const auto Fits = [&](double Size) { return Size >= Spec.MinSizeCm && Size <= Spec.MaxSizeCm; };
  return Fits(MaxSize) ? 1.0 : Fits(MaxSize * 100.0) ? 100.0 : Fits(MaxSize * 0.01) ? 0.01 : 0.0;
}
} // namespace McpImportCleanup
