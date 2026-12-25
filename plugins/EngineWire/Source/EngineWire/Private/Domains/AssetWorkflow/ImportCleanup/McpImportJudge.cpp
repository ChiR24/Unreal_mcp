// Copyright (c) 2025 EngineWire Contributors
// audit_import's judgement of one asset: static meshes from their source triangles and build settings, textures from
// their settings and source picture, and every asset by the naming convention.
#include "Domains/AssetWorkflow/ImportCleanup/McpImportCleanup.h"
#include "Domains/Inspect/MeshCheck/McpMeshCheck.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsMeshSource.h"

#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Materials/Material.h"
#include MCP_MATERIAL_DOMAIN_HEADER
#include "MeshDescription.h"
#include "Misc/SecureHash.h"
#include "PhysicsEngine/BodySetup.h"
#include "StaticMeshAttributes.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

namespace McpImportCleanup {
namespace {
void Add(TArray<FFinding> &Out, const UObject *Asset, const TCHAR *Rule, bool bError, bool bFixable, const FString &Detail) {
  Out.Add({Asset->GetOutermost()->GetName(), Rule, bError, bFixable, Detail});
}

void JudgeMesh(UStaticMesh *Mesh, const FSpec &Spec, TArray<FFinding> &Out) {
  const FMeshDescription *Description = McpHandlerUtils::MeshSource(Mesh);
  TArray<FVector3f> Positions;
  TArray<int32> Corners;
  if (!Description || !McpMeshCheck::ReadSourceTriangles(Mesh, Positions, Corners)) {
    Add(Out, Mesh, TEXT("source"), true, false, TEXT("no source geometry to judge (LOD 0 has no mesh description)"));
    return;
  }
  const FMeshBuildSettings &Build = Mesh->GetSourceModel(0).BuildSettings;
  const McpMeshCheck::FReport Report = McpMeshCheck::Analyze(Positions, Corners);
  if (Report.FlippedEdges > 0 || Report.InsideOutParts > 0) {
    Add(Out, Mesh, TEXT("orientation"), true, true,
        FString::Printf(TEXT("%d edges where faces are wound against each other, %d closed parts inside out"),
                        Report.FlippedEdges, Report.InsideOutParts));
  }
  if (Report.NonManifoldEdges > 0) {
    Add(Out, Mesh, TEXT("non_manifold"), false, false,
        FString::Printf(TEXT("%d edges shared by three or more faces: fix in the source"), Report.NonManifoldEdges));
  }
  if (Report.DegenerateTriangles > 0 && !Build.bRemoveDegenerates) {
    Add(Out, Mesh, TEXT("degenerate"), false, true,
        FString::Printf(TEXT("%d faces with no area, kept by the build"), Report.DegenerateTriangles));
  }
  const double Size = Report.Bounds.GetSize().GetMax();
  const double Scale = UnitScale(Size, Spec);
  if (Scale != 1.0) {
    Add(Out, Mesh, TEXT("units"), true, Scale > 0.0,
        Scale > 0.0 ? FString::Printf(TEXT("%.4g cm across: authored in %s, x%g brings it to %.4g cm"), Size,
                                      Scale > 1.0 ? TEXT("metres") : TEXT("centimetres read as metres"), Scale, Size * Scale)
                    : FString::Printf(TEXT("%.4g cm across, outside %.4g to %.4g cm"), Size, Spec.MinSizeCm, Spec.MaxSizeCm));
  }
  const FBox Near = Report.Bounds.ExpandBy(Size * 0.25);
  if (Report.Triangles > 0 && !Near.IsInside(FVector::ZeroVector)) {
    Add(Out, Mesh, TEXT("pivot"), false, true,
        FString::Printf(TEXT("the pivot is %.4g cm from the mesh"), FMath::Sqrt(Report.Bounds.ComputeSquaredDistanceToPoint(FVector::ZeroVector))));
  }
  const int32 Channels = FStaticMeshConstAttributes(*Description).GetVertexInstanceUVs().GetNumChannels();
  if (Channels == 0) {
    Add(Out, Mesh, TEXT("uvs"), true, true, TEXT("no UV channel: textures cannot be mapped onto it"));
  }
  const int32 Lightmap = Mesh->GetLightMapCoordinateIndex();
  const int32 Built = Build.bGenerateLightmapUVs ? FMath::Max(Channels, Build.DstLightmapIndex + 1) : Channels;
  if (Spec.bStaticLighting && (Lightmap >= Built || (Lightmap == 0 && !Build.bGenerateLightmapUVs))) {
    Add(Out, Mesh, TEXT("lightmap"), true, true,
        FString::Printf(TEXT("lightmap UVs read from channel %d of %d%s"), Lightmap, Built,
                        Lightmap == 0 ? TEXT(", the texture UVs, which overlap") : TEXT(", which does not exist")));
  }
  const UBodySetup *Body = Mesh->GetBodySetup();
  if ((!Body || Body->AggGeom.GetElementCount() == 0) && (!Body || Body->CollisionTraceFlag != CTF_UseComplexAsSimple)) {
    Add(Out, Mesh, TEXT("collision"), true, true, TEXT("no simple collision: pawns and physics pass through it"));
  }
  TArray<FString> Empty;
  for (const FStaticMaterial &Slot : Mesh->GetStaticMaterials()) {
    if (!Slot.MaterialInterface || Slot.MaterialInterface == UMaterial::GetDefaultMaterial(MD_Surface)) {
      Empty.Add(Slot.MaterialSlotName.ToString());
    }
  }
  if (Empty.Num() > 0) {
    Add(Out, Mesh, TEXT("materials"), false, false,
        FString::Printf(TEXT("slots with no material (the default grid): %s"), *FString::Join(Empty, TEXT(", "))));
  }
  if (Report.Triangles > Spec.NaniteTriangles && !MCP_STATIC_MESH_NANITE_ENABLED(Mesh)) {
    Add(Out, Mesh, TEXT("nanite"), false, true,
        FString::Printf(TEXT("%d triangles without Nanite"), Report.Triangles));
  }
}

void JudgeTexture(UTexture2D *Texture, const FSpec &Spec, TArray<FFinding> &Out) {
  const ERole Role = RoleOf(Texture->GetName());
  if (Role == ERole::Normal && (Texture->CompressionSettings != TC_Normalmap || Texture->SRGB)) {
    Add(Out, Texture, TEXT("texture_settings"), true, true,
        TEXT("a normal map read as colour (sRGB on or not compressed as a normal map): lighting comes out wrong"));
  } else if (Role == ERole::Mask && Texture->SRGB) {
    Add(Out, Texture, TEXT("texture_settings"), true, true,
        TEXT("a mask (roughness, metal, occlusion, height) read as sRGB colour: its values come out bent"));
  }
  const int32 Width = Texture->Source.GetSizeX(), Height = Texture->Source.GetSizeY();
  if (!FMath::IsPowerOfTwo(Width) || !FMath::IsPowerOfTwo(Height)) {
    Add(Out, Texture, TEXT("texture_size"), false, false,
        FString::Printf(TEXT("%d x %d is not a power of two: no mips and no streaming; resize the source"), Width, Height));
  }
  if (FMath::Max(Width, Height) > Spec.MaxTextureSize &&
      (Texture->MaxTextureSize == 0 || Texture->MaxTextureSize > Spec.MaxTextureSize)) {
    Add(Out, Texture, TEXT("texture_size"), false, true,
        FString::Printf(TEXT("%d x %d, past the %d limit"), Width, Height, Spec.MaxTextureSize));
  }
}
} // namespace

void Judge(UObject *Asset, const FSpec &Spec, TArray<FFinding> &Out) {
  if (UStaticMesh *Mesh = Cast<UStaticMesh>(Asset)) {
    JudgeMesh(Mesh, Spec, Out);
  } else if (UTexture2D *Texture = Cast<UTexture2D>(Asset)) {
    JudgeTexture(Texture, Spec, Out);
  }
  const FString Prefix = PrefixFor(Asset->GetClass()->GetName());
  const FString Name = Asset->GetName();
  if (Spec.bNaming && !Prefix.IsEmpty() && ConventionalName(Name, Prefix) != Name) {
    Add(Out, Asset, TEXT("naming"), false, true,
        FString::Printf(TEXT("%s: a %s is named %s..."), *Name, *Asset->GetClass()->GetName(), *Prefix));
  }
}

bool MatchingTextureSettings(const UTexture2D& A, const UTexture2D& B) {
  if (A.GetClass() != B.GetClass()) return false;
  for (TFieldIterator<FProperty> It(A.GetClass()); It; ++It) {
    if (It->HasAnyPropertyFlags(CPF_Edit) && !It->HasAnyPropertyFlags(CPF_Transient | CPF_EditConst) &&
        !It->Identical_InContainer(&A, &B)) return false;
  }
  return A.SRGB == B.SRGB && A.CompressionSettings == B.CompressionSettings && A.MipGenSettings == B.MipGenSettings;
}

void JudgeDuplicates(const TArray<UTexture2D *> &Textures, TArray<FFinding> &Out) {
  TMap<FString, UTexture2D *> First;
  for (UTexture2D *Texture : Textures) {
    TArray64<uint8> Pixels;
    if (Texture->Source.GetNumMips() != 1 || Texture->Source.GetNumSlices() != 1 || Texture->Source.GetNumLayers() != 1 || Texture->Source.GetNumBlocks() != 1) continue;
    if (!Texture->Source.IsValid() || !Texture->Source.GetMipData(Pixels, 0)) {
      continue;
    }
    const FString Key = FString::Printf(TEXT("%lldx%lld:%d:%s"), static_cast<int64>(Texture->Source.GetSizeX()), static_cast<int64>(Texture->Source.GetSizeY()),
                                        static_cast<int32>(Texture->Source.GetFormat()),
                                        *FSHA1::HashBuffer(Pixels.GetData(), Pixels.Num()).ToString());
    if (UTexture2D **Original = First.Find(Key)) {
      if (*Original == Texture || !MatchingTextureSettings(**Original, *Texture)) continue;
      TArray64<uint8> OriginalPixels;
      if (!(*Original)->Source.GetMipData(OriginalPixels, 0) || OriginalPixels != Pixels) continue;
      Add(Out, Texture, TEXT("duplicate"), false, true,
          FString::Printf(TEXT("the same picture as %s"), *(*Original)->GetOutermost()->GetName()));
    } else {
      First.Add(Key, Texture);
    }
  }
}
} // namespace McpImportCleanup

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPreserveTextureEquivalence, "EngineWire.Preservation.TextureEquivalence", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpPreserveTextureEquivalence::RunTest(const FString&)
{
    UTexture2D* A = NewObject<UTexture2D>();
    UTexture2D* B = NewObject<UTexture2D>();
    const uint8 Pixels[] = {10, 20, 30, 255};
    A->Source.Init(1, 1, 1, 1, TSF_BGRA8, Pixels);
    B->Source.Init(1, 1, 1, 1, TSF_BGRA8, Pixels);
    TArray<McpImportCleanup::FFinding> Rows;
    McpImportCleanup::JudgeDuplicates({A, B}, Rows);
    TestEqual(TEXT("matching image and settings"), Rows.Num(), 1);
    Rows.Reset();
    B->SRGB = !A->SRGB;
    McpImportCleanup::JudgeDuplicates({A, B}, Rows);
    TestTrue(TEXT("identical pixels with different colour interpretation stay separate"), Rows.IsEmpty());
    TestFalse(TEXT("sRGB is effective"), McpImportCleanup::MatchingTextureSettings(*A, *B));
    B->SRGB = A->SRGB; B->CompressionSettings = TC_Masks;
    TestFalse(TEXT("compression is effective"), McpImportCleanup::MatchingTextureSettings(*A, *B));
    return true;
}
#endif
