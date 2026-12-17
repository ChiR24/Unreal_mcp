// Copyright (c) 2025 EngineWire Contributors
//
// The views allocate_budgets judges what a use wants from (McpBudgetAllocate.h): where the level is seen from, and what
// a surface needs as they see it. A texture surface needs, triangle by triangle, the texels a metre the pixels of the
// nearest view whose frustum holds it resolve at its distance (more is minified away by the GPU's mip choice); a mesh
// needs the LOD the engine itself would pick for it in each view, from its bounds' screen size against the mesh's LOD
// screen sizes and the scalability LOD distance scale (ComputeBoundsScreenSize, as ComputeStaticMeshLOD does). What
// each view sees of a surface is traced in McpBudgetAllocateSight.

#include "Domains/Performance/Allocate/McpBudgetAllocate.h"

#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Domains/Inspect/View/McpInspectViewIds.h"
#include "Editor.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerStart.h"
#include "LevelEditorViewport.h"
#include "Misc/ScopeExit.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"

namespace McpBudgetAllocate
{
namespace
{
constexpr double EyeHeightCm = 64; // a pawn's eye above its start (APawn::BaseEyeHeight's default)

FView MakeView(const FString& Name, const FVector& Origin, const FRotator& Rotation, double FovDegrees, double Width, double Height)
{
	FView View;
	View.Name = Name;
	View.Origin = Origin;
	View.Rotation = Rotation;
	View.FovDegrees = FMath::Clamp(FovDegrees, 5.0, 170.0);
	const double Half = FMath::DegreesToRadians(FMath::Clamp(FovDegrees, 5.0, 170.0)) * 0.5;
	Width = FMath::Max(Width, 16.0);
	Height = FMath::Max(Height, 16.0);
	View.Size = FIntPoint(int32(Width), int32(Height));
	View.Proj = FReversedZPerspectiveMatrix(Half, Width, Height, 10.0);
	// Unreal's x forward, z up to the projection's z forward, y up (as FViewMatrices does).
	const FMatrix Axes(FPlane(0, 0, 1, 0), FPlane(1, 0, 0, 0), FPlane(0, 1, 0, 0), FPlane(0, 0, 0, 1));
	const FMatrix ViewMatrix = FTranslationMatrix(-Origin) * FInverseRotationMatrix(Rotation) * Axes;
	GetViewFrustumBounds(View.Frustum, ViewMatrix * View.Proj, true);
	View.PixelsAtMetre = 0.5 * Width / FMath::Tan(Half);
	return View;
}

bool ReadTriple(const TSharedPtr<FJsonObject>& Json, const TCHAR* Key, FVector& Out)
{
	const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
	if (!Json->TryGetArrayField(Key, Values) || Values->Num() != 3)
	{
		return false;
	}
	Out = FVector((*Values)[0]->AsNumber(), (*Values)[1]->AsNumber(), (*Values)[2]->AsNumber());
	return true;
}

bool ViewportView(TArray<FView>& Out)
{
	FLevelEditorViewportClient* Client = McpHandlerUtils::GetLevelEditingViewportClient();
	if (!Client || !Client->IsPerspective() || !Client->Viewport)
	{
		return false;
	}
	const FIntPoint Size = Client->Viewport->GetSizeXY();
	Out.Add(MakeView(TEXT("viewport"), Client->GetViewLocation(), Client->GetViewRotation(), Client->ViewFOV, Size.X, Size.Y));
	return true;
}
} // namespace

bool GatherViews(UWorld* World, const TSharedPtr<FJsonObject>& Payload, FSight& Sight, FString& OutSource, FString& OutError)
{
	TArray<FView>& Out = Sight.Views;
	// A trace budget over the level: a few million rays at most, however many components the views must judge.
	int32 Components = 0;
	for (TActorIterator<AActor> It(World); It; ++It)
	{
		TInlineComponentArray<UStaticMeshComponent*> Meshes(*It);
		Components += Meshes.Num();
	}
	ON_SCOPE_EXIT { Sight.MostTraced = FMath::Clamp(2000000 / FMath::Max(1, Components * FMath::Max(1, Out.Num())), 8, 512); };
	const TArray<TSharedPtr<FJsonValue>>* Given = nullptr;
	if (Payload->TryGetArrayField(TEXT("views"), Given))
	{
		OutSource = TEXT("request");
		for (int32 At = 0; At < Given->Num(); ++At)
		{
			const TSharedPtr<FJsonValue>& Value = (*Given)[At];
			if (Value->Type == EJson::String && Value->AsString() == TEXT("viewport"))
			{
				if (!ViewportView(Out))
				{
					OutError = TEXT("views: \"viewport\" needs a perspective level viewport.");
					return false;
				}
				continue;
			}
			const TSharedPtr<FJsonObject> Json = Value->Type == EJson::Object ? Value->AsObject() : nullptr;
			FVector Location, Rotation = FVector::ZeroVector;
			if (!Json || !ReadTriple(Json, TEXT("location"), Location) || (Json->HasField(TEXT("rotation")) && !ReadTriple(Json, TEXT("rotation"), Rotation)))
			{
				OutError = FString::Printf(TEXT("views[%d]: an object with location [x, y, z] (cm) and optionally rotation [pitch, yaw, roll], fov, width, height, name; or \"viewport\"."), At);
				return false;
			}
			double Fov = 90.0, Width = 1920.0, Height = 1080.0;
			FString Name = FString::Printf(TEXT("view %d"), At);
			Json->TryGetNumberField(TEXT("fov"), Fov);
			Json->TryGetNumberField(TEXT("width"), Width);
			Json->TryGetNumberField(TEXT("height"), Height);
			Json->TryGetStringField(TEXT("name"), Name);
			Out.Add(MakeView(Name, Location, FRotator(Rotation.X, Rotation.Y, Rotation.Z), Fov, Width, Height));
		}
		return true;
	}
	// The level's own: what its cameras frame, and all round from each player start at eye height.
	OutSource = TEXT("level");
	for (TActorIterator<ACameraActor> It(World); It; ++It)
	{
		const UCameraComponent* Camera = It->GetCameraComponent();
		if (Camera)
		{
			const double Aspect = FMath::Max(0.1, double(Camera->AspectRatio));
			Out.Add(MakeView(It->GetActorLabel(), Camera->GetComponentLocation(), Camera->GetComponentRotation(), Camera->FieldOfView, 1920.0, 1920.0 / Aspect));
		}
	}
	for (TActorIterator<APlayerStart> It(World); It; ++It)
	{
		for (int32 Quarter = 0; Quarter < 4; ++Quarter)
		{
			const FRotator Facing(0.0, It->GetActorRotation().Yaw + 90.0 * Quarter, 0.0);
			const FVector Eye = It->GetActorLocation() + FVector(0, 0, EyeHeightCm);
			Out.Add(MakeView(FString::Printf(TEXT("%s +%d"), *It->GetActorLabel(), 90 * Quarter), Eye, Facing, 90.0, 1920.0, 1080.0));
		}
	}
	return true;
}

TArray<float> CaptureLuminance(UWorld* World, const FView& View, int32& Captures)
{
	++Captures;
	const TArray<FLinearColor> Pixels = McpInspectHandlers::McpCapturePass(World, View.Origin, View.Rotation, float(View.FovDegrees), View.Size, SCS_FinalColorLDR);
	TArray<float> Out;
	Out.Reserve(Pixels.Num());
	for (const FLinearColor& Pixel : Pixels)
	{
		Out.Add(255.f * FMath::Clamp(0.2126f * Pixel.R + 0.7152f * Pixel.G + 0.0722f * Pixel.B, 0.f, 1.f));
	}
	return Out;
}

double LuminanceError(const TArray<float>& A, const TArray<float>& B)
{
	double Sum = 0.0;
	for (int32 At = 0; At < A.Num() && At < B.Num(); ++At)
	{
		Sum += FMath::Square(double(A[At]) - B[At]);
	}
	return Sum;
}
} // namespace McpBudgetAllocate
