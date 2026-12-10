// Copyright (c) 2025 EngineWire Contributors

#include "Rig/McpRigVerify.h"

#if MCP_HAS_RIGLOGIC
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Rig/McpRigProve.h"

namespace McpRig
{
namespace
{
/** A target (eye or teeth) as posed: its triangles bucketed in a uniform spatial hash of cell Cell. */
struct FTarget
{
	int32 Mesh = INDEX_NONE;
	TArray<FVector3d> Points;
	TMap<FIntVector, TArray<int32>> Cells;
	double Cell = 1.0;

	FIntVector Key(const FVector3d& P) const { return FIntVector(FMath::FloorToInt32(P.X / Cell), FMath::FloorToInt32(P.Y / Cell), FMath::FloorToInt32(P.Z / Cell)); }

	void Build(const FMesh& M)
	{
		Cells.Reset();
		for (int32 T = 0; T < M.Triangles.Num(); ++T)
		{
			const FIntVector& C = M.Triangles[T];
			const FBox3d Box(TArray<FVector3d>{Points[C.X], Points[C.Y], Points[C.Z]});
			const FIntVector Lo = Key(Box.Min), Hi = Key(Box.Max);
			for (int32 X = Lo.X; X <= Hi.X; ++X)
				for (int32 Y = Lo.Y; Y <= Hi.Y; ++Y)
					for (int32 Z = Lo.Z; Z <= Hi.Z; ++Z) Cells.FindOrAdd(FIntVector(X, Y, Z)).Add(T);
		}
	}

	/** Signed distance to the nearest triangle within two cells: negative inside, by the face normal there (summed
	 *  over the triangles tied at that distance, the pseudo-normal of an edge or corner), the faces wound outward as
	 *  a DNA read in its source space winds them (counter-clockwise; the teeth are open shells, so their winding,
	 *  not a signed volume, says which side is inside). False with none near. */
	bool Signed(const FMesh& M, const FVector3d& P, double& Out, FVector3d* OutNear = nullptr) const
	{
		const FIntVector K = Key(P);
		double Best = TNumericLimits<double>::Max();
		FVector3d Near = P, Normal = FVector3d::ZeroVector;
		TArray<int32, TInlineAllocator<16>> Tied;
		for (int32 X = -2; X <= 2; ++X)
			for (int32 Y = -2; Y <= 2; ++Y)
				for (int32 Z = -2; Z <= 2; ++Z)
					if (const TArray<int32>* List = Cells.Find(K + FIntVector(X, Y, Z)))
						for (const int32 T : *List)
						{
							const FIntVector& C = M.Triangles[T];
							const FVector3d Q = FMath::ClosestPointOnTriangleToPoint(P, Points[C.X], Points[C.Y], Points[C.Z]);
							const double D = FVector3d::Distance(P, Q);
							if (D < Best - 1e-7)
							{
								Best = D;
								Near = Q;
								Tied.Reset();
							}
							if (D <= Best + 1e-7) Tied.AddUnique(T);
						}
		if (Tied.Num() == 0 || Best > 2.0 * Cell) return false;
		if (OutNear) *OutNear = Near;
		for (const int32 T : Tied)
		{
			const FIntVector& C = M.Triangles[T];
			Normal += ((Points[C.Y] - Points[C.X]) ^ (Points[C.Z] - Points[C.X])).GetSafeNormal();
		}
		Out = Best * (((P - Near) | Normal) < 0.0 ? -1.0 : 1.0);
		return true;
	}
};

bool Named(const FString& Name, const TArray<FString>& Given, const TCHAR* Default)
{
	return Given.Num() ? Given.Contains(Name) : Name.Contains(Default, ESearchCase::IgnoreCase);
}

struct FZone
{
	FString Name;
	TArray<int32> Targets;
	/** Skin vertices in the zone, the target each is nearest at rest and its depth there. */
	TArray<int32> Vertices, Against;
	TArray<double> RestDepth;
	double Worst = 0.0;
	FString WorstAt;
	int32 FailedSamples = 0, FailedExpressions = 0, InsideAtRest = 0;
	TSet<int32> FailedVertices;
	/** The single expressions that fail, by their deepest excess. */
	TArray<TPair<double, FString>> Expressions;
};

void Pose(const FEval& Eval, const FMesh& M, const TArray<FTransform>& Skinning, const TArray<FVector3f>& Shaped, TArray<FVector3d>& Out, const TArray<int32>* Only = nullptr)
{
	Out.SetNum(M.Positions.Num());
	if (Only)
		for (const int32 V : *Only) Out[V] = Deform(M, V, Skinning, Shaped);
	else
		for (int32 V = 0; V < M.Positions.Num(); ++V) Out[V] = Deform(M, V, Skinning, Shaped);
}
} // namespace

int32 CheckContact(FEval& Eval, const TArray<FString>& GuiNames, const FGeometry& Geometry, int32 Lod, const TArray<FString>& Skin, const TArray<FString>& Eyes, const TArray<FString>& Teeth,
	double ZoneRadius, double Tolerance, int32 Random, int32 Seed, const TArray<TArray<float>>& Frames, FJsonObject& Rules, FJsonObject& Report)
{
	int32 SkinMesh = INDEX_NONE;
	TArray<FTarget> Targets;
	FZone Zones[2] = {{TEXT("eyelidContact")}, {TEXT("lipContact")}};
	if (Geometry.LodMeshes.IsValidIndex(Lod))
		for (const int32 M : Geometry.LodMeshes[Lod])
		{
			const FString& Name = Geometry.Meshes[M].Name;
			if (SkinMesh == INDEX_NONE && Named(Name, Skin, TEXT("head"))) SkinMesh = M;
			const int32 Zone = Named(Name, Eyes, TEXT("eyeLeft")) || (!Eyes.Num() && Name.Contains(TEXT("eyeRight"), ESearchCase::IgnoreCase)) ? 0 : Named(Name, Teeth, TEXT("teeth")) ? 1 : INDEX_NONE;
			if (Zone == INDEX_NONE) continue;
			FTarget& T = Targets.AddDefaulted_GetRef();
			T.Mesh = M;
			T.Cell = FMath::Max(ZoneRadius, 0.05);
			Zones[Zone].Targets.Add(Targets.Num() - 1);
		}
	Eval.SetLOD(Lod);
	TArray<float> Gui;
	Gui.Init(0.f, Eval.GuiControls());
	TArray<FTransform> World, Skinning;
	TArray<FVector3f> Shaped;
	TArray<FVector3d> SkinPoints;
	auto PoseAll = [&]()
	{
		Eval.World(World);
		SkinningTransforms(Eval, World, Skinning);
		for (FTarget& T : Targets)
		{
			const FMesh& M = Geometry.Meshes[T.Mesh];
			Shape(M, Eval.BlendShapes(), Shaped);
			Pose(Eval, M, Skinning, Shaped, T.Points);
			T.Build(M);
		}
		Shape(Geometry.Meshes[SkinMesh], Eval.BlendShapes(), Shaped);
	};
	TArray<TSharedPtr<FJsonValue>> Rows;
	if (SkinMesh == INDEX_NONE || Targets.Num() == 0)
	{
		for (const FZone& Z : Zones)
			Rules.SetObjectField(Z.Name, RuleRow(0, 0, TEXT("not checked: the DNA has no skin mesh with an eye or teeth mesh at this LOD")));
		return 0;
	}
	const FMesh& SkinM = Geometry.Meshes[SkinMesh];
	Eval.RunGui(Gui);
	PoseAll();
	// The zones at rest: skin vertices within ZoneRadius of a target, with the depth they rest at.
	TArray<int32> Every;
	for (int32 V = 0; V < SkinM.Positions.Num(); ++V) Every.Add(V);
	Pose(Eval, SkinM, Skinning, Shaped, SkinPoints, &Every);
	for (FZone& Z : Zones)
		for (int32 V = 0; V < SkinPoints.Num(); ++V)
			for (const int32 T : Z.Targets)
			{
				double D = 0.0;
				FVector3d Near;
				// The zone: near the target and in front of it (+Z, the front of a DNA in its source space), where the
				// lids lie over the eyeball and the lips over the teeth, not the socket or the mouth behind them.
				if (!Targets[T].Signed(Geometry.Meshes[Targets[T].Mesh], SkinPoints[V], D, &Near) || FMath::Abs(D) > ZoneRadius || SkinPoints[V].Z <= Near.Z) continue;
				Z.Vertices.Add(V);
				Z.Against.Add(T);
				Z.RestDepth.Add(FMath::Max(0.0, -D));
				Z.InsideAtRest += D < 0.0 ? 1 : 0;
				break;
			}
	TArray<int32> ZoneVerts;
	for (const FZone& Z : Zones) ZoneVerts.Append(Z.Vertices);
	// The poses: every expression end, then sparse random settings.
	TArray<FExpression> Poses = Expressions(Eval);
	const int32 Ends = Poses.Num();
	TArray<FVector2f> Ranges;
	Eval.GuiRanges(Ranges);
	FRandomStream Rng(Seed);
	const int32 Total = Ends + Random + Frames.Num();
	auto Where = [&](int32 S)
	{
		return S < Ends ? FString::Printf(TEXT("%s=%g"), GuiNames.IsValidIndex(Poses[S].Control) ? *GuiNames[Poses[S].Control] : TEXT("?"), Poses[S].Value)
			 : S < Ends + Random ? FString::Printf(TEXT("random setting %d"), S - Ends)
								 : FString::Printf(TEXT("performance frame %d"), S - Ends - Random);
	};
	for (int32 S = 0; S < Total; ++S)
	{
		if (S < Ends + Random)
		{
			Gui.Init(0.f, Gui.Num());
			if (S < Ends) Gui[Poses[S].Control] = Poses[S].Value;
			else
				for (int32 G = 0; G < Ranges.Num(); ++G)
					if (Rng.FRand() < 0.15) Gui[G] = FMath::Lerp(Ranges[G].X, Ranges[G].Y, Rng.FRand());
			Eval.RunGui(Gui);
		}
		else Eval.Run(Frames[S - Ends - Random]);
		PoseAll();
		Pose(Eval, SkinM, Skinning, Shaped, SkinPoints, &ZoneVerts);
		for (FZone& Z : Zones)
		{
			bool bFailed = false;
			double Deepest = 0.0;
			for (int32 I = 0; I < Z.Vertices.Num(); ++I)
			{
				double D = 0.0;
				if (!Targets[Z.Against[I]].Signed(Geometry.Meshes[Targets[Z.Against[I]].Mesh], SkinPoints[Z.Vertices[I]], D) || D >= 0.0) continue;
				const double Excess = -D - Z.RestDepth[I];
				if (Excess > Z.Worst)
				{
					Z.Worst = Excess;
					Z.WorstAt = Where(S);
				}
				if (Excess <= Tolerance) continue;
				bFailed = true;
				Deepest = FMath::Max(Deepest, Excess);
				Z.FailedVertices.Add(Z.Vertices[I]);
			}
			Z.FailedSamples += bFailed ? 1 : 0;
			if (bFailed && S < Ends)
			{
				++Z.FailedExpressions;
				Z.Expressions.Add({Deepest, FString::Printf(TEXT("%s=%g"), GuiNames.IsValidIndex(Poses[S].Control) ? *GuiNames[Poses[S].Control] : TEXT("?"), Poses[S].Value)});
			}
		}
	}
	int32 Failed = 0;
	for (const FZone& Z : Zones)
	{
		TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("zone"), Z.Name);
		Row->SetNumberField(TEXT("targets"), Z.Targets.Num());
		Row->SetNumberField(TEXT("vertices"), Z.Vertices.Num());
		Row->SetNumberField(TEXT("worstPenetration"), Z.Worst);
		Row->SetStringField(TEXT("worstAt"), Z.WorstAt);
		Row->SetNumberField(TEXT("failedSamples"), Z.FailedSamples);
		Row->SetNumberField(TEXT("failedVertices"), Z.FailedVertices.Num());
		Row->SetNumberField(TEXT("failedExpressions"), Z.FailedExpressions);
		Row->SetNumberField(TEXT("failedRandom"), Z.FailedSamples - Z.FailedExpressions);
		Row->SetNumberField(TEXT("poses"), Total);
		Row->SetNumberField(TEXT("insideAtRest"), Z.InsideAtRest);
		TArray<TPair<double, FString>> Worst = Z.Expressions;
		Worst.Sort([](const TPair<double, FString>& A, const TPair<double, FString>& B) { return A.Key > B.Key; });
		TArray<TSharedPtr<FJsonValue>> Names;
		for (int32 I = 0; I < FMath::Min(Worst.Num(), 10); ++I) Names.Add(MakeShared<FJsonValueString>(FString::Printf(TEXT("%s (%.3f cm)"), *Worst[I].Value, Worst[I].Key)));
		Row->SetArrayField(TEXT("worstExpressions"), Names);
		Rows.Add(MakeShared<FJsonValueObject>(Row));
		Failed += Z.FailedSamples;
		Rules.SetObjectField(Z.Name, RuleRow(Z.Vertices.Num() ? Total : 0, Z.FailedSamples,
			Z.Vertices.Num() ? FString::Printf(TEXT("%d of %d poses push a zone vertex (%d in the zone) more than %.3f cm deeper into the %s than at rest; worst %.4f cm"), Z.FailedSamples, Total,
				Z.Vertices.Num(), Tolerance, Z.Name == TEXT("eyelidContact") ? TEXT("eyeball") : TEXT("teeth"), Z.Worst)
							 : TEXT("not checked: no skin vertex lies near that mesh at rest")));
	}
	Report.SetArrayField(TEXT("contact"), Rows);
	Report.SetStringField(TEXT("skinMesh"), SkinM.Name);
	return Failed;
}
} // namespace McpRig
#endif
