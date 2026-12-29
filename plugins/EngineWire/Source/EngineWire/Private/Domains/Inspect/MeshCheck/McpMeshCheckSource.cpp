// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Inspect/MeshCheck/McpMeshCheck.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsMeshSource.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsResponses.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsTransforms.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "MeshDescription.h"
#include "Rendering/SkeletalMeshLODModel.h"
#include "Rendering/SkeletalMeshModel.h"
#include "UObject/Package.h"

namespace McpMeshCheck
{
namespace
{
// An import or reimport checks meshes up to this many triangles before it answers (well under a second of hashing);
// a larger one is left to check_mesh, which reads any size.
constexpr int32 ImportCheckMaxTriangles = 1000000;

bool ReadStaticTriangles(const UStaticMesh& Mesh, TArray<FVector3f>& OutPositions, TArray<int32>& OutCorners, int32 MaxTriangles)
{
    const FMeshDescription* Description = McpHandlerUtils::MeshSource(&Mesh);
    // mcp-cap: bound (the import's check stops at MaxTriangles; AppendInsideOutWarnings says which meshes it left to check_mesh)
    if (!Description || Description->Triangles().Num() > MaxTriangles)
    {
        return false;
    }
    ReadDescriptionTriangles(*Description, OutPositions, OutCorners);
    return true;
}

// LOD 0 of the imported model, the same on every 5.x editor: its sections' soft vertices hold the reference pose, and
// its index buffer covers every section with indices into them in section order. A render vertex is split wherever a
// UV, normal or weight changes; the source point it came from (MeshToImportVertexMap) is what its faces share, as a
// static mesh's vertex is. Without that map, the render vertices themselves.
bool ReadSkeletalTriangles(const USkeletalMesh& Mesh, TArray<FVector3f>& OutPositions, TArray<int32>& OutCorners, int32 MaxTriangles)
{
    const FSkeletalMeshModel* Model = Mesh.GetImportedModel();
    // mcp-cap: bound (as above)
    if (!Model || !Model->LODModels.IsValidIndex(0) || Model->LODModels[0].IndexBuffer.Num() / 3 > MaxTriangles)
    {
        return false;
    }
    const FSkeletalMeshLODModel& Lod = Model->LODModels[0];
    const TArray<int32>& Map = Lod.MeshToImportVertexMap;
    const bool bByPoint = Map.Num() == static_cast<int32>(Lod.NumVertices);
    const auto Point = [&Map, bByPoint](int32 Vertex) { return !bByPoint ? Vertex : Map.IsValidIndex(Vertex) ? Map[Vertex] : INDEX_NONE; };
    int32 SoftVertices = 0;
    for (const FSkelMeshSection& Section : Lod.Sections)
    {
        SoftVertices += Section.SoftVertices.Num();
        for (int32 Index = 0; Index < Section.SoftVertices.Num(); ++Index)
        {
            const int32 Source = Point(static_cast<int32>(Section.BaseVertexIndex) + Index);
            if (Source < 0)
            {
                return false;
            }
            if (Source >= OutPositions.Num())
            {
                OutPositions.SetNumZeroed(Source + 1);
            }
            OutPositions[Source] = Section.SoftVertices[Index].Position;
        }
    }
    if (SoftVertices != static_cast<int32>(Lod.NumVertices))
    {
        return false;
    }
    OutCorners.Reserve(Lod.IndexBuffer.Num());
    for (const uint32 Vertex : Lod.IndexBuffer)
    {
        const int32 Source = Point(static_cast<int32>(Vertex));
        if (!OutPositions.IsValidIndex(Source))
        {
            return false;
        }
        OutCorners.Add(Source);
    }
    return true;
}

// Whether a mesh's build works out tangents with its collapsed triangles still in: the engine then looks through every
// other triangle for each of them. A Nanite build leaves them out unless it computes the normals too, another build once
// its settings remove them.
bool BuildKeepsCollapsed(const UStaticMesh* Mesh)
{
    if (!Mesh || Mesh->GetNumSourceModels() == 0)
    {
        return false;
    }
    const FMeshBuildSettings& Settings = Mesh->GetSourceModel(0).BuildSettings;
    return MCP_STATIC_MESH_NANITE_ENABLED(Mesh) ? Settings.bRecomputeNormals : !Settings.bRemoveDegenerates;
}
} // namespace

void ReadDescriptionTriangles(const FMeshDescription& Description, TArray<FVector3f>& OutPositions, TArray<int32>& OutCorners)
{
    // Appended to what the arrays hold, the corners offset past the positions already there, so two descriptions read
    // into one pair of arrays stay one mesh.
    const TVertexAttributesRef<const FVector3f> Positions = Description.GetVertexPositions();
    const int32 Base = OutPositions.Num();
    OutPositions.AddZeroed(Description.Vertices().GetArraySize());
    for (const FVertexID Vertex : Description.Vertices().GetElementIDs())
    {
        OutPositions[Base + Vertex.GetValue()] = Positions[Vertex];
    }
    OutCorners.Reserve(OutCorners.Num() + Description.Triangles().Num() * 3);
    for (const FTriangleID Triangle : Description.Triangles().GetElementIDs())
    {
        for (const FVertexID Corner : Description.GetTriangleVertices(Triangle))
        {
            OutCorners.Add(Base + Corner.GetValue());
        }
    }
}

TSharedPtr<FJsonObject> ToJson(const FReport& Report)
{
    const auto Vector = [](const FVector& Value) { return McpHandlerUtils::RoundedVectorToJsonArray(Value); };
    TArray<TSharedPtr<FJsonValue>> Listed;
    // mcp-cap: sample (largestParts: the 8 largest of parts, which counts them all)
    for (int32 Index = 0; Index < FMath::Min(Report.Parts.Num(), 8); ++Index)
    {
        const FPart& Part = Report.Parts[Index];
        const TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
        Entry->SetNumberField(TEXT("triangles"), Part.Triangles);
        Entry->SetArrayField(TEXT("size"), Vector(Part.Box.GetSize()));
        Entry->SetArrayField(TEXT("center"), Vector(Part.Box.GetCenter()));
        if (Part.bInsideOut)
        {
            Entry->SetBoolField(TEXT("insideOut"), true);
        }
        Listed.Add(MakeShared<FJsonValueObject>(Entry));
    }
    const TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
    Result->SetNumberField(TEXT("triangles"), Report.Triangles);
    Result->SetNumberField(TEXT("vertices"), Report.Vertices);
    Result->SetArrayField(TEXT("size"), Vector(Report.Bounds.IsValid ? Report.Bounds.GetSize() : FVector::ZeroVector));
    Result->SetNumberField(TEXT("surfaceArea"), FMath::RoundToDouble(Report.SurfaceArea));
    Result->SetBoolField(TEXT("closed"), Report.IsClosed());
    if (Report.IsClosed())
    {
        // Only a closed surface encloses a volume: each part's size, whichever way it is wound.
        Result->SetNumberField(TEXT("volume"), FMath::RoundToDouble(Report.Volume));
    }
    Result->SetNumberField(TEXT("openEdges"), Report.OpenEdges);
    Result->SetNumberField(TEXT("holes"), Report.Holes);
    Result->SetNumberField(TEXT("seamEdges"), Report.SeamEdges);
    Result->SetNumberField(TEXT("nonManifoldEdges"), Report.NonManifoldEdges);
    Result->SetNumberField(TEXT("flippedEdges"), Report.FlippedEdges);
    Result->SetNumberField(TEXT("degenerateTriangles"), Report.DegenerateTriangles);
    Result->SetNumberField(TEXT("insideOutParts"), Report.InsideOutParts);
    Result->SetNumberField(TEXT("parts"), Report.Parts.Num());
    Result->SetArrayField(TEXT("largestParts"), Listed);
    return Result;
}

bool ReadSourceTriangles(const UObject* Mesh, TArray<FVector3f>& OutPositions, TArray<int32>& OutCorners, int32 MaxTriangles)
{
    OutPositions.Reset();
    OutCorners.Reset();
    if (const UStaticMesh* Static = Cast<UStaticMesh>(Mesh))
    {
        return ReadStaticTriangles(*Static, OutPositions, OutCorners, MaxTriangles);
    }
    const USkeletalMesh* Skeletal = Cast<USkeletalMesh>(Mesh);
    return Skeletal && ReadSkeletalTriangles(*Skeletal, OutPositions, OutCorners, MaxTriangles);
}

// A quad at a cone's tip or a disc's centre is two triangles, one of them with two corners at one place: shapes made by
// code are full of them. A prop of 150,000 triangles, 57,000 of them such, held the editor for two minutes at each import.
FString CollapsedProblem(const TArray<FVector3f>& Positions, const TArray<int32>& Corners, bool bSlowBuild)
{
    const int32 Triangles = Corners.Num() / 3;
    int32 Collapsed = 0;
    for (int32 Triangle = 0; Triangle < Triangles; ++Triangle)
    {
        const FVector3f& A = Positions[Corners[Triangle * 3]];
        const FVector3f& B = Positions[Corners[Triangle * 3 + 1]];
        const FVector3f& C = Positions[Corners[Triangle * 3 + 2]];
        Collapsed += A == B || B == C || C == A ? 1 : 0;
    }
    // Half a billion pairs hold a build up for some ten seconds.
    const bool bSlow = bSlowBuild && static_cast<int64>(Collapsed) * Triangles > 500000000;
    if (!bSlow && (Collapsed < 2000 || Collapsed < Triangles / 10))
    {
        return FString();
    }
    return FString::Printf(TEXT("%d of its %d triangles have two corners at one place: they draw nothing, take memory%s. Leave "
        "them out where the file is made and import again, unless a material moves their corners apart."), Collapsed, Triangles,
        bSlow ? TEXT(" and make every import and build of the mesh slow") : TEXT(""));
}

// A character exported from a tool that draws both sides of every face (Blender) looked right there with its head
// wound inside out, and showed the inside of its head in Unreal: nothing in the import reply said so.
void AppendInsideOutWarnings(const TArray<UObject*>& Assets, const TSharedPtr<FJsonObject>& Result)
{
    if (!Result.IsValid())
    {
        return;
    }
    TArray<FVector3f> Positions;
    TArray<int32> Corners;
    for (const UObject* Asset : Assets)
    {
        McpHandlerUtils::TrimMeshSources(); // what the meshes before it left loaded: a file can make hundreds
        if (!ReadSourceTriangles(Asset, Positions, Corners, ImportCheckMaxTriangles))
        {
            const UStaticMesh* Static = Cast<UStaticMesh>(Asset);
            const USkeletalMesh* Skeletal = Cast<USkeletalMesh>(Asset);
            const FMeshDescription* Description = McpHandlerUtils::MeshSource(Static);
            const FSkeletalMeshModel* Model = Skeletal ? Skeletal->GetImportedModel() : nullptr;
            const int64 Triangles = Description ? Description->Triangles().Num()
                : Model && Model->LODModels.IsValidIndex(0) ? Model->LODModels[0].IndexBuffer.Num() / 3 : 0;
            if (Triangles > ImportCheckMaxTriangles)
            {
                const FString Path = Asset->GetPackage()->GetName();
                McpHandlerUtils::AppendWarning(Result, FString::Printf(TEXT("%s has %lld triangles, over the %d the import checks for inside-out "
                    "parts: it was not checked. inspect.check_mesh with meshPath %s reads any size."), *Path, Triangles, ImportCheckMaxTriangles, *Path));
            }
            continue;
        }
        static TMap<FString, int32> Told; // a cave faces inward on purpose, and each new version of it was warned of again
        const FString Path = Asset->GetPackage()->GetName();
        const int32 InsideOut = Analyze(Positions, Corners).InsideOutParts;
        int32& Before = Told.FindOrAdd(Path);
        if (InsideOut > Before)
        {
            McpHandlerUtils::AppendWarning(Result, FString::Printf(TEXT("%s has %d inside-out part(s): their faces point "
                "inward, as those of a room or a cave you stand in should. Of anything seen from outside the renderer culls the side "
                "you look at and shows the far inner wall: flip its normals in the source and import again; inspect.check_mesh with meshPath %s "
                "lists the parts."), *Path, InsideOut, *Path));
        }
        Before = InsideOut;
        if (const FString Collapsed = CollapsedProblem(Positions, Corners, BuildKeepsCollapsed(Cast<UStaticMesh>(Asset))); !Collapsed.IsEmpty())
        {
            McpHandlerUtils::AppendWarning(Result, Path + TEXT(": ") + Collapsed);
        }
    }
}
} // namespace McpMeshCheck
