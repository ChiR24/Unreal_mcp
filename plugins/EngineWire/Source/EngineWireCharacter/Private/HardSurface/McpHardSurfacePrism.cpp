// Copyright (c) 2025 EngineWire Contributors
// Extruded profiles as meshes, and the check a subdivision cage must pass.

#include "HardSurface/McpHardSurfaceBuilder.h"

#include "Algo/Reverse.h"

namespace McpHardSurface
{
McpSpatial::FMesh MakePrism(const TArray<FVector2d>& ProfileIn, double Height, FString& OutError)
{
	TArray<FVector2d> Profile = ProfileIn;
	double Area2 = 0.0;
	for (int32 I = 0; I < Profile.Num(); ++I)
	{
		const FVector2d& A = Profile[I];
		const FVector2d& B = Profile[(I + 1) % Profile.Num()];
		Area2 += A.X * B.Y - B.X * A.Y;
	}
	if (FMath::Abs(Area2) < 1e-9)
	{
		OutError = TEXT("the profile encloses no area");
		return McpSpatial::FMesh();
	}
	if (Area2 < 0.0) Algo::Reverse(Profile);
	// Ear clipping of the simple polygon (counter-clockwise now).
	TArray<int32> Remaining;
	for (int32 I = 0; I < Profile.Num(); ++I) Remaining.Add(I);
	TArray<FIntVector> Ears;
	auto Cross = [](const FVector2d& O, const FVector2d& A, const FVector2d& B) { return (A.X - O.X) * (B.Y - O.Y) - (A.Y - O.Y) * (B.X - O.X); };
	int32 Guard = 0;
	while (Remaining.Num() > 3 && Guard++ < 100000)
	{
		bool bClipped = false;
		for (int32 I = 0; I < Remaining.Num(); ++I)
		{
			const int32 P = Remaining[(I + Remaining.Num() - 1) % Remaining.Num()], C = Remaining[I], N = Remaining[(I + 1) % Remaining.Num()];
			if (Cross(Profile[P], Profile[C], Profile[N]) <= 1e-12) continue; // reflex or straight
			bool bEmpty = true;
			for (int32 Q : Remaining)
			{
				if (Q == P || Q == C || Q == N) continue;
				const FVector2d& X = Profile[Q];
				if (Cross(Profile[P], Profile[C], X) >= 0.0 && Cross(Profile[C], Profile[N], X) >= 0.0 && Cross(Profile[N], Profile[P], X) >= 0.0)
				{
					bEmpty = false;
					break;
				}
			}
			if (!bEmpty) continue;
			Ears.Add(FIntVector(P, C, N));
			Remaining.RemoveAt(I);
			bClipped = true;
			break;
		}
		if (!bClipped)
		{
			OutError = TEXT("the profile crosses itself (no ear left to clip)");
			return McpSpatial::FMesh();
		}
	}
	Ears.Add(FIntVector(Remaining[0], Remaining[1], Remaining[2]));
	const double H = Height * 0.5;
	FHsBuilder Build;
	TArray<int32> Bottom, Top;
	for (const FVector2d& V : Profile)
	{
		Bottom.Add(Build.Vertex(FVector3d(V.X, V.Y, -H)));
		Top.Add(Build.Vertex(FVector3d(V.X, V.Y, H)));
	}
	for (const FIntVector& E : Ears)
	{
		Build.Tri(Top[E.X], Top[E.Y], Top[E.Z]);
		Build.Tri(Bottom[E.Z], Bottom[E.Y], Bottom[E.X]);
	}
	for (int32 I = 0; I < Profile.Num(); ++I)
	{
		const int32 J = (I + 1) % Profile.Num();
		Build.Quad(Bottom[I], Bottom[J], Top[J], Top[I]);
	}
	return Build.Finish();
}

bool CheckCage(const FCage& Cage, FString& OutProblem)
{
	TMap<TPair<int32, int32>, int32> Directed;
	for (int32 F = 0; F < Cage.Faces.Num(); ++F)
	{
		const TArray<int32>& Face = Cage.Faces[F];
		if (Face.Num() < 3)
		{
			OutProblem = FString::Printf(TEXT("face %d has fewer than three corners"), F);
			return false;
		}
		for (int32 I = 0; I < Face.Num(); ++I)
		{
			const int32 A = Face[I], B = Face[(I + 1) % Face.Num()];
			if (!Cage.Vertices.IsValidIndex(A))
			{
				OutProblem = FString::Printf(TEXT("face %d names vertex %d, past the %d given"), F, A, Cage.Vertices.Num());
				return false;
			}
			if (A == B)
			{
				OutProblem = FString::Printf(TEXT("face %d repeats vertex %d"), F, A);
				return false;
			}
			if (++Directed.FindOrAdd(TPair<int32, int32>(A, B)) > 1)
			{
				OutProblem = FString::Printf(TEXT("edge %d-%d runs the same way in two faces: a face is turned the wrong way, or three faces share it"), A, B);
				return false;
			}
		}
	}
	for (const TPair<TPair<int32, int32>, int32>& Edge : Directed)
	{
		if (!Directed.Contains(TPair<int32, int32>(Edge.Key.Value, Edge.Key.Key)))
		{
			OutProblem = FString::Printf(TEXT("edge %d-%d borders only one face: the cage is open there"), Edge.Key.Key, Edge.Key.Value);
			return false;
		}
	}
	return true;
}
} // namespace McpHardSurface
