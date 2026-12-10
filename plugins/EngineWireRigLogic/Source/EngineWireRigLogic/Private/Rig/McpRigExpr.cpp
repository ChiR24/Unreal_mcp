// Copyright (c) 2025 EngineWire Contributors

#include "Rig/McpRigVerify.h"

#if MCP_HAS_RIGLOGIC
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Rig/McpRig.h"
#include "Rig/McpRigProve.h"

namespace McpRig
{
namespace
{
double Norm(const TArray<float>& V)
{
	double S = 0.0;
	for (const float X : V) S += double(X) * X;
	return FMath::Sqrt(S);
}

double Distance(const TArray<float>& A, const TArray<float>& B)
{
	double S = 0.0;
	for (int32 I = 0; I < A.Num(); ++I) S += FMath::Square(double(A[I]) - B[I]);
	return FMath::Sqrt(S);
}

FString Label(const TArray<FString>& Names, const FExpression& E)
{
	return FString::Printf(TEXT("%s=%g"), Names.IsValidIndex(E.Control) ? *Names[E.Control] : *FString::FromInt(E.Control), E.Value);
}
} // namespace

FScale MeasureScale(const FBehavior& Rig, const FEval& Eval, const FGeometry& Geometry, int32 Channels)
{
	FScale Out;
	TArray<FVector3d> Joints, Points;
	TArray<int32> Owners;
	for (const FTransform& T : Eval.NeutralWorld()) Joints.Add(T.GetLocation());
	// Every LOD's meshes: a coarse LOD's mesh is often skinned to joints that carry nothing at LOD 0 (hair, skull), and
	// one reach for all LODs keeps a joint's error from growing down the pyramid, so pruning stays cumulative.
	for (const FMesh& Mesh : Geometry.Meshes)
		for (int32 V = 0; V < Mesh.Positions.Num(); ++V)
			for (const TPair<uint16, float>& W : Mesh.Skin[V])
				if (W.Key < Joints.Num())
				{
					Points.Add(FVector3d(Mesh.Positions[V]));
					Owners.Add(W.Key);
				}
	Out.JointReach = Reach(Rig, Joints, Points, Owners);
	Out.ShapeReach.Init(0.0, Channels);
	for (const FMesh& Mesh : Geometry.Meshes)
		for (int32 T = 0; T < Mesh.TargetChannels.Num(); ++T)
			if (Out.ShapeReach.IsValidIndex(Mesh.TargetChannels[T]))
				for (const FVector3f& D : Mesh.TargetDeltas[T]) Out.ShapeReach[Mesh.TargetChannels[T]] = FMath::Max(Out.ShapeReach[Mesh.TargetChannels[T]], double(D.Length()));
	return Out;
}

void Response(const FEval& Eval, const FScale& Scale, TArray<float>& Out)
{
	const TArrayView<const float> D = Eval.JointDeltas();
	const TArrayView<const float> B = Eval.BlendShapes();
	const int32 Joints = FMath::Min(Eval.Joints(), D.Num() / 10);
	Out.SetNumUninitialized(Joints * AttrsPerJoint + B.Num());
	for (int32 J = 0; J < Joints; ++J)
	{
		const float* P = D.GetData() + J * 10;
		const double R = Scale.JointReach.IsValidIndex(J) ? Scale.JointReach[J] : 0.0;
		// The rotation as the displacement it gives the farthest point the joint carries: its axis times the chord.
		FVector Axis;
		double Angle;
		FQuat(P[3], P[4], P[5], P[6]).GetNormalized().ToAxisAndAngle(Axis, Angle);
		if (Angle > UE_DOUBLE_PI) Angle = 2.0 * UE_DOUBLE_PI - Angle, Axis = -Axis;
		const FVector Rot = Axis * Chord(R, Angle);
		float* O = Out.GetData() + J * AttrsPerJoint;
		O[0] = P[0], O[1] = P[1], O[2] = P[2];
		O[3] = float(Rot.X), O[4] = float(Rot.Y), O[5] = float(Rot.Z);
		O[6] = float(P[7] * R), O[7] = float(P[8] * R), O[8] = float(P[9] * R);
	}
	for (int32 C = 0; C < B.Num(); ++C) Out[Joints * AttrsPerJoint + C] = float(B[C] * (Scale.ShapeReach.IsValidIndex(C) ? Scale.ShapeReach[C] : 0.0));
}

TArray<FExpression> Expressions(const FEval& Eval)
{
	TArray<FVector2f> Ranges;
	Eval.GuiRanges(Ranges);
	TArray<FExpression> Out;
	for (int32 G = 0; G < Ranges.Num(); ++G)
		for (const float End : {Ranges[G].Y, Ranges[G].X})
			if (End != 0.f) Out.Add({G, End});
	return Out;
}

int32 CheckExpressions(FEval& Eval, const FScale& Scale, const TArray<FString>& GuiNames, int32 Steps, double PlateauLimit, double CosLimit, double CancelLimit,
	FJsonObject& Rules, FJsonObject& Report)
{
	Eval.SetLOD(0);
	TArray<float> Gui, Rest, Prev, Now;
	Gui.Init(0.f, Eval.GuiControls());
	Eval.RunGui(Gui);
	Response(Eval, Scale, Rest);
	const TArray<FExpression> All = Expressions(Eval);
	TArray<TArray<float>> Ends;
	TArray<double> Norms;
	TArray<TSharedPtr<FJsonValue>> Plateaus, Inert;
	int32 Saturated = 0, Responsive = 0;
	for (const FExpression& E : All)
	{
		Prev = Rest;
		double Total = 0.0;
		TArray<double> Step;
		for (int32 K = 1; K <= Steps; ++K)
		{
			Gui[E.Control] = E.Value * float(K) / float(Steps);
			Eval.RunGui(Gui);
			Response(Eval, Scale, Now);
			Step.Add(Distance(Now, Prev));
			Total += Step.Last();
			Swap(Prev, Now);
		}
		Gui[E.Control] = 0.f;
		for (int32 I = 0; I < Prev.Num(); ++I) Prev[I] -= Rest[I];
		Norms.Add(Norm(Prev));
		Ends.Add(Prev);
		if (Total < 1e-4)
		{
			Inert.Add(MakeShared<FJsonValueString>(Label(GuiNames, E)));
			continue;
		}
		++Responsive;
		const double Fraction = PlateauFraction(Step);
		if (Fraction <= PlateauLimit) continue;
		++Saturated;
		TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("expression"), Label(GuiNames, E));
		Row->SetNumberField(TEXT("saturatesAt"), E.Value * (1.0 - Fraction));
		Row->SetNumberField(TEXT("deadFraction"), Fraction);
		Plateaus.Add(MakeShared<FJsonValueObject>(Row));
	}
	// Agonist conflicts: pairs pointing apart, measured together.
	struct FConflict { int32 A, B; double Cos, Cancel; };
	TArray<FConflict> Conflicts;
	int32 Tested = 0;
	for (int32 A = 0; A < All.Num(); ++A)
		for (int32 B = A + 1; B < All.Num(); ++B)
		{
			if (All[A].Control == All[B].Control || Norms[A] < 1e-4 || Norms[B] < 1e-4) continue;
			double Dot = 0.0;
			for (int32 I = 0; I < Ends[A].Num(); ++I) Dot += double(Ends[A][I]) * Ends[B][I];
			const double Cos = Dot / (Norms[A] * Norms[B]);
			if (Cos >= -CosLimit) continue;
			++Tested;
			Gui[All[A].Control] = All[A].Value;
			Gui[All[B].Control] = All[B].Value;
			Eval.RunGui(Gui);
			Response(Eval, Scale, Now);
			Gui[All[A].Control] = Gui[All[B].Control] = 0.f;
			const double Cancel = 1.0 - Distance(Now, Rest) / FMath::Max(Norms[A], Norms[B]);
			if (Cancel >= CancelLimit) Conflicts.Add({A, B, Cos, Cancel});
		}
	Conflicts.Sort([](const FConflict& X, const FConflict& Y) { return X.Cancel > Y.Cancel; });
	TArray<TSharedPtr<FJsonValue>> Rows;
	for (int32 I = 0; I < FMath::Min(Conflicts.Num(), 20); ++I)
	{
		TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("a"), Label(GuiNames, All[Conflicts[I].A]));
		Row->SetStringField(TEXT("b"), Label(GuiNames, All[Conflicts[I].B]));
		Row->SetNumberField(TEXT("cosine"), Conflicts[I].Cos);
		Row->SetNumberField(TEXT("cancelled"), Conflicts[I].Cancel);
		Rows.Add(MakeShared<FJsonValueObject>(Row));
	}
	if (Plateaus.Num() > 20) Plateaus.SetNum(20);
	TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetNumberField(TEXT("expressions"), All.Num());
	Out->SetNumberField(TEXT("responsive"), Responsive);
	Out->SetArrayField(TEXT("inert"), Inert);
	Out->SetArrayField(TEXT("plateaus"), Plateaus);
	Out->SetNumberField(TEXT("pairsMeasured"), Tested);
	Out->SetArrayField(TEXT("conflicts"), Rows);
	Report.SetObjectField(TEXT("expressions"), Out);
	Rules.SetObjectField(TEXT("saturation"), RuleRow(Responsive, Saturated,
		FString::Printf(TEXT("%d of %d responsive expressions stop moving the face for more than %.0f%% of their travel (%d steps a sweep, %d drive nothing)"), Saturated, Responsive,
			PlateauLimit * 100.0, Steps, Inert.Num())));
	Rules.SetObjectField(TEXT("agonistConflict"), RuleRow(Tested, Conflicts.Num(),
		FString::Printf(TEXT("%d of %d opposed pairs (cosine below -%.2f) cancel %.0f%% or more of the larger when set together"), Conflicts.Num(), Tested, CosLimit, CancelLimit * 100.0)));
	return Saturated + Conflicts.Num();
}

} // namespace McpRig
#endif
