// Copyright (c) 2025 EngineWire Contributors
//
// manage_sequence verify_ndisplay_config: the checks of an nDisplay config, as the cluster would start it. Windows on
// one host and viewports in one window are rectangles that must not overlap or leave their window; projection
// parameters must name a component of the right kind or a viewport of the same node.

#include "NDisplay/McpNDisplay.h"

#include "Dom/JsonObject.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpFindings.h"

#if MCP_HAS_NDISPLAY
#include "Components/DisplayClusterCameraComponent.h"
#include "Components/MeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "DisplayClusterConfigurationTypes.h"
#include "DisplayClusterConfigurationTypes_Viewport.h"
#include "Misc/Paths.h"
#endif

namespace McpNDisplay
{
#if MCP_HAS_NDISPLAY
namespace
{
bool Overlap(const FDisplayClusterConfigurationRectangle& A, const FDisplayClusterConfigurationRectangle& B)
{
	return A.X < B.X + B.W && B.X < A.X + A.W && A.Y < B.Y + B.H && B.Y < A.Y + A.H;
}

FString Rect(const FDisplayClusterConfigurationRectangle& R) { return FString::Printf(TEXT("%dx%d at %d,%d"), R.W, R.H, R.X, R.Y); }

// The engine's projection policies (and link, which takes its view from another viewport), by lower-case name.
bool KnownPolicy(const FString& Type)
{
	return Type == TEXT("link") || UDisplayClusterConfigurationData::ProjectionPolicies.Array().ContainsByPredicate([&Type](const FString& Each) { return Each.ToLower() == Type; });
}

const FString* Param(const FDisplayClusterConfigurationProjection& Policy, const TCHAR* Key)
{
	for (const TPair<FString, FString>& Pair : Policy.Parameters)
	{
		if (Pair.Key.Equals(Key, ESearchCase::IgnoreCase))
		{
			return &Pair.Value;
		}
	}
	return nullptr;
}
} // namespace

TSharedPtr<FJsonObject> Verify(const UDisplayClusterConfigurationData& Config, const TMap<FString, const UActorComponent*>& Components, const FString& Name)
{
	TArray<TSharedPtr<FJsonValue>> Problems, Notes, Rows;
	TMap<FString, TArray<FString>> At;  // check -> places
	const auto Add = [&At](const TCHAR* Check, const FString& Place) { At.FindOrAdd(Check).Add(Place); };
	const UDisplayClusterConfigurationCluster* Cluster = Config.Cluster;
	const TMap<FString, TObjectPtr<UDisplayClusterConfigurationClusterNode>> NoNodes;
	const TMap<FString, TObjectPtr<UDisplayClusterConfigurationClusterNode>>& Nodes = Cluster ? Cluster->Nodes : NoNodes;
	if (Cluster && !Nodes.IsEmpty() && !Nodes.Contains(Cluster->PrimaryNode.Id))
	{
		Add(TEXT("no_primary"), Cluster->PrimaryNode.Id.IsEmpty() ? TEXT("(none set)") : Cluster->PrimaryNode.Id);
	}
	if (Cluster)
	{
		const FDisplayClusterConfigurationPrimaryNodePorts& Ports = Cluster->PrimaryNode.Ports;
		if (Ports.ClusterSync == 0 || Ports.ClusterEventsJson == 0 || Ports.ClusterEventsBinary == 0 || Ports.ClusterSync == Ports.ClusterEventsJson
			|| Ports.ClusterSync == Ports.ClusterEventsBinary || Ports.ClusterEventsJson == Ports.ClusterEventsBinary)
		{
			Add(TEXT("port_clash"), FString::Printf(TEXT("sync %d, json events %d, binary events %d"), Ports.ClusterSync, Ports.ClusterEventsJson, Ports.ClusterEventsBinary));
		}
	}
	const auto Is = [&Components](const FString& Component, UClass* Class)
	{
		const UActorComponent* const* Found = Components.Find(Component);
		return Found && *Found && (*Found)->IsA(Class);
	};
	TArray<TPair<FString, const UDisplayClusterConfigurationClusterNode*>> Placed;  // node windows, to compare per host
	for (const TPair<FString, TObjectPtr<UDisplayClusterConfigurationClusterNode>>& NodePair : Nodes)
	{
		const UDisplayClusterConfigurationClusterNode* Node = NodePair.Value;
		if (!Node)
		{
			continue;
		}
		const FString& NodeId = NodePair.Key;
		const FDisplayClusterConfigurationRectangle& Window = Node->WindowRect;
		if (Node->Host.IsEmpty())
		{
			Add(TEXT("no_host"), NodeId);
		}
		if (Window.W <= 0 || Window.H <= 0)
		{
			Add(TEXT("empty_window"), FString::Printf(TEXT("%s (%s)"), *NodeId, *Rect(Window)));
		}
		for (const TPair<FString, const UDisplayClusterConfigurationClusterNode*>& Other : Placed)
		{
			if (!Node->bRenderHeadless && !Other.Value->bRenderHeadless && Other.Value->Host == Node->Host && Overlap(Other.Value->WindowRect, Window))
			{
				Add(TEXT("window_overlap"), FString::Printf(TEXT("%s and %s on %s"), *Other.Key, *NodeId, *Node->Host));
			}
		}
		Placed.Add({NodeId, Node});
		if (Node->bRenderHeadless)
		{
			Add(TEXT("headless_node"), NodeId);
		}
		if (Node->Viewports.IsEmpty())
		{
			Add(TEXT("idle_node"), NodeId);
		}
		TArray<TPair<FString, const UDisplayClusterConfigurationViewport*>> Seen;
		for (const TPair<FString, TObjectPtr<UDisplayClusterConfigurationViewport>>& ViewportPair : Node->Viewports)
		{
			const UDisplayClusterConfigurationViewport* Viewport = ViewportPair.Value;
			if (!Viewport)
			{
				continue;
			}
			const FString Where = NodeId + TEXT("/") + ViewportPair.Key;
			const FDisplayClusterConfigurationRectangle& Region = Viewport->Region;
			if (!Viewport->bAllowRendering)
			{
				Add(TEXT("disabled_viewport"), Where);
			}
			if (Region.W <= 0 || Region.H <= 0)
			{
				Add(TEXT("empty_viewport"), Where);
			}
			else if (Region.X < 0 || Region.Y < 0 || Region.X + Region.W > Window.W || Region.Y + Region.H > Window.H)
			{
				Add(TEXT("viewport_outside_window"), FString::Printf(TEXT("%s (%s in a %dx%d window)"), *Where, *Rect(Region), Window.W, Window.H));
			}
			for (const TPair<FString, const UDisplayClusterConfigurationViewport*>& Other : Seen)
			{
				if (Viewport->bAllowRendering && Other.Value->bAllowRendering && Overlap(Other.Value->Region, Region))
				{
					Add(TEXT("viewport_overlap"), FString::Printf(TEXT("%s and %s on %s"), *Other.Key, *ViewportPair.Key, *NodeId));
				}
			}
			Seen.Add({ViewportPair.Key, Viewport});
			if (!Viewport->Camera.IsEmpty() && !Is(Viewport->Camera, UDisplayClusterCameraComponent::StaticClass()))
			{
				Add(TEXT("missing_view_point"), FString::Printf(TEXT("%s (%s)"), *Where, *Viewport->Camera));
			}
			const FDisplayClusterConfigurationProjection& Policy = Viewport->ProjectionPolicy;
			const FString Type = Policy.Type.ToLower();
			if (Type.IsEmpty())
			{
				Add(TEXT("no_projection"), Where);
				continue;
			}
			if (!KnownPolicy(Type))
			{
				Add(TEXT("unknown_projection"), FString::Printf(TEXT("%s (%s)"), *Where, *Policy.Type));
			}
			const FString* Mesh = Param(Policy, TEXT("mesh_component"));
			const FString* Camera = Param(Policy, TEXT("camera_component"));
			const FString* Target = Param(Policy, TEXT("viewport"));
			const UStaticMeshComponent* StaticMesh = Mesh ? Cast<UStaticMeshComponent>(Components.FindRef(*Mesh)) : nullptr;
			const bool bMeshBad = Type == TEXT("mesh") && (!Mesh || !Is(*Mesh, UMeshComponent::StaticClass()) || (StaticMesh && !StaticMesh->GetStaticMesh()));
			const bool bCameraBad = Type == TEXT("camera") && Camera && !Camera->IsEmpty() && !Is(*Camera, UDisplayClusterCameraComponent::StaticClass());
			const bool bReferenceBad = Type == TEXT("reference") && (!Target || *Target == ViewportPair.Key || !Node->Viewports.Contains(*Target));
			if (bMeshBad || bCameraBad || bReferenceBad)
			{
				Add(TEXT("missing_projection_target"), FString::Printf(TEXT("%s (%s: %s)"), *Where, *Policy.Type,
					bMeshBad ? (Mesh ? **Mesh : TEXT("no mesh_component")) : bCameraBad ? **Camera : (Target ? **Target : TEXT("no viewport"))));
			}
			for (const TCHAR* Key : {TEXT("file"), TEXT("inifile"), TEXT("pfm")})
			{
				const FString* File = Param(Policy, Key);
				if (File && !File->IsEmpty() && !FPaths::FileExists(FPaths::IsRelative(*File) ? FPaths::Combine(FPaths::ProjectDir(), *File) : *File))
				{
					Add(TEXT("missing_calibration_file"), FString::Printf(TEXT("%s (%s)"), *Where, **File));
				}
			}
		}
		const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("node"), NodeId);
		Row->SetStringField(TEXT("host"), Node->Host);
		Row->SetStringField(TEXT("window"), Rect(Window));
		Row->SetNumberField(TEXT("viewports"), Node->Viewports.Num());
		Row->SetBoolField(TEXT("primary"), Cluster && Cluster->PrimaryNode.Id == NodeId);
		Row->SetBoolField(TEXT("headless"), Node->bRenderHeadless);
		Rows.Add(MakeShared<FJsonValueObject>(Row));
	}
	const auto Report = [&At](TArray<TSharedPtr<FJsonValue>>& Into, const TCHAR* Check, const FString& Text)
	{
		const TArray<FString>* Places = At.Find(Check);
		McpFindings::Finding(Into, Check, Places ? Places->Num() : 0, Text, Places ? *Places : TArray<FString>());
	};
	McpFindings::Finding(Problems, TEXT("no_nodes"), Nodes.IsEmpty() ? 1 : 0, TEXT("The cluster has no nodes: nothing renders."));
	Report(Problems, TEXT("no_primary"), TEXT("The primary node is not one of the cluster's nodes: the cluster cannot start."));
	Report(Problems, TEXT("port_clash"), TEXT("The primary node's ports are zero or shared: cluster sync and events cannot all listen."));
	Report(Problems, TEXT("no_host"), TEXT("Nodes with no host address: they are never launched."));
	Report(Problems, TEXT("empty_window"), TEXT("Nodes whose window has no size."));
	Report(Problems, TEXT("window_overlap"), TEXT("Windows on one host overlapping: one covers the other on that machine's display."));
	Report(Problems, TEXT("empty_viewport"), TEXT("Viewports with no size."));
	Report(Problems, TEXT("viewport_outside_window"), TEXT("Viewports reaching outside their node's window: the outside part is never shown."));
	Report(Problems, TEXT("viewport_overlap"), TEXT("Enabled viewports overlapping in one window: one draws over the other."));
	Report(Problems, TEXT("no_projection"), TEXT("Viewports with no projection policy."));
	Report(Problems, TEXT("unknown_projection"), TEXT("Viewports with a projection policy this engine does not have."));
	Report(Problems, TEXT("missing_projection_target"), TEXT("Projection parameters naming a component that is not there or not of its kind (or a static mesh component with no mesh), or a viewport not on the node."));
	Report(Problems, TEXT("missing_view_point"), TEXT("Viewports whose view point is not a camera component of the root actor."));
	Report(Problems, TEXT("missing_calibration_file"), TEXT("Calibration files the projection names that are not on disk."));
	McpFindings::Finding(Notes, TEXT("single_node"), Nodes.Num() == 1 ? 1 : 0, TEXT("A cluster of one node: fine for a preview, no synchronisation to test."));
	Report(Notes, TEXT("idle_node"), TEXT("Nodes with no viewport: they render nothing."));
	Report(Notes, TEXT("disabled_viewport"), TEXT("Viewports switched off."));
	Report(Notes, TEXT("headless_node"), TEXT("Nodes rendering headless (offscreen, for media output)."));

	int32 Viewports = 0;
	for (const TPair<FString, TObjectPtr<UDisplayClusterConfigurationClusterNode>>& NodePair : Nodes)
	{
		Viewports += NodePair.Value ? NodePair.Value->Viewports.Num() : 0;
	}
	const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetStringField(TEXT("verdict"), Problems.IsEmpty() ? TEXT("ok") : TEXT("problems"));
	Out->SetArrayField(TEXT("problems"), Problems);
	Out->SetArrayField(TEXT("notes"), Notes);
	Out->SetStringField(TEXT("config"), Name);
	Out->SetStringField(TEXT("primaryNode"), Cluster ? Cluster->PrimaryNode.Id : FString());
	Out->SetNumberField(TEXT("nodes"), Nodes.Num());
	Out->SetNumberField(TEXT("viewports"), Viewports);
	Out->SetArrayField(TEXT("rows"), Rows);
	return Out;
}

#endif
} // namespace McpNDisplay
