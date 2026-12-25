// Copyright (c) 2025 EngineWire Contributors

#include "Rig/McpAutoRig.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonObject.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpAutoRigTest, "EngineWire.Character.AutoRig", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
// A box from Min to Max with each face a grid of N x N quads, welded, wound outward by the right-hand rule.
McpAutoRig::FSurface ArBox(const FVector3d& Min, const FVector3d& Max, int32 N)
{
	McpAutoRig::FSurface S;
	TMap<FIntVector, int32> Index;
	auto Vertex = [&](const FIntVector& G)
	{
		if (const int32* Found = Index.Find(G)) return *Found;
		const FVector3d T(double(G.X) / N, double(G.Y) / N, double(G.Z) / N);
		return Index.Add(G, S.Positions.Add(Min + (Max - Min) * T));
	};
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		const int32 A = (Axis + 1) % 3, B = (Axis + 2) % 3;
		for (int32 Side = 0; Side < 2; ++Side)
		{
			for (int32 I = 0; I < N; ++I)
			{
				for (int32 J = 0; J < N; ++J)
				{
					FIntVector C[4];
					for (int32 K = 0; K < 4; ++K)
					{
						C[K][Axis] = Side * N;
						C[K][A] = I + ((K == 1 || K == 2) ? 1 : 0);
						C[K][B] = J + ((K >= 2) ? 1 : 0);
					}
					int32 V[4] = {Vertex(C[0]), Vertex(C[1]), Vertex(C[2]), Vertex(C[3])};
					// (A, B) is right-handed with Axis: outward on the far side, turned round on the near one.
					if (Side == 1) S.Triangles.Append({V[0], V[1], V[2], V[0], V[2], V[3]});
					else S.Triangles.Append({V[0], V[2], V[1], V[0], V[3], V[2]});
				}
			}
		}
	}
	return S;
}

McpAutoRig::FSkeleton ArChain(const TArray<FVector3d>& Joints)
{
	McpAutoRig::FSkeleton K;
	for (int32 I = 0; I < Joints.Num(); ++I)
	{
		McpAutoRig::FBone B;
		B.Name = FName(*FString::Printf(TEXT("b%d"), I));
		B.Parent = I - 1;
		B.Local = FTransform(I == 0 ? Joints[0] : Joints[I] - Joints[I - 1]);
		K.Bones.Add(B);
	}
	K.Resolve();
	return K;
}

#if MCP_HAS_EIGEN_HEADERS
float ArWeight(const TArray<McpAutoRig::FInfluence>& W, int32 Bone)
{
	for (const McpAutoRig::FInfluence& I : W)
	{
		if (I.Bone == Bone) return I.Weight;
	}
	return 0.0f;
}
#endif
} // namespace

bool FMcpAutoRigTest::RunTest(const FString& Parameters)
{
	using namespace McpAutoRig;
	const FSurface Bar = ArBox(FVector3d(0, -10, -10), FVector3d(100, 10, 10), 10);
	McpSpatial::FWindingNumber Winding;
	Winding.Build(Bar.Positions, Bar.Triangles);
	TestTrue(TEXT("the box encloses its centre"), FMath::Abs(Winding.Query(FVector3d(50, 0, 0))) > 0.99);

	// The exact distance transform: in a 20 cm square bar the deepest cell is about 10 cm from the outside cells.
	FSolidGrid Grid;
	FString Why;
	TestTrue(TEXT("the bar voxelizes"), BuildSolidGrid(Bar, Winding, 50, Grid, Why));
	TArray<double> Dist;
	DistanceToOutside(Grid, Dist);
	double Deepest = 0.0;
	for (double D : Dist) Deepest = FMath::Max(Deepest, D);
	TestTrue(TEXT("the deepest cell is the bar's half width from the outside"), Deepest > 9.0 && Deepest < 11.5);
	// Against brute force on a few cells.
	bool bExact = true;
	for (int32 U = 0; U < Grid.Cells.Num(); U += 97)
	{
		double Best = 1e300;
		for (int32 L = 0; L < Grid.CellToUnknown.Num(); ++L)
		{
			if (Grid.CellToUnknown[L] != INDEX_NONE) continue;
			const FIntVector C(L % Grid.Dims.X, (L / Grid.Dims.X) % Grid.Dims.Y, L / (Grid.Dims.X * Grid.Dims.Y));
			Best = FMath::Min(Best, FVector3d::Dist(Grid.Center(C), Grid.Center(Grid.Cells[U])));
		}
		bExact &= FMath::IsNearlyEqual(Best, Dist[U], 1e-9);
	}
	TestTrue(TEXT("the distance transform is exact"), bExact);

	// Medial fitting pulls off-centre joints onto the bar's axis and leaves where they lie along it.
	const FSkeleton Off = ArChain({FVector3d(5, 4, 3), FVector3d(50, -3, 2), FVector3d(95, 2, -4)});
	FFitOptions FitOptions;
	FitOptions.Resolution = 50;
	FFitResult Fit;
	TestTrue(TEXT("the fit runs"), FitSkeleton(Bar, Off, FitOptions, Fit, Why));
	bool bCentred = true;
	for (int32 I = 0; I < 3; ++I)
	{
		bCentred &= Fit.bFitted[I] && FMath::Abs(Fit.Joints[I].Y) < 1.0 && FMath::Abs(Fit.Joints[I].Z) < 1.0;
	}
	TestTrue(TEXT("every joint lands on the medial axis"), bCentred);
	if (!bCentred)
	{
		for (int32 I = 0; I < 3; ++I) AddError(FString::Printf(TEXT("joint %d fitted %d at %s radius %.2f"), I, Fit.bFitted[I] ? 1 : 0, *Fit.Joints[I].ToString(), Fit.Radius[I]));
	}
	TestTrue(TEXT("the middle joint keeps its place along the bar"), FMath::Abs(Fit.Joints[1].X - 50.0) < 1.0);
	const TArray<FTransform> Locals = LocalsForJoints(Off, Fit.Joints);
	FSkeleton Refit = Off;
	for (int32 I = 0; I < 3; ++I) Refit.Bones[I].Local = Locals[I];
	Refit.Resolve();
	TestTrue(TEXT("the rewritten locals put the joints where they were fitted"), FVector3d::Dist(Refit.Bones[2].Component.GetLocation(), Fit.Joints[2]) < 1e-6);

	// Bounded biharmonic weights along a three-bone chain down the bar.
	const FSkeleton Chain = ArChain({FVector3d(5, 0, 0), FVector3d(50, 0, 0), FVector3d(95, 0, 0)});
	FWeightOptions Options;
	Options.Resolution = 40;
	FWeightResult R;
	FString Code;
#if MCP_HAS_EIGEN_HEADERS
	TestTrue(TEXT("the weights solve"), SolveWeights(Bar, Chain, Options, R, Why, Code));
	TestEqual(TEXT("three handles"), R.Handles.Num(), 3);
	// A biharmonic weight through 1, 0, 0 along a bar dips below 0 past the middle handle, so the bounds were needed:
	// the unconstrained solve left them, ADMM ran, and it met them.
	TestTrue(TEXT("the unconstrained weights leave 0 to 1, so the bounds were needed"), R.MaxBoundViolation > Options.Tolerance);
	TestTrue(TEXT("ADMM iterated to meet the bounds"), R.MaxIterationsUsed > 0);
	TestTrue(TEXT("ADMM met the bounds"), R.MaxResidual < 1e-3);
	bool bPartition = true, bBounds = true;
	for (const TArray<FInfluence>& W : R.Vertices)
	{
		float Sum = 0.0f;
		for (const FInfluence& I : W)
		{
			Sum += I.Weight;
			bBounds &= I.Weight >= 0.0f && I.Weight <= 1.0f;
		}
		bPartition &= FMath::IsNearlyEqual(Sum, 1.0f, 1e-4f);
	}
	TestTrue(TEXT("weights sum to one"), bPartition);
	TestTrue(TEXT("weights stay in 0 to 1"), bBounds);
	// Along the top edge the first bone's weight falls monotonically from the end it holds.
	TArray<TPair<double, float>> Edge;
	for (int32 V = 0; V < Bar.Positions.Num(); ++V)
	{
		if (FMath::IsNearlyEqual(Bar.Positions[V].Y, 0.0) && FMath::IsNearlyEqual(Bar.Positions[V].Z, 10.0)) Edge.Add({Bar.Positions[V].X, ArWeight(R.Vertices[V], 0)});
	}
	Edge.Sort([](const TPair<double, float>& A, const TPair<double, float>& B) { return A.Key < B.Key; });
	bool bMonotone = Edge.Num() > 5;
	for (int32 I = 1; I < Edge.Num(); ++I) bMonotone &= Edge[I].Value <= Edge[I - 1].Value + 1e-3f;
	TestTrue(TEXT("the first bone's weight falls along the bar"), bMonotone);
	TestTrue(TEXT("the first bone holds the near end"), Edge.Num() && Edge[0].Value > 0.95f);
	TestTrue(TEXT("and lets go of the far end"), Edge.Num() && Edge.Last().Value < 0.05f);
	// The bar is mirror symmetric across y = 0 with every bone on that plane: the weights are too, exactly.
	TestTrue(TEXT("a mirror plane is found"), R.Mirror.Axis != INDEX_NONE);
	TestTrue(TEXT("the weights are mirror symmetric"), R.SymmetryError >= 0.0 && R.SymmetryError < 1e-6);

	// The audit: the solved skin passes; a skin whose far end rides the first bone tears when the sweep bends it (the
	// bar is straight, so every bone is in sight and the leak rule cannot see it: the U fork below covers leaks).
	FAuditOptions Audit;
	Audit.Sweep.BendDeg = 60.0;
	const TSharedPtr<FJsonObject> Good = AuditSkin(Bar, Chain, R.Vertices, Audit);
	TestEqual(TEXT("the solved skin passes"), Good->GetStringField(TEXT("verdict")), FString(TEXT("pass")));
	if (Good->GetStringField(TEXT("verdict")) != TEXT("pass"))
	{
		for (const TSharedPtr<FJsonValue>& Row : Good->GetArrayField(TEXT("rom")))
		{
			const TSharedPtr<FJsonObject> O = Row->AsObject();
			AddError(FString::Printf(TEXT("rom %s volume %.3f folds %.4f at %s"), *O->GetStringField(TEXT("bone")), O->HasField(TEXT("volumeChange")) ? O->GetNumberField(TEXT("volumeChange")) : -1.0,
				O->GetNumberField(TEXT("foldShare")), O->HasField(TEXT("failsAt")) ? *O->GetStringField(TEXT("failsAt")) : TEXT("-")));
		}
		AddError(FString::Printf(TEXT("rules: %s"), *FString::JoinBy(Good->GetObjectField(TEXT("rules"))->Values, TEXT(", "), [](const auto& P) {
			return FString::Printf(TEXT("%s %d"), *FString(*P.Key), static_cast<int32>(P.Value->AsObject()->GetNumberField(TEXT("failed"))));
		})));
	}
	TArray<TArray<FInfluence>> Leaky = R.Vertices;
	for (int32 V = 0; V < Bar.Positions.Num(); ++V)
	{
		if (Bar.Positions[V].X > 90.0) Leaky[V] = {{0, 1.0f}};
	}
	// Bent 60 degrees about any axis (a bar has no anatomy worth the name), the seam where the far end stays behind tears.
	FAuditOptions Uniform = Audit;
	Uniform.Sweep.bAnatomical = false;
	const TSharedPtr<FJsonObject> Bad = AuditSkin(Bar, Chain, Leaky, Uniform);
	TestTrue(TEXT("a far end weighted to the first bone tears when the bones after it bend"),
		Bad->GetObjectField(TEXT("rules"))->GetObjectField(TEXT("rom_tears"))->GetNumberField(TEXT("failed")) > 0);
	TestEqual(TEXT("the solved skin does not tear under the same bends"),
		AuditSkin(Bar, Chain, R.Vertices, Uniform)->GetObjectField(TEXT("rules"))->GetObjectField(TEXT("rom_tears"))->GetNumberField(TEXT("failed")), 0.0);
	TArray<TArray<FInfluence>> Unweighted = R.Vertices;
	Unweighted[0].Reset();
	TestTrue(TEXT("an unweighted vertex fails"), AuditSkin(Bar, Chain, Unweighted, Audit)->GetObjectField(TEXT("rules"))->GetObjectField(TEXT("unweighted"))->GetNumberField(TEXT("failed")) == 1);
#else
	// This test must not accept a disabled solver when all the fallback headers are installed.
#if MCP_HAS_EIGEN_DENSE && __has_include(<Eigen/SparseCore>) && __has_include(<Eigen/OrderingMethods>) && \
	__has_include(<Eigen/SparseLU>) && __has_include(<Eigen/src/SparseLU/SparseLU.h>)
	AddError(TEXT("SparseLU is available but the build disabled biharmonic weights."));
#endif
	TestFalse(TEXT("the weights refuse without a usable solver"), SolveWeights(Bar, Chain, Options, R, Why, Code));
	TestEqual(TEXT("as a feature this engine lacks"), Code, FString(TEXT("FEATURE_UNAVAILABLE")));
#endif

	// A U-shaped solid (two arms joined at the bottom): a vertex of one arm weighted to the other arm's bone cannot
	// see it through the solid.
	FSurface U;
	{
		const FSurface Left = ArBox(FVector3d(0, -10, 0), FVector3d(20, 10, 100), 6);
		const FSurface Right = ArBox(FVector3d(40, -10, 0), FVector3d(60, 10, 100), 6);
		const FSurface Base = ArBox(FVector3d(0, -10, -20), FVector3d(60, 10, 0.5), 6);
		for (const FSurface* Piece : {&Left, &Right, &Base})
		{
			const int32 Offset = U.Positions.Num();
			U.Positions.Append(Piece->Positions);
			for (int32 I : Piece->Triangles) U.Triangles.Add(I + Offset);
		}
	}
	FSkeleton Fork;
	{
		FBone Root;
		Root.Name = TEXT("base");
		Root.Local = FTransform(FVector3d(30, 0, -10));
		FBone L;
		L.Name = TEXT("left");
		L.Parent = 0;
		L.Local = FTransform(FVector3d(-20, 0, 60));
		FBone Rr;
		Rr.Name = TEXT("right");
		Rr.Parent = 0;
		Rr.Local = FTransform(FVector3d(20, 0, 60));
		Fork.Bones = {Root, L, Rr};
		Fork.Resolve();
	}
	TArray<TArray<FInfluence>> Cross;
	Cross.SetNum(U.Positions.Num());
	for (int32 V = 0; V < U.Positions.Num(); ++V)
	{
		const FVector3d& P = U.Positions[V];
		Cross[V] = {{P.Z < 5.0 ? 0 : (P.X < 30.0 ? 2 : 1), 1.0f}}; // each arm on the other arm's bone
	}
	FAuditOptions NoSweep;
	NoSweep.bSweep = false;
	TestTrue(TEXT("weights across the gap leak"), AuditSkin(U, Fork, Cross, NoSweep)->GetObjectField(TEXT("rules"))->GetObjectField(TEXT("leak"))->GetNumberField(TEXT("failed")) > 0);
#if MCP_HAS_EIGEN_HEADERS
	FWeightOptions ForkOptions;
	ForkOptions.Resolution = 48;
	FWeightResult ForkWeights;
	TestTrue(TEXT("the fork solves"), SolveWeights(U, Fork, ForkOptions, ForkWeights, Why, Code));
	TestTrue(TEXT("its own weights do not leak"), AuditSkin(U, Fork, ForkWeights.Vertices, NoSweep)->GetObjectField(TEXT("rules"))->GetObjectField(TEXT("leak"))->GetNumberField(TEXT("failed")) == 0);
	// Biharmonic weights follow the solid, not the straight line: the left arm's top carries none of the right bone.
	bool bApart = true;
	for (int32 V = 0; V < U.Positions.Num(); ++V)
	{
		if (U.Positions[V].X < 20.5 && U.Positions[V].Z > 80.0) bApart &= ArWeight(ForkWeights.Vertices[V], 2) < 0.01f;
	}
	TestTrue(TEXT("the left arm's top takes nothing from the right bone"), bApart);
#endif
	return true;
}
#endif
