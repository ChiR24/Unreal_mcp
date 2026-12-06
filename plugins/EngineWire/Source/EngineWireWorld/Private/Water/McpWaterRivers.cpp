// Copyright (c) 2025 EngineWire Contributors
//
// build_environment generate_rivers: rivers where the landscape's own water would run. The ground's heights go through
// the drainage erode_landscape uses (McpTerrainErosion: depressions filled by Priority-Flood, each cell to its
// steepest lower neighbour, the area draining through every cell); each channel whose catchment passes the threshold
// becomes a Water plugin river along its course, wide and deep by the area it drains (the downstream hydraulic geometry
// of Leopold and Maddock 1953: width grows as discharge^0.5 and depth as discharge^0.4, catchment standing in for
// discharge). The landscape is only read. The new rivers are then judged by verify_water and the reply carries it.

#include "Water/McpWaterVerify.h"

#include "Components/SplineComponent.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Domains/Landscape/Erosion/McpTerrainErosion.h"
#include "Domains/Landscape/McpLandscapeLookup.h"
#include "Editor.h"
#include "EngineUtils.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/BridgeHelpers/Responses/McpResponseVerify.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsResponses.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsTransforms.h"
#include "Foundation/Reflection/McpReflectRead.h"
#include "Landscape.h"
#include "LandscapeEdit.h"
#include "LandscapeInfo.h"
#include "Math/InterpCurve.h"
#include "ScopedTransaction.h"

namespace McpEnvironmentHandlers
{
ENGINEWIRE_API void McpApplyWaterBodyDefaults(AActor* WaterActor, TSharedPtr<FJsonObject> Resp);
ENGINEWIRE_API TArray<FString> McpMissingWaterBrushContent(UWorld* World);
ENGINEWIRE_API FString McpMissingWaterBodyMesh(const FString& ClassPath);
ENGINEWIRE_API TArray<AActor*> McpWaterBrushManagers(UWorld* World);
ENGINEWIRE_API void McpKeepWaterOffLandscape(AActor& WaterActor, const TArray<AActor*>& Before, const TArray<FString>& Missing, TSharedPtr<FJsonObject> Resp);
}

namespace McpWaterVerify
{
namespace
{
constexpr int64 RiverMaxCells = 4194304;

// Sets every point of a metadata curve (RiverWidth, Depth) to the values given, one per spline point.
void SetCurve(UObject* Metadata, FName Name, const TArray<double>& Values)
{
	FProperty* Field = Metadata ? McpReflect::Field(Metadata->GetClass(), Name) : nullptr;
	FStructProperty* Struct = CastField<FStructProperty>(Field);
	if (!Struct || Struct->Struct != McpReflect::CoreStruct<FInterpCurveFloat>())
	{
		return;
	}
	FInterpCurveFloat& Curve = *Struct->ContainerPtrToValuePtr<FInterpCurveFloat>(Metadata);
	Curve.Points.SetNum(Values.Num());
	for (int32 I = 0; I < Values.Num(); ++I)
	{
		Curve.Points[I] = FInterpCurvePoint<float>(static_cast<float>(I), static_cast<float>(Values[I]), 0.f, 0.f, CIM_CurveAuto);
	}
	Curve.AutoSetTangents();
}
} // namespace

bool HandleGenerateRivers(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
	TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	ULandscapeInfo* Info = nullptr;
	ALandscape* Landscape = McpLandscapeHandlers::ResolveLandscapeOrReply(Bridge, RequestId, Payload, Socket, &Info);
	if (!Landscape)
	{
		return true;
	}
	UClass* RiverClass = McpReflect::FindClass(TEXT("/Script/Water.WaterBodyRiver"));
	UWorld* World = Landscape->GetWorld();
	int32 MinX = 0, MinY = 0, MaxX = 0, MaxY = 0;
	const FVector Scale = Landscape->GetActorScale3D();
	if (!RiverClass || !Info->GetLandscapeExtent(MinX, MinY, MaxX, MaxY) || Scale.Z <= 0.0)
	{
		Bridge.SendAutomationError(Socket, RequestId, RiverClass ? TEXT("The landscape has no components, or a Z scale of 0 or below.") : TEXT("The Water plugin's river class is not loaded."),
			RiverClass ? TEXT("INVALID_LANDSCAPE") : TEXT("WATER_PLUGIN_NOT_ENABLED"));
		return true;
	}
	// A river builds its surface from the Water plugin's river mesh and asserts without it, ending the editor: the same
	// refusal create_water_body gives. Without the brush's content the rivers stay off the landscape (they would render
	// into it with that content missing, which crashes the render thread on 5.0).
	const FString MissingMesh = McpEnvironmentHandlers::McpMissingWaterBodyMesh(TEXT("/Script/Water.WaterBodyRiver"));
	if (!MissingMesh.IsEmpty())
	{
		Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("No river was made: the engine install lacks %s, which a river builds its surface from (the engine asserts without it). Install the Water plugin's content."), *MissingMesh),
			TEXT("WATER_CONTENT_MISSING"));
		return true;
	}
	const TArray<FString> MissingBrush = McpEnvironmentHandlers::McpMissingWaterBrushContent(World);
	const TArray<AActor*> BrushesBefore = McpEnvironmentHandlers::McpWaterBrushManagers(World);
	const int32 W = MaxX - MinX + 1, H = MaxY - MinY + 1;
	if (static_cast<int64>(W) * H > RiverMaxCells)
	{
		Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("The landscape has %lld vertices; rivers are traced over at most %lld."), static_cast<int64>(W) * H, RiverMaxCells), TEXT("INVALID_ARGUMENT"));
		return true;
	}
	TArray<uint16> Raw;
	Raw.SetNumZeroed(W * H);
	{
		FLandscapeEditDataInterface Read(Info);
		Read.GetHeightData(MinX, MinY, MaxX, MaxY, Raw.GetData(), 0);
	}
	McpTerrainErosion::FGrid Grid;
	Grid.Width = W;
	Grid.Height = H;
	Grid.CellX = FMath::Abs(Scale.X);
	Grid.CellY = FMath::Abs(Scale.Y);
	Grid.Heights.SetNumUninitialized(W * H);
	for (int32 Index = 0; Index < W * H; ++Index)
	{
		Grid.Heights[Index] = (static_cast<double>(Raw[Index]) - 32768.0) / 128.0 * Scale.Z;
	}
	McpTerrainErosion::Fill(Grid);
	const double CellArea = Grid.CellX * Grid.CellY;
	double AreaM2 = GetJsonNumberField(Payload, TEXT("catchmentM2"), 0.0);
	AreaM2 = AreaM2 > 0.0 ? AreaM2 : 0.02 * W * H * CellArea / 10000.0;
	const int32 MaxRivers = FMath::Clamp(GetJsonIntField(Payload, TEXT("maxRivers"), 3), 1, 20);
	const double WidthScale = FMath::Clamp(GetJsonNumberField(Payload, TEXT("widthScale"), 0.5), 0.01, 100.0);
	const double DepthScale = FMath::Clamp(GetJsonNumberField(Payload, TEXT("depthScale"), 0.5), 0.01, 100.0);
	const double SurfaceOffset = GetJsonNumberField(Payload, TEXT("surfaceOffsetCm"), 10.0);
	const TArray<McpTerrainErosion::FRiver> Rivers = McpTerrainErosion::Rivers(Grid, McpTerrainErosion::Flow(Grid), AreaM2 * 10000.0, MaxRivers,
		FMath::Max(1.0, 0.5 * FMath::Abs(SurfaceOffset)));  // the surface drawn through the points stays above the course
	if (Rivers.Num() == 0)
	{
		Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("No channel on '%s' drains %.0f m2 or more; lower catchmentM2."), *Landscape->GetActorLabel(), AreaM2), TEXT("NO_RIVERS"));
		return true;
	}
	const FTransform ToWorld = Landscape->GetActorTransform();
	const FScopedTransaction Transaction(NSLOCTEXT("EngineWire", "GenerateRivers", "Generate Rivers"));
	TArray<TSharedPtr<FJsonValue>> Made;
	FOptions Options;
	// A rerun adds rivers beside the earlier ones: each takes the next River_N no actor in the level is labelled yet.
	TSet<FString> Labels;
	for (TActorIterator<AActor> It(World); It; ++It)
	{
		Labels.Add((*It)->GetActorLabel());
	}
	int32 Next = 1;
	for (const McpTerrainErosion::FRiver& River : Rivers)
	{
		if (River.Points.Num() < 2)
		{
			continue;
		}
		// The channel's points on the filled surface, so the course never climbs, a little above the ground it runs on.
		TArray<FVector> Points;
		for (const FVector& Point : River.Points)
		{
			Points.Add(ToWorld.TransformPosition(FVector(MinX + Point.X, MinY + Point.Y, (Point.Z + SurfaceOffset) / Scale.Z)));
		}
		const double Catchment = River.CatchmentM2;
		// Downstream points drain more: catchment grows roughly with distance along the channel (Hack's law, L ~ A^0.6),
		// so the share at a point is its distance from the source over the whole length, to the 1 / 0.6.
		TArray<double> Along = {0.0};
		for (int32 I = 1; I < Points.Num(); ++I)
		{
			Along.Add(Along.Last() + FVector::Dist2D(Points[I - 1], Points[I]));
		}
		TArray<double> Widths, Depths;
		for (int32 I = 0; I < Points.Num(); ++I)
		{
			const double Share = FMath::Pow(FMath::Max(0.05, Along[I] / FMath::Max(1.0, Along.Last())), 1.0 / 0.6);
			const double A = FMath::Max(1.0, Catchment * Share);
			Widths.Add(FMath::Clamp(WidthScale * FMath::Sqrt(A), 100.0, 20000.0));
			Depths.Add(FMath::Clamp(DepthScale * FMath::Pow(A, 0.4), 30.0, 5000.0));
		}
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		AActor* Actor = World->SpawnActor<AActor>(RiverClass, FTransform(Points[0]), Params);
		USplineComponent* Spline = Actor ? Actor->FindComponentByClass<USplineComponent>() : nullptr;
		if (!Spline)
		{
			continue;
		}
		while (Labels.Contains(FString::Printf(TEXT("River_%d"), Next)))
		{
			++Next;
		}
		Labels.Add(FString::Printf(TEXT("River_%d"), Next));
		Actor->SetActorLabel(FString::Printf(TEXT("River_%d"), Next));
		Spline->Modify();
		Spline->ClearSplinePoints(false);
		for (int32 I = 0; I < Points.Num(); ++I)
		{
			Spline->AddSplinePoint(Points[I], ESplineCoordinateSpace::World, false);
			// Clamped tangents never overshoot the points' heights, so the surface does not rise between two points
			// that fall (an unclamped curve does, and then the river flows uphill there).
			Spline->SetSplinePointType(I, ESplinePointType::CurveClamped, false);
		}
		Spline->UpdateSpline();
		McpWater::FScene One;
		McpWater::Read(World, One);
		const McpWater::FBody* Body = One.Bodies.FindByPredicate([Actor](const McpWater::FBody& Each) { return Each.Actor == Actor; });
		if (Body && Body->Metadata)
		{
			Body->Metadata->Modify();
			SetCurve(Body->Metadata, TEXT("RiverWidth"), Widths);
			SetCurve(Body->Metadata, TEXT("Depth"), Depths);
		}
		McpReflect::Call(Spline, TEXT("K2_SynchronizeAndBroadcastDataChange"));
		const TSharedPtr<FJsonObject> Defaults = MakeShared<FJsonObject>();
		McpEnvironmentHandlers::McpApplyWaterBodyDefaults(Actor, Defaults);
		Actor->PostEditChange();
		Options.Only.Add(Actor);
		const TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
		if (!MissingBrush.IsEmpty())
		{
			McpEnvironmentHandlers::McpKeepWaterOffLandscape(*Actor, BrushesBefore, MissingBrush, Entry);
		}
		Entry->SetStringField(TEXT("actor"), McpActorRef(Actor));
		Entry->SetNumberField(TEXT("points"), Points.Num());
		Entry->SetNumberField(TEXT("catchmentM2"), McpRoundTo(Catchment, 1.0));
		Entry->SetNumberField(TEXT("lengthM"), McpRoundTo(River.LengthCm / 100.0, 10.0));
		Entry->SetNumberField(TEXT("mouthWidthCm"), McpRoundTo(Widths.Last(), 1.0));
		Entry->SetNumberField(TEXT("mouthDepthCm"), McpRoundTo(Depths.Last(), 1.0));
		Made.Add(MakeShared<FJsonValueObject>(Entry));
	}
	McpWater::FScene Scene;
	McpWater::Read(World, Scene);
	const FVerdict Verdict = Judge(World, Scene, Options);
	const TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
	Result->SetArrayField(TEXT("rivers"), Made);
	Result->SetNumberField(TEXT("catchmentM2"), McpRoundTo(AreaM2, 1.0));
	const TSharedPtr<FJsonObject> Proof = MakeShared<FJsonObject>();
	Proof->SetStringField(TEXT("verdict"), Verdict.Problems ? TEXT("problems") : TEXT("ok"));
	Proof->SetNumberField(TEXT("problems"), Verdict.Problems);
	Proof->SetArrayField(TEXT("bodies"), Verdict.Bodies);
	Result->SetObjectField(TEXT("verification"), Proof);
	const FString Message = FString::Printf(TEXT("Made %d river(s) on '%s' where its drainage runs (catchment %.0f m2 or more); verify_water: %s."), Made.Num(),
		*Landscape->GetActorLabel(), AreaM2, Verdict.Problems ? *FString::Printf(TEXT("%d problem(s), %s"), Verdict.Problems, *FString::Join(Verdict.Summary, TEXT(", "))) : TEXT("no problems"));
	Bridge.SendAutomationResponse(Socket, RequestId, true, Message, Result);
	return true;
}
} // namespace McpWaterVerify
