// Copyright (c) 2025 EngineWire Contributors
//
// manage_asset harden_mesh: a static mesh brought in from outside (USD, FBX, OBJ, glTF, a scan) made sound, LOD 0's source
// geometry repaired by McpMeshHarden and checked with check_mesh's own reading before and after, so the answer says what
// was wrong, what was done, and what is still wrong (an open hole or an edge of three faces is reported, not guessed at).
// dryRun reports the same without changing the mesh; otherwise the change is one undo step and the asset is saved.
// closeManifold goes on to the spatial core's repair (McpSpatialCore.h), within budgetSeconds: holes filled,
// non-manifold edges split, shells that pass through each other unioned, and, in auto or remesh mode, a shell that
// cannot be closed exactly rebuilt from its winding number, so the mesh comes out a closed manifold that booleans and
// containment tests can use.

#include "Mesh/McpMeshHarden.h"

#include "Domains/Geometry/Spatial/McpSpatialDynamic.h"

#include "Domains/Inspect/MeshCheck/McpMeshCheck.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMeshToMeshDescription.h"
#include "Safety/McpSafeOperations.h"
#include "Engine/StaticMesh.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "MeshDescription.h"
#include "MeshDescriptionToDynamicMesh.h"
#include "ScopedTransaction.h"
#include "StaticMeshAttributes.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsMeshSource.h"
#include "Foundation/McpCapabilityPrincipal.h"

namespace McpMeshHarden
{
namespace
{
McpMeshCheck::FReport Check(const FMeshDescription& Description)
{
	TArray<FVector3f> Positions;
	TArray<int32> Corners;
	McpMeshCheck::ReadDescriptionTriangles(Description, Positions, Corners);
	return McpMeshCheck::Analyze(Positions, Corners);
}

// What is still wrong after the repair, each with why it was left.
TArray<TSharedPtr<FJsonValue>> Remaining(const McpMeshCheck::FReport& After)
{
	TArray<TSharedPtr<FJsonValue>> Out;
	const auto Add = [&Out](const TCHAR* Check, int32 Count, const TCHAR* Why)
	{
		if (Count > 0)
		{
			const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
			Row->SetStringField(TEXT("check"), Check);
			Row->SetNumberField(TEXT("count"), Count);
			Row->SetStringField(TEXT("why"), Why);
			Out.Add(MakeShared<FJsonValueObject>(Row));
		}
	};
	Add(TEXT("inside_out"), After.InsideOutParts, TEXT("closed pieces still wound inward (orient or turnInsideOut was off)"));
	Add(TEXT("flipped"), After.FlippedEdges, TEXT("faces still disagreeing with a neighbour: a one-sided surface, or orient was off"));
	Add(TEXT("non_manifold"), After.NonManifoldEdges, TEXT("edges shared by three or more faces: which faces belong together is a modelling choice, so they are left for the source unless closeManifold is set"));
	Add(TEXT("degenerate"), After.DegenerateTriangles, TEXT("faces with no area"));
	Add(TEXT("open"), After.Holes, TEXT("holes in the surface (open edges); a plane or a shell is meant to be open, so holes are reported, not filled, unless closeManifold is set"));
	return Out;
}

TSharedPtr<FJsonObject> StatsJson(const FStats& Stats)
{
	const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetNumberField(TEXT("degenerateRemoved"), Stats.DegenerateRemoved);
	Out->SetNumberField(TEXT("trianglesTurned"), Stats.TrianglesTurned);
	Out->SetNumberField(TEXT("piecesTurnedOutward"), Stats.PiecesTurned);
	Out->SetNumberField(TEXT("seamEdgesWelded"), Stats.SeamEdgesWelded);
	Out->SetNumberField(TEXT("orientationConflicts"), Stats.Conflicts);
	return Out;
}
} // namespace

bool HandleHardenMesh(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	const FString MeshPath = GetJsonStringField(Payload, TEXT("meshPath"));
	UStaticMesh* Mesh = Cast<UStaticMesh>(MeshPath.IsEmpty() ? nullptr : McpHandlerUtils::ResolveObjectFromPath(MeshPath));
	const FMeshDescription* Source = McpHandlerUtils::MeshSource(Mesh);
	if (!Source)
	{
		Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("meshPath '%s' is not a static mesh with source geometry (LOD 0)."), *MeshPath), TEXT("NOT_A_STATIC_MESH"));
		return true;
	}
	FOptions Options;
	Options.WeldCm = FMath::Clamp(GetJsonNumberField(Payload, TEXT("weldCm"), Options.WeldCm), 1e-4, 10.0);
	Options.bOrient = GetJsonBoolField(Payload, TEXT("orient"), true);
	Options.bTurnInsideOut = GetJsonBoolField(Payload, TEXT("turnInsideOut"), true);
	Options.bRecomputeNormals = GetJsonBoolField(Payload, TEXT("recomputeNormals"), false);
	Options.HardEdgeDegrees = FMath::Clamp(GetJsonNumberField(Payload, TEXT("hardEdgeDegrees"), Options.HardEdgeDegrees), 0.0, 180.0);
	const bool bDryRun = GetJsonBoolField(Payload, TEXT("dryRun"), false);
	const FString CloseMode = GetJsonStringField(Payload, TEXT("closeManifold"), TEXT("off")).ToLower();
	McpSpatial::FRepairOptions Repair;
	if (CloseMode == TEXT("auto")) Repair.Mode = McpSpatial::ERepairMode::Auto;
	else if (CloseMode == TEXT("remesh")) Repair.Mode = McpSpatial::ERepairMode::Remesh;
	else if (CloseMode == TEXT("exact")) Repair.Mode = McpSpatial::ERepairMode::Exact;
	else if (CloseMode != TEXT("off"))
	{
		Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("Unknown closeManifold '%s'; use off, exact, auto or remesh."), *CloseMode), TEXT("INVALID_ARGUMENT"));
		return true;
	}
	Repair.BudgetSeconds = FMath::Clamp(GetJsonNumberField(Payload, TEXT("budgetSeconds"), 20.0), 1.0, 120.0);

	const McpMeshCheck::FReport Before = Check(*Source);
	UE::Geometry::FDynamicMesh3 Working;
	FMeshDescriptionToDynamicMesh ToDynamic;
	ToDynamic.Convert(Source, Working, true);
	const FStats Stats = Harden(Working, Options);
	// Closing to a manifold runs on the hardened mesh; it carries the normals, every UV channel (up to eight), the
	// vertex colours and the material slots across, from the nearest original surface where it rebuilds.
	TSharedPtr<FJsonObject> Closing;
	bool bClosed = false;
	if (CloseMode != TEXT("off"))
	{
		McpSpatial::FMesh Closed;
		McpSpatial::FRepairReport Report;
		bClosed = McpSpatial::Repair(McpSpatialMeshes::FromDynamicMesh(Working, FTransform::Identity), Repair, Closed, Report) &&
				  Report.Tier != TEXT("already_manifold");
		if (bClosed) McpSpatialMeshes::ToDynamicMesh(Closed, FTransform::Identity, Working);
		Closing = McpSpatialMeshes::RepairReportJson(Report);
		Closing->SetBoolField(TEXT("applied"), bClosed);
		Closing->SetNumberField(TEXT("uvChannelsDropped"), bClosed ? FMath::Max(0, FStaticMeshConstAttributes(*Source).GetVertexInstanceUVs().GetNumChannels() - McpSpatialMeshes::MaxUvLayers) : 0);
	}
	const bool bAltered = Stats.Changed() || bClosed;
	FMeshDescription Repaired;
	FStaticMeshAttributes(Repaired).Register();
	FDynamicMeshToMeshDescription ToDescription;
	ToDescription.Convert(&Working, Repaired, !Options.bRecomputeNormals && !bClosed && Stats.TrianglesTurned + Stats.PiecesTurned == 0);
	const McpMeshCheck::FReport After = bAltered || Options.bRecomputeNormals ? Check(Repaired) : Before;
	const bool bChange = !bDryRun && (bAltered || Options.bRecomputeNormals);
	// The mesh is rewritten in place: engine content (shared by every project on this engine) and, for a restricted
	// caller, a mesh outside its paths are refused before it changes; a dry run still reports.
	if (bChange && (McpSafeOperations::IsEngineContentPackage(Mesh->GetOutermost()->GetName()) || !McpCapabilityPrincipal::ActiveRequestPermitsObject(Mesh)))
	{
		Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("%s is %s, so it is not rewritten (dryRun true reports what would change)."), *Mesh->GetPathName(),
			McpSafeOperations::IsEngineContentPackage(Mesh->GetOutermost()->GetName()) ? TEXT("engine content") : TEXT("outside this caller's paths")), TEXT("PATH_NOT_PERMITTED"));
		return true;
	}
	bool bSaved = false;
	if (bChange)
	{
		const FScopedTransaction Transaction(NSLOCTEXT("EngineWire", "HardenMesh", "Harden mesh"));
		Mesh->Modify();
		Mesh->ModifyMeshDescription(0); // the geometry is an object of its own: without this, undo brought nothing back
		Mesh->CreateMeshDescription(0, MoveTemp(Repaired));
		Mesh->CommitMeshDescription(0);
		Mesh->PostEditChange(); // which builds it
		Mesh->MarkPackageDirty();
		bSaved = GetJsonBoolField(Payload, TEXT("save"), true) && McpSafeAssetSave(Mesh);
	}
	const TArray<TSharedPtr<FJsonValue>> Left = Remaining(After);
	const bool bSound = After.InsideOutParts + After.FlippedEdges + After.NonManifoldEdges + After.DegenerateTriangles == 0;
	const TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
	Result->SetStringField(TEXT("meshPath"), Mesh->GetPathName());
	const bool bClosedWanted = CloseMode != TEXT("off");
	const bool bVerdictSound = bSound && (!bClosedWanted || After.Holes == 0);
	Result->SetStringField(TEXT("verdict"), !bAltered && bVerdictSound ? TEXT("already_sound") : bVerdictSound ? TEXT("sound") : TEXT("problems"));
	Result->SetBoolField(TEXT("dryRun"), bDryRun);
	Result->SetBoolField(TEXT("changed"), bChange);
	Result->SetBoolField(TEXT("saved"), bSaved);
	Result->SetObjectField(TEXT("repairs"), StatsJson(Stats));
	if (Closing) Result->SetObjectField(TEXT("manifold"), Closing);
	Result->SetObjectField(TEXT("before"), McpMeshCheck::ToJson(Before));
	Result->SetObjectField(TEXT("after"), McpMeshCheck::ToJson(After));
	Result->SetArrayField(TEXT("remaining"), Left);
	Result->SetNumberField(TEXT("lodsNotTouched"), FMath::Max(0, Mesh->GetNumSourceModels() - 1));
	FString State = bVerdictSound ? TEXT("the mesh is sound") : FString::Printf(TEXT("%d kinds of problem remain"), Left.Num());
	if (Closing && bClosed) State += FString::Printf(TEXT(", closed to a manifold (%s)"), *Closing->GetStringField(TEXT("tier")));
	else if (Closing && Closing->HasField(TEXT("error"))) State += TEXT(", not closed to a manifold: ") + Closing->GetStringField(TEXT("error"));
	else if (Closing) State += TEXT(", already a closed manifold");
	Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("%s %s: %d degenerate faces removed, %d faces turned to agree, %d closed pieces turned outward, %d seam edges welded; %s."),
		bDryRun ? TEXT("Would harden") : bChange ? TEXT("Hardened") : TEXT("Checked"), *Mesh->GetName(), Stats.DegenerateRemoved, Stats.TrianglesTurned, Stats.PiecesTurned,
		Stats.SeamEdgesWelded, *State), Result);
	return true;
}
} // namespace McpMeshHarden
