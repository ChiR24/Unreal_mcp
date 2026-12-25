// Copyright (c) 2025 EngineWire Contributors

#include "Sculpt/McpSculptRequest.h"

#include "Dom/JsonObject.h"
#include "McpCharJson.h"

namespace McpSculpt
{
bool ReadPoint(const TSharedPtr<FJsonValue>& V, FVector3d& Out)
{
	const TSharedPtr<FJsonObject>* O = nullptr;
	const TArray<TSharedPtr<FJsonValue>>* A = nullptr;
	if (V.IsValid() && V->TryGetObject(O) && O)
	{
		Out = FVector3d::ZeroVector;
		const bool bHasX = (*O)->TryGetNumberField(TEXT("x"), Out.X);
		const bool bHasY = (*O)->TryGetNumberField(TEXT("y"), Out.Y);
		const bool bHasZ = (*O)->TryGetNumberField(TEXT("z"), Out.Z);
		return bHasX && bHasY && bHasZ;
	}
	if (V.IsValid() && V->TryGetArray(A) && A && A->Num() == 3)
	{
		Out = FVector3d((*A)[0]->AsNumber(), (*A)[1]->AsNumber(), (*A)[2]->AsNumber());
		return true;
	}
	return false;
}

bool ReadStrokes(const TSharedPtr<FJsonObject>& Payload, TArray<FStrokeSpec>& Out, FString& Why)
{
	const TArray<TSharedPtr<FJsonValue>>* List = nullptr;
	if (!Payload->TryGetArrayField(TEXT("strokes"), List) || !List) return true;
	if (List->Num() > 256)
	{
		Why = TEXT("strokes: at most 256");
		return false;
	}
	for (int32 S = 0; S < List->Num(); ++S)
	{
		const TSharedPtr<FJsonObject>* O = nullptr;
		if (!(*List)[S]->TryGetObject(O) || !O)
		{
			Why = FString::Printf(TEXT("strokes[%d] is not an object"), S);
			return false;
		}
		FStrokeSpec Spec;
		const FString Op = McpCharJson::String(*O, TEXT("op"), TEXT("add")).ToLower();
		if (Op == TEXT("add")) Spec.Stroke.Op = FStroke::EOp::Add;
		else if (Op == TEXT("carve")) Spec.Stroke.Op = FStroke::EOp::Carve;
		else if (Op == TEXT("inflate")) Spec.Stroke.Op = FStroke::EOp::Inflate;
		else if (Op == TEXT("paint")) Spec.Stroke.Op = FStroke::EOp::Paint;
		else
		{
			Why = FString::Printf(TEXT("strokes[%d].op '%s' is not add, carve, inflate or paint"), S, *Op);
			return false;
		}
		const TArray<TSharedPtr<FJsonValue>>* Points = nullptr;
		if (!(*O)->TryGetArrayField(TEXT("points"), Points) || !Points || Points->Num() == 0 || Points->Num() > 1024)
		{
			Why = FString::Printf(TEXT("strokes[%d].points: 1 to 1024 points {x, y, z}"), S);
			return false;
		}
		const TArray<TSharedPtr<FJsonValue>>* Radii = nullptr;
		(*O)->TryGetArrayField(TEXT("radii"), Radii);
		if (Radii && Radii->Num() != Points->Num())
		{
			Why = FString::Printf(TEXT("strokes[%d].radii has %d entries for %d points"), S, Radii->Num(), Points->Num());
			return false;
		}
		const double Radius = McpCharJson::Number(*O, TEXT("radius"), 10.0, 0.001, 1e5);
		for (int32 P = 0; P < Points->Num(); ++P)
		{
			FVector3d Point;
			if (!ReadPoint((*Points)[P], Point))
			{
				Why = FString::Printf(TEXT("strokes[%d].points[%d] is not {x, y, z}"), S, P);
				return false;
			}
			Spec.Stroke.Points.Add(Point);
			Spec.Stroke.Radii.Add(Radii ? FMath::Clamp((*Radii)[P]->AsNumber(), 0.001, 1e5) : Radius);
		}
		Spec.Stroke.Blend = McpCharJson::Number(*O, TEXT("blend"), 0.0, 0.0, 1e5);
		Spec.Stroke.Amount = McpCharJson::Number(*O, TEXT("amount"), 0.0, -1e5, 1e5);
		if (Spec.Stroke.Op == FStroke::EOp::Inflate && Spec.Stroke.Amount == 0.0)
		{
			Why = FString::Printf(TEXT("strokes[%d]: inflate needs a nonzero amount (cm the surface moves out, in when negative)"), S);
			return false;
		}
		Spec.Material = int32(McpCharJson::Number(*O, TEXT("material"), -1, -1, 63));
		if (Spec.Stroke.Op == FStroke::EOp::Paint && Spec.Material < 0)
		{
			Why = FString::Printf(TEXT("strokes[%d]: paint needs a material (the slot the surface inside it takes)"), S);
			return false;
		}
		Out.Add(MoveTemp(Spec));
	}
	return true;
}
} // namespace McpSculpt
