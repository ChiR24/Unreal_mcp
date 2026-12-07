// Copyright (c) 2025 EngineWire Contributors
// The program's chain evaluated through Manifold (or the engine's own boolean, for comparison).

#include "HardSurface/McpHardSurface.h"

#include "Dom/JsonObject.h"
#include "Domains/Geometry/Spatial/McpSpatialMeshes.h"
#include "Engine/StaticMesh.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPPaths.h"
#include "Foundation/BridgeHelpers/Security/McpProjectPaths.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"

#if MCP_HAS_FULL_GEOMETRY_SCRIPT
#include "GeometryScript/MeshBooleanFunctions.h"
#include "UDynamicMesh.h"
#endif

namespace McpHardSurface
{
bool Evaluate(const FProgram& Program, TArray<FInstance>& Instances, bool bEngineKernel, McpSpatial::FMesh& OutMesh, TSharedPtr<FJsonObject>& OutStats,
	FString& OutError, FString& OutCode)
{
	OutStats = MakeShared<FJsonObject>();
	const double Start = FPlatformTime::Seconds();
	if (Instances.Num() == 0)
	{
		OutError = TEXT("the program has no parts");
		OutCode = TEXT("INVALID_ARGUMENT");
		return false;
	}
	int32 InputTriangles = 0;
	for (const FInstance& I : Instances) InputTriangles += I.Mesh.NumTriangles();
	OutStats->SetNumberField(TEXT("instances"), Instances.Num());
	OutStats->SetNumberField(TEXT("inputTriangles"), InputTriangles);
	if (!bEngineKernel)
	{
		TArray<McpSpatial::FBoolOperand> Operands;
		for (int32 I = 0; I < Instances.Num(); ++I)
		{
			McpSpatial::FBoolOperand Operand;
			Operand.Mesh = &Instances[I].Mesh;
			Operand.Op = Program.Parts[Instances[I].Part].Op;
			Operands.Add(Operand);
		}
		// Geometry closer than the precision counts as one: a face coplanar to within it with another meets it as
		// coplanar, and the sub-precision slivers a near miss would leave are collapsed.
		FBox3d All(ForceInit);
		for (const FInstance& I : Instances)
		{
			for (const FVector3d& P : I.Mesh.Positions) All += P;
		}
		const double Precision = Program.Precision > 0.0 ? Program.Precision : 2e-6 * FMath::Max(All.GetSize().Size(), 1.0);
		OutStats->SetNumberField(TEXT("precision"), Precision);
		McpSpatial::FResult Result = McpSpatial::Boolean(Operands, Precision);
		if (!Result.bOk)
		{
			OutError = FString::Printf(TEXT("Manifold refused the chain at copy %d (%s): %s"), Result.FailedOperand,
				Instances.IsValidIndex(Result.FailedOperand) ? *Program.Parts[Instances[Result.FailedOperand].Part].Name : TEXT("?"), *Result.Error);
			OutCode = Result.ErrorCode.IsEmpty() ? TEXT("BOOLEAN_FAILED") : Result.ErrorCode;
			return false;
		}
		OutMesh = MoveTemp(Result.Mesh);
		OutStats->SetStringField(TEXT("kernel"), TEXT("manifold"));
		OutStats->SetNumberField(TEXT("genus"), Result.Genus);
		OutStats->SetNumberField(TEXT("shells"), Result.Shells);
	}
	else
	{
#if MCP_HAS_FULL_GEOMETRY_SCRIPT
		// The engine's own mesh boolean (Geometry Script ApplyMeshBoolean over FMeshBoolean), chained the same way.
		UDynamicMesh* Acc = NewObject<UDynamicMesh>(GetTransientPackage());
		Acc->EditMesh([&](UE::Geometry::FDynamicMesh3& M) { McpSpatialMeshes::ToDynamicMesh(Instances[0].Mesh, FTransform::Identity, M); });
		for (int32 I = 1; I < Instances.Num(); ++I)
		{
			UDynamicMesh* Tool = NewObject<UDynamicMesh>(GetTransientPackage());
			Tool->EditMesh([&](UE::Geometry::FDynamicMesh3& M) { McpSpatialMeshes::ToDynamicMesh(Instances[I].Mesh, FTransform::Identity, M); });
			const McpSpatial::EBoolOp Op = Program.Parts[Instances[I].Part].Op;
			const EGeometryScriptBooleanOperation EngineOp = Op == McpSpatial::EBoolOp::Union ? EGeometryScriptBooleanOperation::Union
				: Op == McpSpatial::EBoolOp::Difference ? EGeometryScriptBooleanOperation::Subtract : EGeometryScriptBooleanOperation::Intersection;
			FGeometryScriptMeshBooleanOptions Options;
			UGeometryScriptLibrary_MeshBooleanFunctions::ApplyMeshBoolean(Acc, FTransform::Identity, Tool, FTransform::Identity, EngineOp, Options, nullptr);
		}
		Acc->ProcessMesh([&](const UE::Geometry::FDynamicMesh3& M) { OutMesh = McpSpatialMeshes::FromDynamicMesh(M, FTransform::Identity); });
		// The engine result carries the conversion's own layout; the program's is normal, colour, one UV channel.
		McpSpatial::FMesh Bare;
		Bare.Positions = OutMesh.Positions;
		Bare.Indices = OutMesh.Indices;
		Bare.TriGroups = OutMesh.TriGroups;
		OutMesh = MoveTemp(Bare);
		FillCornerProps(OutMesh);
		OutStats->SetStringField(TEXT("kernel"), TEXT("engine"));
#else
		OutError = TEXT("the engine kernel needs Geometry Script");
		OutCode = TEXT("GEOMETRY_SCRIPT_UNAVAILABLE");
		return false;
#endif
	}
	if (OutMesh.NumCornerProps != 9) FillCornerProps(OutMesh);
	FBox3d Bounds(ForceInit);
	for (const FVector3d& P : OutMesh.Positions) Bounds += P;
	// Below the audit's own weld (1e-6 of the size) two corners count as one, so the cleanup works a little above it.
	// Then seam slivers (under a thousandth of the size across, the audit's own bound) are collapsed or turned, each
	// change moving the surface by at most half the tolerance; that pass is kept only where it leaves the mesh no worse
	// (no new open, non-manifold or crossing edges), since a move between two faces a hair apart can push one through.
	const double Diagonal = FMath::Max(Bounds.GetSize().Size(), 1e-3);
	int32 Cleaned = 0, SliversFixed = 0;
	if (Program.bRepair)
	{
		Cleaned = CleanDegenerates(OutMesh, 1e-5 * Diagonal);
		McpSpatial::FMesh Thinned = OutMesh;
		SliversFixed = CleanDegenerates(Thinned, 1e-5 * Diagonal, 0.5 * Program.Tolerance, 1e-3 * Diagonal, 1.0);
		if (SliversFixed > 0)
		{
			auto Faults = [Diagonal](const McpSpatial::FMesh& M)
			{
				const McpSpatial::FTopology T = McpSpatial::Analyze(M, 1e-6 * Diagonal, true);
				return T.BoundaryEdges + T.NonManifoldEdges + T.NonManifoldVertices + T.DegenerateTriangles + T.SelfIntersections;
			};
			if (Faults(Thinned) <= Faults(OutMesh)) OutMesh = MoveTemp(Thinned);
			else SliversFixed = 0;
		}
	}
	OutStats->SetNumberField(TEXT("sliversFixed"), SliversFixed);
	OutStats->SetNumberField(TEXT("degenerateFixed"), Cleaned);
	SplitHardNormals(OutMesh, Program.HardAngleDeg);
	BoxProjectUvs(OutMesh, Program.UvScale);
	double Chord = 0.0;
	for (const FInstance& I : Instances) Chord = FMath::Max(Chord, I.ChordError);
	OutStats->SetNumberField(TEXT("triangles"), OutMesh.NumTriangles());
	OutStats->SetNumberField(TEXT("chordError"), Chord);
	OutStats->SetNumberField(TEXT("seconds"), FPlatformTime::Seconds() - Start);
	return true;
}
} // namespace McpHardSurface
