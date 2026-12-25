// Copyright (c) 2025 EngineWire Contributors
//
// verify_groom and make_groom: grooms as the asset holds them. A groom's strands are read from its source hair
// description, grouped the way the groom builds them; a new groom is written as one group of strands, its guides
// generated from them, and built before it is checked and saved.

#include "Groom/McpGroom.h"

#include "Dom/JsonObject.h"
#include "EngineWireSubsystem.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"

#if MCP_HAS_GROOM
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetToolsModule.h"
#include "EditorAssetLibrary.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "GroomAsset.h"
#include "GroomBuilder.h"
#include "HairDescription.h"
#include "MeshDescription.h"
#include "Misc/PackageName.h"
#include "Safety/McpSafeOperations.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsMeshSource.h"

namespace McpGroom
{
namespace
{
TArray<FGroup> ReadGroups(const UGroomAsset& Groom)
{
	TArray<FGroup> Out;
	FHairDescriptionGroups Groups;
	if (!FGroomBuilder::BuildHairDescriptionGroups(MCP_GROOM_SOURCE_DESCRIPTION(Groom), Groups))
	{
		return Out;
	}
	for (int32 Index = 0; Index < Groups.HairGroups.Num(); ++Index)
	{
		const FHairDescriptionGroup& Source = Groups.HairGroups[Index];
		FGroup& Group = Out.AddDefaulted_GetRef();
		Group.Name = Source.Info.GroupName.IsNone() ? FString::Printf(TEXT("Group %d"), Index) : Source.Info.GroupName.ToString();
		Group.Strands.Points = Source.Strands.StrandsPoints.PointsPosition;
		Group.Strands.Radius = Source.Strands.StrandsPoints.PointsRadius;
		for (const uint16 Count : Source.Strands.StrandsCurves.CurvesCount)
		{
			Group.Strands.Counts.Add(Count);
		}
		Group.Guides = Source.Guides.GetNumCurves();
		if (Groom.GetHairGroupsPhysics().IsValidIndex(Index) && Groom.GetHairGroupsInterpolation().IsValidIndex(Index))
		{
			const FHairInterpolationSettings& Interpolation = Groom.GetHairGroupsInterpolation()[Index].InterpolationSettings;
			Group.bSimulate = Groom.GetHairGroupsPhysics()[Index].SolverSettings.EnableSimulation;
			Group.bImportedGuides = Interpolation.GuideType == EGroomGuideType::Imported;
			Group.GuideDensity = Interpolation.HairToGuideDensity;
		}
	}
	return Out;
}

// The surface of a static or skeletal mesh (its LOD 0 source), or of one material slot of it. Empty Error on success.
FString LoadSurface(const FString& Path, const FString& Slot, FSurface& Out)
{
	UObject* Mesh = UEditorAssetLibrary::LoadAsset(Path);
	const FMeshDescription* Description = nullptr;
#if MCP_HAS_SKELETAL_MESH_DESCRIPTION_OUT
	FMeshDescription SkeletalDescription;
#endif
	if (const UStaticMesh* Static = Cast<UStaticMesh>(Mesh))
	{
		Description = McpHandlerUtils::MeshSource(Static);
	}
	else if (const USkeletalMesh* Skeletal = Cast<USkeletalMesh>(Mesh))
	{
#if MCP_HAS_SKELETAL_MESH_DESCRIPTION_OUT
		if (Skeletal->GetLODNum() > 0)
		{
			Skeletal->GetMeshDescription(0, SkeletalDescription);
			Description = &SkeletalDescription;
		}
#else
		Description = Skeletal->GetMeshDescription(0);
#endif
	}
	if (!Description)
	{
		return FString::Printf(TEXT("'%s' is not a static or skeletal mesh with source geometry."), *Path);
	}
	return Out.Build(*Description, Slot.IsEmpty() ? NAME_None : FName(*Slot)) ? FString()
		: FString::Printf(TEXT("'%s' has no triangles%s."), *Path, Slot.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(" in the material slot '%s'"), *Slot));
}

FLimits LimitsOf(const TSharedPtr<FJsonObject>& Payload)
{
	FLimits Limits;
	Limits.RootGapCm = FMath::Max(GetJsonNumberField(Payload, TEXT("rootToleranceCm"), Limits.RootGapCm), 0.01);
	return Limits;
}

// One group of strands, its guides generated from a share of them.
FHairDescription Describe(const FStrands& Strands, FName GroupName)
{
	FHairDescription Out;
	Out.InitializeStrands(Strands.Num());
	Out.InitializeVertices(Strands.Points.Num());
	int32 Vertex = 0;
	for (int32 Strand = 0; Strand < Strands.Num(); ++Strand)
	{
		SetHairStrandAttribute(Out, FStrandID(Strand), HairAttribute::Strand::VertexCount, Strands.Counts[Strand]);
		SetHairStrandAttribute(Out, FStrandID(Strand), HairAttribute::Strand::GroupID, 0);
		SetHairStrandAttribute(Out, FStrandID(Strand), HairAttribute::Strand::GroupName, GroupName);
		SetHairStrandAttribute(Out, FStrandID(Strand), HairAttribute::Strand::Guide, 0);
		for (int32 Point = 0; Point < Strands.Counts[Strand]; ++Point, ++Vertex)
		{
			SetHairVertexAttribute(Out, FVertexID(Vertex), HairAttribute::Vertex::Position, Strands.Points[Vertex]);
			SetHairVertexAttribute(Out, FVertexID(Vertex), HairAttribute::Vertex::Width, Strands.Radius[Vertex] * 2.f);
		}
	}
	return Out;
}
} // namespace

bool HandleVerifyGroom(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	const FString Path = GetJsonStringField(Payload, TEXT("groomPath"));
	const UGroomAsset* Groom = Cast<UGroomAsset>(UEditorAssetLibrary::LoadAsset(Path));
	if (!Groom)
	{
		Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("No groom asset at '%s'."), *Path), TEXT("ASSET_NOT_FOUND"));
		return true;
	}
	FSurface Surface;
	const FString MeshPath = GetJsonStringField(Payload, TEXT("meshPath"));
	if (!MeshPath.IsEmpty())
	{
		const FString Error = LoadSurface(MeshPath, GetJsonStringField(Payload, TEXT("materialSlot")), Surface);
		if (!Error.IsEmpty())
		{
			Bridge.SendAutomationError(Socket, RequestId, Error, TEXT("INVALID_ARGUMENT"));
			return true;
		}
	}
	const TSharedPtr<FJsonObject> Result = Verify(ReadGroups(*Groom), MeshPath.IsEmpty() ? nullptr : &Surface, LimitsOf(Payload));
	Result->SetStringField(TEXT("groomPath"), Groom->GetPathName());
	Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("%s: %d strands in %d groups; %s."), *Groom->GetName(),
		static_cast<int32>(Result->GetNumberField(TEXT("strands"))), static_cast<int32>(Result->GetNumberField(TEXT("groups"))), *Result->GetStringField(TEXT("verdict"))), Result);
	return true;
}

bool HandleMakeGroom(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	const FString MeshPath = GetJsonStringField(Payload, TEXT("meshPath"));
	FSurface Roots, Body;
	FString Error = LoadSurface(MeshPath, GetJsonStringField(Payload, TEXT("materialSlot")), Roots);
	Error = Error.IsEmpty() ? LoadSurface(MeshPath, FString(), Body) : Error;
	if (!Error.IsEmpty())
	{
		Bridge.SendAutomationError(Socket, RequestId, Error, TEXT("INVALID_ARGUMENT"));
		return true;
	}
	FGrowth Growth;
	Growth.Strands = FMath::Clamp(FMath::RoundToInt(GetJsonNumberField(Payload, TEXT("strands"), Growth.Strands)), 1, 200000);
	Growth.PointsPerStrand = FMath::Clamp(FMath::RoundToInt(GetJsonNumberField(Payload, TEXT("pointsPerStrand"), Growth.PointsPerStrand)), 2, 64);
	Growth.LengthCm = FMath::Clamp(GetJsonNumberField(Payload, TEXT("lengthCm"), Growth.LengthCm), 0.1, 500.0);
	Growth.LengthJitter = FMath::Clamp(GetJsonNumberField(Payload, TEXT("lengthJitter"), Growth.LengthJitter), 0.0, 0.9);
	Growth.Droop = FMath::Clamp(GetJsonNumberField(Payload, TEXT("droop"), Growth.Droop), 0.0, 1.0);
	Growth.CurlRadiusCm = FMath::Clamp(GetJsonNumberField(Payload, TEXT("curlRadiusCm"), 0.0), 0.0, 20.0);
	Growth.CurlTurns = FMath::Clamp(GetJsonNumberField(Payload, TEXT("curlTurns"), 0.0), 0.0, 50.0);
	Growth.RootWidthMm = FMath::Clamp(GetJsonNumberField(Payload, TEXT("rootWidthMm"), Growth.RootWidthMm), 0.001, 10.0);
	Growth.TipWidthMm = FMath::Clamp(GetJsonNumberField(Payload, TEXT("tipWidthMm"), Growth.TipWidthMm), 0.0, 10.0);
	Growth.Seed = FMath::RoundToInt(GetJsonNumberField(Payload, TEXT("seed"), 1.0));
	const FStrands Strands = Grow(Roots, &Body, Growth);

	FString PackageName = GetJsonStringField(Payload, TEXT("groomPath"));
	if (!FPackageName::IsValidLongPackageName(PackageName))
	{
		Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("'%s' is no asset path (/Game/...)."), *PackageName), TEXT("INVALID_ARGUMENT"));
		return true;
	}
	FString AssetName = FPackageName::GetShortName(PackageName);
	if (FPackageName::DoesPackageExist(PackageName) || FindPackage(nullptr, *PackageName))
	{
		FModuleManager::LoadModuleChecked<FAssetToolsModule>(TEXT("AssetTools")).Get().CreateUniqueAssetName(PackageName, TEXT(""), PackageName, AssetName);
	}
	FString NewError, NewCode;
	UGroomAsset* Groom = McpNewObjectInNewPackage<UGroomAsset>(PackageName, FName(*AssetName), NewError, NewCode);
	if (!Groom)
	{
		Bridge.SendAutomationError(Socket, RequestId, NewError, *NewCode);
		return true;
	}
	const FName GroupName(*GetJsonStringField(Payload, TEXT("groupName"), TEXT("Hair")));
	Groom->SetNumGroup(1);
	FHairInterpolationSettings& Interpolation = Groom->GetHairGroupsInterpolation()[0].InterpolationSettings;
	Interpolation.GuideType = EGroomGuideType::Generated;
	Interpolation.HairToGuideDensity = FMath::Clamp(GetJsonNumberField(Payload, TEXT("guideShare"), 0.1), 0.01, 1.0);
	Groom->GetHairGroupsPhysics()[0].SolverSettings.EnableSimulation = GetJsonBoolField(Payload, TEXT("simulate"), false);
	Groom->CommitHairDescription(Describe(Strands, GroupName), MCP_GROOM_DESCRIPTION_SOURCE);
	if (!Groom->CacheDerivedDatas())
	{
		Groom->ClearFlags(RF_Standalone);
		Bridge.SendAutomationError(Socket, RequestId, TEXT("The groom did not build from the grown strands."), TEXT("BUILD_FAILED"));
		return true;
	}
	FAssetRegistryModule::AssetCreated(Groom);
	Groom->MarkPackageDirty();
	const bool bSaved = McpSafeAssetSave(Groom);

	const TSharedPtr<FJsonObject> Result = Verify(ReadGroups(*Groom), &Body, LimitsOf(Payload));
	Result->SetStringField(TEXT("groomPath"), Groom->GetPathName());
	Result->SetNumberField(TEXT("surfaceAreaCm2"), FMath::RoundToDouble(Roots.Area()));
	Result->SetBoolField(TEXT("saved"), bSaved);
	Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Grew %d strands on %s into %s; %s."), Strands.Num(), *FPackageName::GetShortName(MeshPath), *AssetName,
		*Result->GetStringField(TEXT("verdict"))), Result);
	return true;
}
} // namespace McpGroom
#else
namespace McpGroom
{
static bool GroomNotBuilt(UEngineWireSubsystem& Bridge, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	Bridge.SendAutomationError(Socket, RequestId, TEXT("EngineWire was built without the Groom (HairStrands) plugin: enable it and rebuild."), TEXT("GROOM_NOT_BUILT"));
	return true;
}
bool HandleVerifyGroom(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>&, TSharedPtr<FMcpBridgeWebSocket> Socket) { return GroomNotBuilt(Bridge, RequestId, Socket); }
bool HandleMakeGroom(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>&, TSharedPtr<FMcpBridgeWebSocket> Socket) { return GroomNotBuilt(Bridge, RequestId, Socket); }
bool HandleBindGroom(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>&, TSharedPtr<FMcpBridgeWebSocket> Socket) { return GroomNotBuilt(Bridge, RequestId, Socket); }
} // namespace McpGroom
#endif
