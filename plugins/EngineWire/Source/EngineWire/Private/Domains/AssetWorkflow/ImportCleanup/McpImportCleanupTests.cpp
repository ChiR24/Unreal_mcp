// Copyright (c) 2025 EngineWire Contributors

#include "Domains/AssetWorkflow/ImportCleanup/McpImportCleanup.h"
#include "Domains/Inspect/MeshCheck/McpMeshCheck.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Texture2D.h"
#include "MeshDescription.h"
#include "Misc/AutomationTest.h"
#include "StaticMeshAttributes.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpImportCleanupTest, "EngineWire.Asset.ImportCleanup",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace {
// A unit cube wound outward as McpMeshCheck measures it, two faces a side.
void Cube(TArray<FVector3f> &Positions, TArray<int32> &Corners) {
  Positions = {{0, 0, 0}, {1, 0, 0}, {1, 1, 0}, {0, 1, 0}, {0, 0, 1}, {1, 0, 1}, {1, 1, 1}, {0, 1, 1}};
  const int32 Quads[6][4] = {{0, 1, 2, 3}, {4, 7, 6, 5}, {0, 4, 5, 1}, {1, 5, 6, 2}, {2, 6, 7, 3}, {3, 7, 4, 0}};
  Corners.Reset();
  for (const auto &Q : Quads) {
    Corners.Append({Q[0], Q[1], Q[2], Q[0], Q[2], Q[3]});
  }
  if (McpMeshCheck::Analyze(Positions, Corners).Parts[0].Volume < 0.0) {
    for (int32 T = 0; T < Corners.Num(); T += 3) {
      Swap(Corners[T + 1], Corners[T + 2]);
    }
  }
}

void Apply(TArray<int32> &Corners, const TArray<bool> &Flip) {
  for (int32 T = 0; T < Flip.Num(); ++T) {
    if (Flip[T]) {
      Swap(Corners[T * 3 + 1], Corners[T * 3 + 2]);
    }
  }
}
} // namespace

// Orientation: a sound cube is left alone, one face turned round is turned back, a cube inside out is turned outward
// whole, an open sheet keeps the winding most of its faces have. Names, texture roles and unit scales by their rules.
bool FMcpImportCleanupTest::RunTest(const FString &Parameters) {
  (void)Parameters;
  using namespace McpImportCleanup;
  TArray<FVector3f> P;
  TArray<int32> C;
  Cube(P, C);
  TestFalse(TEXT("a sound cube is left alone"), Orient(P, C).Contains(true));

  TArray<int32> One = C;
  Swap(One[4], One[5]);
  const TArray<bool> Back = Orient(P, One);
  TestTrue(TEXT("one face turned round is the only one flipped"), Back[1] && Back.FilterByPredicate([](bool B) { return B; }).Num() == 1);
  Apply(One, Back);
  const McpMeshCheck::FReport Fixed = McpMeshCheck::Analyze(P, One);
  TestTrue(TEXT("and the cube is sound again"), Fixed.FlippedEdges == 0 && Fixed.InsideOutParts == 0);

  TArray<int32> Inside = C;
  TArray<bool> All;
  All.Init(true, C.Num() / 3);
  Apply(Inside, All);
  TestEqual(TEXT("an inside-out cube"), McpMeshCheck::Analyze(P, Inside).InsideOutParts, 1);
  Apply(Inside, Orient(P, Inside));
  TestEqual(TEXT("is turned outward whole"), McpMeshCheck::Analyze(P, Inside).InsideOutParts, 0);

  TArray<FVector3f> SheetP = {{0, 0, 0}, {1, 0, 0}, {2, 0, 0}, {0, 1, 0}, {1, 1, 0}, {2, 1, 0}};
  TArray<int32> Sheet = {0, 1, 4, 0, 4, 3, 1, 2, 5, 1, 4, 5};
  const TArray<bool> Majority = Orient(SheetP, Sheet);
  TestTrue(TEXT("an open sheet keeps its majority winding"), !Majority[0] && !Majority[1] && !Majority[2] && Majority[3]);

  // A fan welded at every corner whose third face is wound against the other two: the corner only that face uses turns
  // round with it, the two it shares with them are cleared for the build to compute again, the rest keep theirs.
  FMeshDescription Fan;
  FStaticMeshAttributes Attributes(Fan);
  Attributes.Register();
  const FPolygonGroupID Group = Fan.CreatePolygonGroup();
  TArray<FVertexInstanceID> Corner;
  for (const FVector3f &At : {FVector3f(0.f, 0.f, 0.f), FVector3f(1.f, 0.f, 0.f), FVector3f(0.f, 1.f, 0.f), FVector3f(-1.f, 0.f, 0.f), FVector3f(0.f, -1.f, 0.f)}) {
    const FVertexID Vertex = Fan.CreateVertex();
    Attributes.GetVertexPositions()[Vertex] = At;
    Corner.Add(Fan.CreateVertexInstance(Vertex));
    Attributes.GetVertexInstanceNormals()[Corner.Last()] = FVector3f(0.f, 0.f, Corner.Num() == 5 ? -1.f : 1.f);
    Attributes.GetVertexInstanceTangents()[Corner.Last()] = FVector3f(1.f, 0.f, 0.f);
  }
  Fan.CreateTriangle(Group, {Corner[0], Corner[1], Corner[2]});
  Fan.CreateTriangle(Group, {Corner[0], Corner[2], Corner[3]});
  Fan.CreateTriangle(Group, {Corner[0], Corner[4], Corner[3]});
  TestEqual(TEXT("the third face is reversed"), Reorient(Fan), 1);
  const TVertexInstanceAttributesRef<FVector3f> Normals = Attributes.GetVertexInstanceNormals();
  const TVertexInstanceAttributesRef<FVector3f> Tangents = Attributes.GetVertexInstanceTangents();
  TestTrue(TEXT("the corner only it uses turns round"), Normals[Corner[4]].Equals(FVector3f(0.f, 0.f, 1.f)) && Tangents[Corner[4]].Equals(FVector3f(-1.f, 0.f, 0.f)));
  TestTrue(TEXT("the corners it shares are cleared"), Normals[Corner[0]].IsZero() && Normals[Corner[3]].IsZero() && Tangents[Corner[3]].IsZero());
  TestTrue(TEXT("the others keep theirs"), Normals[Corner[1]].Equals(FVector3f(0.f, 0.f, 1.f)) && Normals[Corner[2]].Equals(FVector3f(0.f, 0.f, 1.f)));

  // Simple collision: a cube's eight corners are kept whole, a dense sphere is cut to the cap and stays as wide.
  TArray<FVector> Box = {FVector(50.0)};
  for (int32 Each = 0; Each < 8; ++Each) {
    Box.Add(FVector(double(Each & 1), double((Each >> 1) & 1), double((Each >> 2) & 1)) * 100.0);
  }
  TestEqual(TEXT("a cube's corners"), HullPoints(Box, MaxHullVertices).Num(), 8);
  TArray<FVector> Ball;
  for (int32 Each = 0; Each < 2000; ++Each) {
    const double Z = 1.0 - (2.0 * Each + 1.0) / 2000.0, Around = Each * 2.39996, Ring = FMath::Sqrt(1.0 - Z * Z);
    Ball.Add(FVector(Ring * FMath::Cos(Around), Ring * FMath::Sin(Around), Z) * 100.0);
  }
  const TArray<FVector> Cut = HullPoints(Ball, MaxHullVertices);
  TestTrue(TEXT("a dense sphere is cut to the cap"), Cut.Num() > 4 && Cut.Num() <= MaxHullVertices);
  TestTrue(TEXT("and keeps its width to within a tenth"), FBox(Cut).GetSize().GetMin() > 180.0);

  TestEqual(TEXT("prefix for a static mesh"), PrefixFor(TEXT("StaticMesh")), FString(TEXT("SM_")));
  TestEqual(TEXT("no prefix for an unknown class"), PrefixFor(TEXT("World")), FString());
  TestEqual(TEXT("a raw name"), ConventionalName(TEXT("chair-01 old"), TEXT("SM_")), FString(TEXT("SM_chair_01_old")));
  TestEqual(TEXT("a wrong-case prefix"), ConventionalName(TEXT("sm_Chair"), TEXT("SM_")), FString(TEXT("SM_Chair")));
  TestEqual(TEXT("another class's prefix"), ConventionalName(TEXT("T_Brick"), TEXT("M_")), FString(TEXT("M_Brick")));
  TestEqual(TEXT("a sound name unchanged"), ConventionalName(TEXT("SM_Chair"), TEXT("SM_")), FString(TEXT("SM_Chair")));

  TestTrue(TEXT("a normal map by name"), RoleOf(TEXT("T_Brick_N")) == ERole::Normal && RoleOf(TEXT("Brick_Normal")) == ERole::Normal);
  TestTrue(TEXT("a mask by name"), RoleOf(TEXT("T_Brick_ORM")) == ERole::Mask && RoleOf(TEXT("T_Brick_Roughness")) == ERole::Mask);
  TestTrue(TEXT("colour otherwise"), RoleOf(TEXT("T_Brick_D")) == ERole::Color && RoleOf(TEXT("Brick")) == ERole::Color);

  const FSpec Spec;
  TestEqual(TEXT("a chair in centimetres"), UnitScale(90.0, Spec), 1.0);
  TestEqual(TEXT("a chair in metres"), UnitScale(0.9, Spec), 100.0);
  TestEqual(TEXT("a chair read 100 times too large"), UnitScale(9000000.0, Spec), 0.01);
  TestEqual(TEXT("nothing simple fits"), UnitScale(1e-6, Spec), 0.0);
  return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPreserveTextureEquivalence, "EngineWire.Preservation.TextureEquivalence",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Two textures of the same pixels are duplicates only when they are also read the same way.
bool FMcpPreserveTextureEquivalence::RunTest(const FString &) {
  UTexture2D *A = NewObject<UTexture2D>();
  UTexture2D *B = NewObject<UTexture2D>();
  const uint8 Pixels[] = {10, 20, 30, 255};
  A->Source.Init(1, 1, 1, 1, TSF_BGRA8, Pixels);
  B->Source.Init(1, 1, 1, 1, TSF_BGRA8, Pixels);
  const auto Duplicates = [&] {
    TArray<McpImportCleanup::FFinding> Rows;
    McpImportCleanup::JudgeDuplicates({A, B}, Rows);
    return Rows.Num();
  };
  TestEqual(TEXT("matching image and settings"), Duplicates(), 1);
  B->SRGB = !A->SRGB;
  TestEqual(TEXT("identical pixels with different colour interpretation stay separate"), Duplicates(), 0);
  B->SRGB = A->SRGB;
  B->CompressionSettings = TC_Masks;
  TestEqual(TEXT("and with different compression"), Duplicates(), 0);
  return true;
}
#endif
