// Copyright (c) 2025 EngineWire Contributors
//
// animation_physics verify_flesh_asset: the tet mesh checks of a Chaos Flesh asset, changing nothing.

#include "Flesh/McpFlesh.h"

#include "EngineWireSubsystem.h"

#if MCP_HAS_FLESH
#include "Chaos/Tetrahedron.h"
#include "ChaosFlesh/FleshAsset.h"
#include "ChaosFlesh/FleshCollection.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "GeometryCollection/Facades/CollectionKinematicBindingFacade.h"
#include "GeometryCollection/Facades/CollectionPositionTargetFacade.h"
#include "GeometryCollection/Facades/CollectionVertexBoneWeightsFacade.h"
#include "GeometryCollection/GeometryCollection.h"
#include "Foundation/BridgeHelpers/Responses/McpFindings.h"

namespace McpFlesh
{
namespace
{
// A tet's quality: 1 for a regular tetrahedron, 0 for a flat one (6 sqrt(2) |volume| over the longest edge cubed).
double Quality(double Volume, double LongestEdge)
{
	return LongestEdge > 0.0 ? 6.0 * UE_SQRT_2 * FMath::Abs(Volume) / FMath::Pow(LongestEdge, 3.0) : 0.0;
}

int32 Root(TArray<int32>& Parent, int32 Index)
{
	while (Parent[Index] != Index)
	{
		Parent[Index] = Parent[Parent[Index]];
		Index = Parent[Index];
	}
	return Index;
}

int32 CountKinematic(const FManagedArrayCollection& Collection, int32 NumVertices)
{
	TSet<int32> Kinematic;
	const GeometryCollection::Facades::FVertexBoneWeightsFacade Weights(Collection);
	for (int32 Vertex = 0; Vertex < NumVertices && Weights.IsValid(); ++Vertex)
	{
		if (Weights.IsKinematicVertex(Vertex))
		{
			Kinematic.Add(Vertex);
		}
	}
	const GeometryCollection::Facades::FKinematicBindingFacade Bindings(Collection);
	for (int32 Index = 0; Bindings.IsValid() && Index < Bindings.NumKinematicBindings(); ++Index)
	{
		int32 Bone = INDEX_NONE;
		TArray<int32> Vertices;
		TArray<float> BoneWeights;
		Bindings.GetBoneBindings(Bindings.GetKinematicBindingKey(Index), Bone, Vertices, BoneWeights);
		Kinematic.Append(Vertices.FilterByPredicate([NumVertices](int32 Each) { return Each >= 0 && Each < NumVertices; }));
	}
	return Kinematic.Num();
}
} // namespace

TSharedPtr<FJsonObject> Verify(const FString& Asset, const FManagedArrayCollection& Collection, double MaxAspectRatio)
{
	using McpFindings::Finding;
	const TManagedArray<FVector3f>* Vertex = Collection.FindAttribute<FVector3f>(TEXT("Vertex"), FGeometryCollection::VerticesGroup);
	const TManagedArray<FIntVector4>* Tets = Collection.FindAttribute<FIntVector4>(FTetrahedralCollection::TetrahedronAttribute, FTetrahedralCollection::TetrahedralGroup);
	const TManagedArray<int32>* TetStart = Collection.FindAttribute<int32>(FTetrahedralCollection::TetrahedronStartAttribute, FGeometryCollection::GeometryGroup);
	const TManagedArray<int32>* TetCount = Collection.FindAttribute<int32>(FTetrahedralCollection::TetrahedronCountAttribute, FGeometryCollection::GeometryGroup);
	const TManagedArray<int32>* VertexStart = Collection.FindAttribute<int32>(TEXT("VertexStart"), FGeometryCollection::GeometryGroup);
	const TManagedArray<int32>* VertexCount = Collection.FindAttribute<int32>(TEXT("VertexCount"), FGeometryCollection::GeometryGroup);
	const int32 NumVertices = Vertex ? Vertex->Num() : 0;
	const int32 NumTets = Tets ? Tets->Num() : 0;

	// Each tet mesh is a geometry's range of tets; a collection without ranges is one mesh of all of them.
	TArray<FInt32Range> Meshes;
	for (int32 Geometry = 0; TetStart && TetCount && Geometry < TetStart->Num(); ++Geometry)
	{
		Meshes.Add(FInt32Range((*TetStart)[Geometry], (*TetStart)[Geometry] + (*TetCount)[Geometry]));
	}
	if (Meshes.IsEmpty() && NumTets > 0)
	{
		Meshes.Add(FInt32Range(0, NumTets));
	}

	TArray<TSharedPtr<FJsonValue>> Problems, Notes, Rows;
	int32 BadIndex = 0, NonFinite = 0, Degenerate = 0, Inverted = 0, Slivers = 0, Unused = 0, Split = 0;
	TArray<FString> BadAt, DegenerateAt, InvertedAt, SliverAt, SplitAt;
	TArray<bool> Used;
	Used.SetNumZeroed(NumVertices);
	for (int32 Index = 0; Index < NumVertices; ++Index)
	{
		NonFinite += (*Vertex)[Index].ContainsNaN() ? 1 : 0;
	}
	double TotalVolume = 0.0;
	for (int32 Mesh = 0; Mesh < Meshes.Num(); ++Mesh)
	{
		const int32 First = FMath::Clamp(Meshes[Mesh].GetLowerBoundValue(), 0, NumTets);
		const int32 End = FMath::Clamp(Meshes[Mesh].GetUpperBoundValue(), First, NumTets);
		TArray<double> Volumes;
		TArray<int32> Valid;
		TArray<int32> Joined; // a corner of each tet joined into the islands
		double MinQuality = 1.0, WorstAspect = 0.0, Volume = 0.0;
		TArray<int32> Parent;
		Parent.SetNumUninitialized(NumVertices);
		for (int32 Index = 0; Index < NumVertices; ++Index)
		{
			Parent[Index] = Index;
		}
		for (int32 Tet = First; Tet < End; ++Tet)
		{
			const FIntVector4& Corners = (*Tets)[Tet];
			bool bInRange = true;
			for (int32 Corner = 0; Corner < 4; ++Corner)
			{
				bInRange &= Corners[Corner] >= 0 && Corners[Corner] < NumVertices;
			}
			const bool bDistinct = bInRange && Corners[0] != Corners[1] && Corners[0] != Corners[2] && Corners[0] != Corners[3] && Corners[1] != Corners[2] && Corners[1] != Corners[3] && Corners[2] != Corners[3];
			if (!bDistinct)
			{
				++BadIndex;
				BadAt.Add(FString::Printf(TEXT("tet %d (%d %d %d %d)"), Tet, Corners[0], Corners[1], Corners[2], Corners[3]));
				continue;
			}
			const Chaos::TTetrahedron<Chaos::FReal> Shape{FVector((*Vertex)[Corners[0]]), FVector((*Vertex)[Corners[1]]), FVector((*Vertex)[Corners[2]]), FVector((*Vertex)[Corners[3]])};
			const double Signed = Shape.GetSignedVolume();
			const double TetQuality = Quality(Signed, Shape.GetMaxEdgeLength());
			MinQuality = FMath::Min(MinQuality, TetQuality);
			for (int32 Corner = 0; Corner < 4; ++Corner)
			{
				Used[Corners[Corner]] = true;
				Parent[Root(Parent, Corners[Corner])] = Root(Parent, Corners[0]);
			}
			Joined.Add(Corners[0]);
			if (!FMath::IsFinite(Signed))
			{
				continue;
			}
			Volume += FMath::Abs(Signed);
			if (TetQuality < 1.0e-3)
			{
				++Degenerate;
				DegenerateAt.Add(FString::Printf(TEXT("tet %d (quality %.5f)"), Tet, TetQuality));
				continue;
			}
			const double Aspect = Shape.GetAspectRatio();
			WorstAspect = FMath::Max(WorstAspect, Aspect);
			if (Aspect > MaxAspectRatio)
			{
				++Slivers;
				SliverAt.Add(FString::Printf(TEXT("tet %d (aspect ratio %.1f)"), Tet, Aspect));
			}
			Volumes.Add(Signed);
			Valid.Add(Tet);
		}
		// The orientation most of the mesh's tets share is the mesh's; a tet turned the other way is folded through.
		const int32 Positive = Volumes.FilterByPredicate([](double Each) { return Each > 0.0; }).Num();
		const bool bPositive = Positive * 2 >= Volumes.Num();
		for (int32 Index = 0; Index < Volumes.Num(); ++Index)
		{
			if ((Volumes[Index] > 0.0) != bPositive)
			{
				++Inverted;
				InvertedAt.Add(FString::Printf(TEXT("tet %d (%.3f cm3)"), Valid[Index], Volumes[Index]));
			}
		}
		// Islands over this mesh's joined tets: a tet skipped as bad_index was never joined, and its corner counted as
		// an island of its own.
		TSet<int32> Islands;
		for (const int32 Corner : Joined)
		{
			Islands.Add(Root(Parent, Corner));
		}
		if (Islands.Num() > 1)
		{
			++Split;
			SplitAt.Add(FString::Printf(TEXT("tet mesh %d (%d islands)"), Mesh, Islands.Num()));
		}
		TotalVolume += Volume;
		const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetNumberField(TEXT("mesh"), Mesh);
		Row->SetNumberField(TEXT("tetrahedra"), End - First);
		Row->SetNumberField(TEXT("volumeCm3"), McpFindings::Round(Volume, 0.01));
		Row->SetNumberField(TEXT("minQuality"), McpFindings::Round(End > First ? MinQuality : 0.0, 0.001));
		Row->SetNumberField(TEXT("worstAspectRatio"), McpFindings::Round(WorstAspect, 0.01));
		Row->SetStringField(TEXT("orientation"), bPositive ? TEXT("positive") : TEXT("negative"));
		Row->SetNumberField(TEXT("islands"), Islands.Num());
		Rows.Add(MakeShared<FJsonValueObject>(Row));
	}

	// A vertex of a geometry no tet uses has no mass and nothing holding it.
	TArray<FString> UnusedAt;
	for (int32 Geometry = 0; VertexStart && VertexCount && Geometry < VertexStart->Num(); ++Geometry)
	{
		for (int32 Index = (*VertexStart)[Geometry]; Index < (*VertexStart)[Geometry] + (*VertexCount)[Geometry] && Index < NumVertices; ++Index)
		{
			if (Index >= 0 && !Used[Index])
			{
				++Unused;
				UnusedAt.Add(FString::Printf(TEXT("vertex %d"), Index));
			}
		}
	}
	const int32 Kinematic = CountKinematic(Collection, NumVertices);
	const GeometryCollection::Facades::FPositionTargetFacade Targets(Collection);
	const int32 TargetCount = Targets.IsValid() ? Targets.NumPositionTargets() : 0;

	Finding(Problems, TEXT("empty"), NumTets == 0 ? 1 : 0, TEXT("The asset has no tetrahedra: there is nothing to simulate."));
	Finding(Problems, TEXT("bad_index"), BadIndex, TEXT("Tets that name a vertex the collection lacks, or the same vertex twice."), BadAt);
	Finding(Problems, TEXT("non_finite"), NonFinite, TEXT("Vertices with a NaN or infinite position."));
	Finding(Problems, TEXT("degenerate"), Degenerate, TEXT("Tets with no volume (quality under 0.001): their element is singular and the solver divides by zero."), DegenerateAt);
	Finding(Problems, TEXT("inverted"), Inverted, TEXT("Tets turned the other way from the rest of their mesh: folded through their neighbours, they push the mesh inside out."), InvertedAt);
	Finding(Problems, TEXT("sliver"), Slivers, FString::Printf(TEXT("Tets with an aspect ratio over %.1f: stiff, and they jitter."), MaxAspectRatio), SliverAt);
	Finding(Notes, TEXT("unused_vertices"), Unused, TEXT("Vertices no tet uses: they carry no mass and stay where they are."), UnusedAt);
	Finding(Notes, TEXT("islands"), Split, TEXT("Tet meshes made of pieces that share no vertex: the pieces move apart."), SplitAt);
	Finding(Notes, TEXT("unconstrained"), NumTets > 0 && Kinematic == 0 && TargetCount == 0 ? 1 : 0, TEXT("No kinematic vertex and no position target: with gravity on, the whole body falls."));

	const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetStringField(TEXT("verdict"), Problems.IsEmpty() ? TEXT("ok") : TEXT("problems"));
	Out->SetArrayField(TEXT("problems"), Problems);
	Out->SetArrayField(TEXT("notes"), Notes);
	Out->SetStringField(TEXT("asset"), Asset);
	Out->SetNumberField(TEXT("tetrahedra"), NumTets);
	Out->SetNumberField(TEXT("vertices"), NumVertices);
	Out->SetNumberField(TEXT("volumeCm3"), McpFindings::Round(TotalVolume, 0.01));
	Out->SetNumberField(TEXT("kinematicVertices"), Kinematic);
	Out->SetNumberField(TEXT("positionTargets"), TargetCount);
	Out->SetArrayField(TEXT("rows"), Rows);
	return Out;
}

bool HandleVerifyFleshAsset(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	const FString Path = GetJsonStringField(Payload, TEXT("assetPath"));
	const UFleshAsset* Asset = Cast<UFleshAsset>(McpHandlerUtils::ResolveObjectFromPath(Path));
	const TSharedPtr<const FFleshCollection> Collection = Asset ? Asset->GetFleshCollection() : nullptr;
	if (!Collection)
	{
		Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("'%s' is not a flesh asset."), *Path), TEXT("ASSET_NOT_FOUND"));
		return true;
	}
	const TSharedPtr<FJsonObject> Result = Verify(Asset->GetPathName(), *Collection, FMath::Max(GetJsonNumberField(Payload, TEXT("maxAspectRatio"), 25.0), 1.5));
	Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("%s: %d tetrahedra; %s."), *Asset->GetPathName(), static_cast<int32>(Result->GetNumberField(TEXT("tetrahedra"))),
		*Result->GetStringField(TEXT("verdict"))), Result);
	return true;
}
} // namespace McpFlesh
#else
namespace McpFlesh
{
static bool NotBuilt(UEngineWireSubsystem& Bridge, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	Bridge.SendAutomationError(Socket, RequestId, TEXT("This engine's ChaosFlesh plugin lacks the API EngineWire's Chaos Flesh bridge is written against (a flesh asset given its collection), so nothing of it was linked: use a newer engine."), TEXT("ENGINE_VERSION_UNSUPPORTED"));
	return true;
}

bool HandleVerifyFleshAsset(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>&, TSharedPtr<FMcpBridgeWebSocket> Socket) { return NotBuilt(Bridge, RequestId, Socket); }
bool HandleMakeFleshAsset(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>&, TSharedPtr<FMcpBridgeWebSocket> Socket) { return NotBuilt(Bridge, RequestId, Socket); }
} // namespace McpFlesh
#endif
