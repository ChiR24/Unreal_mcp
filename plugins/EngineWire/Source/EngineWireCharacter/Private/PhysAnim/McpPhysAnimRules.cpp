// Copyright (c) 2025 EngineWire Contributors
//
// compile_physics_animation's rules over a bake. jury: every drive inside the Jury bound of the solver's step. stable: no
// NaN, and the simulated bodies' kinetic energy never above maxEnergyRatio times what the clip moves them with, what the
// hits give and the potential energy the bodies gave up sinking below where the clip holds them. limits: no joint
// further past its limits than the clip itself bends it, by more than the tolerance.
// recovery: after each hit every driven body comes back to within the tolerance of where the same bake without hits has
// it (the hit's effect alone, the clip's own tracking error shared by both left out), inside
// recoveryFactor times the settling time the slowest drive promises (SettlingTime) plus a tenth of a second. tracking:
// the deviation away from the hits (measured; a limit when maxTracking is given). written: the baked clip read back
// matches the simulated pose.

#include "PhysAnim/McpPhysAnim.h"
#include "Locomotion/McpLocomotion.h"
#include "McpCharJson.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/SkeletalMesh.h"

namespace McpPhysAnim
{
namespace
{
double Median(TArray<double> X)
{
	if (X.IsEmpty()) return 0.0;
	X.Sort();
	return X[X.Num() / 2];
}
} // namespace

bool Judge(const FBakeInput& In, const FBakeOutput& Out, const FBakeOutput& Calm, const FRuleLimits& L, double WriteError, const TSharedPtr<FJsonObject>& Result)
{
	const FReferenceSkeleton& Ref = In.Mesh->GetRefSkeleton();
	TArray<int32> Bones;
	for (const FDrive& D : Out.Drives) Bones.Add(Ref.FindBoneIndex(D.Bone));
	const int32 NK = Out.Deviation.Num();
	TSharedPtr<FJsonObject> Rules = MakeShared<FJsonObject>();
	bool bAll = true;
	auto Rule = [&](const TCHAR* Name, int32 Checked, int32 Failed, const FString& Text, double Value)
	{
		TSharedPtr<FJsonObject> R = McpCharJson::Rule(Checked, Failed, Text);
		R->SetNumberField(TEXT("value"), McpCharJson::RoundTo(Value, 0.001));
		R->SetBoolField(TEXT("pass"), Failed == 0);
		Rules->SetObjectField(Name, R);
		bAll &= Failed == 0;
	};
	// jury
	int32 Past = 0;
	double Worst = 0.0, Slowest = 0.0;
	for (const FDrive& D : Out.Drives)
	{
		const double Used = D.UsedOmegaN / (2.0 * PI * McpLocomotion::JuryBoundHz(D.Zeta, In.SolverDt));
		Worst = FMath::Max(Worst, Used);
		Past += Used > 1.0 ? 1 : 0;
		Slowest = FMath::Max(Slowest, FMath::Min(ModeSettling(D.UsedOmegaN, D.Zeta, In.SolverDt), 1e6));
	}
	Rule(TEXT("jury"), Out.Drives.Num(), Past, TEXT("drives with wn Dt past 2(sqrt(z^2+1) - z) at the solver's step"), Worst);
	// stable
	double PeakKE = 0.0, PeakAnim = 0.0;
	const double HitEnergy = Out.HitEnergy;
	for (int32 K = 0; K < NK; ++K)
	{
		PeakKE = FMath::Max(PeakKE, Out.Energy[K]);
		PeakAnim = FMath::Max(PeakAnim, Out.AnimatedEnergy[K]);
	}
	// A floor of every simulated body at 10 cm/s, so a clip that barely moves is not read as blowing up.
	const double Allowed = L.MaxEnergyRatio * (PeakAnim + HitEnergy + Out.GravityEnergy) + 0.5 * Out.SimulatedMass * 100.0;
	Rule(TEXT("stable"), NK, Out.bNaN ? 1 : (PeakKE > Allowed ? 1 : 0), FString::Printf(TEXT("no NaN, and the kinetic energy at most %.2f times the clip's, the hits' and what gravity gave as the bodies sank below the clip"), L.MaxEnergyRatio),
		Allowed > 0.0 ? PeakKE / Allowed : 0.0);
	// limits
	double WorstPast = 0.0;
	FName PastJoint;
	int32 PastKeys = 0;
	for (int32 K = 0; K < NK; ++K)
	{
		PastKeys += Out.PastLimits[K] > L.HingeTolerance ? 1 : 0;
		if (Out.PastLimits[K] > WorstPast)
		{
			WorstPast = Out.PastLimits[K];
			PastJoint = Out.PastJoint[K];
		}
	}
	Rule(TEXT("limits"), NK, PastKeys, FString::Printf(TEXT("keys with a joint more than %.1f degrees further past its limits than the clip bends it"), L.HingeTolerance), WorstPast);
	if (!PastJoint.IsNone()) Rules->GetObjectField(TEXT("limits"))->SetStringField(TEXT("joint"), PastJoint.ToString());
	// recovery, and the hit windows tracking leaves out
	const double Window = L.RecoveryFactor * Slowest + 0.1;
	TArray<bool> InHit;
	InHit.Init(false, NK);
	TArray<TSharedPtr<FJsonValue>> HitRows;
	int32 Unrecovered = 0;
	double WorstRatio = 0.0;
	for (int32 I = 0; I < In.Hits.Num(); ++I)
	{
		const FHit& H = In.Hits[I];
		const int32 At = FMath::Clamp(FMath::CeilToInt(H.Time / In.Dt - 1e-9), 1, NK - 1);
		int32 End = NK;
		for (const FHit& Other : In.Hits) if (Other.Time > H.Time) End = FMath::Min(End, FMath::Clamp(FMath::CeilToInt(Other.Time / In.Dt - 1e-9), At + 1, NK));
		// The hit's effect at a key: the most any driven body is turned from where the same bake without hits has it
		// (each in its parent's frame), so the clip's own tracking error, which both share, is not counted.
		TArray<double> Before;
		for (int32 K = FMath::Max(1, At - FMath::RoundToInt(0.5 / In.Dt)); K < At; ++K) Before.Add(Out.Deviation[K]);
		const double BaseRms = Median(Before);
		double Peak = 0.0;
		FName PeakBone;
		int32 LastAbove = INDEX_NONE;
		for (int32 K = At; K < End; ++K)
		{
			for (int32 D = 0; D < Bones.Num(); ++D)
			{
				const int32 B = Bones[D], P = Ref.GetParentIndex(B);
				if (P == INDEX_NONE || !Calm.Pose.IsValidIndex(K) || !Out.Pose.IsValidIndex(K) || Out.Pose[K].IsEmpty() || Calm.Pose[K].IsEmpty()) continue;
				const FQuat Hit = Out.Pose[K][P].GetRotation().Inverse() * Out.Pose[K][B].GetRotation();
				const FQuat Still = Calm.Pose[K][P].GetRotation().Inverse() * Calm.Pose[K][B].GetRotation();
				const double Above = FMath::RadiansToDegrees(Hit.AngularDistance(Still));
				if (Above > Peak)
				{
					Peak = Above;
					PeakBone = Out.Drives[D].Bone;
				}
				if (Above > L.RecoveryTolerance) LastAbove = K;
			}
		}
		const bool bEnded = LastAbove == End - 1;
		const double Took = LastAbove == INDEX_NONE ? 0.0 : (LastAbove + 1 - At) * In.Dt;
		const bool bOk = !bEnded && Took <= Window;
		Unrecovered += bOk ? 0 : 1;
		WorstRatio = FMath::Max(WorstRatio, Window > 0.0 ? Took / Window : 0.0);
		for (int32 K = At; K < FMath::Min(End, At + FMath::CeilToInt(FMath::Max(Took, Window) / In.Dt) + 1); ++K) InHit[K] = true;
		TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("bone"), H.Bone.ToString());
		Row->SetNumberField(TEXT("time"), McpCharJson::RoundTo(H.Time, 0.001));
		Row->SetNumberField(TEXT("speed"), H.Speed);
		Row->SetNumberField(TEXT("baselineDeg"), McpCharJson::RoundTo(BaseRms));
		Row->SetNumberField(TEXT("peakDeg"), McpCharJson::RoundTo(Peak));
		Row->SetStringField(TEXT("peakBone"), PeakBone.ToString());
		Row->SetNumberField(TEXT("recoverySeconds"), McpCharJson::RoundTo(Took, 0.001));
		Row->SetNumberField(TEXT("allowedSeconds"), McpCharJson::RoundTo(Window, 0.001));
		Row->SetBoolField(TEXT("moved"), LastAbove != INDEX_NONE);
		Row->SetBoolField(TEXT("recovered"), bOk);
		if (bEnded) Row->SetStringField(TEXT("note"), TEXT("still away from the clip when the bake ended (or the next hit came): lengthen seconds or space the hits"));
		HitRows.Add(MakeShared<FJsonValueObject>(Row));
	}
	Rule(TEXT("recovery"), In.Hits.Num(), Unrecovered, FString::Printf(TEXT("hits after which every driven body is back within %.1f degrees of the bake without hits inside %.1f times the slowest drive's settling time plus 0.1 s"), L.RecoveryTolerance, L.RecoveryFactor), WorstRatio);
	Result->SetArrayField(TEXT("hits"), HitRows);
	Result->SetNumberField(TEXT("predictedSettlingSeconds"), McpCharJson::RoundTo(Slowest, 0.001));
	// tracking
	double Sum = 0.0, Max = 0.0;
	int32 Count = 0;
	for (int32 K = 1; K < NK; ++K)
	{
		if (InHit[K]) continue;
		Sum += Out.Deviation[K] * Out.Deviation[K];
		Max = FMath::Max(Max, Out.Deviation[K]);
		++Count;
	}
	const double Rms = Count ? FMath::Sqrt(Sum / Count) : 0.0;
	Rule(TEXT("tracking"), Count, L.MaxTracking > 0.0 && Rms > L.MaxTracking ? 1 : 0,
		L.MaxTracking > 0.0 ? FString::Printf(TEXT("RMS deviation from the clip away from the hits at most %.1f degrees"), L.MaxTracking) : FString(TEXT("RMS deviation from the clip away from the hits (measured)")), Rms);
	Rules->GetObjectField(TEXT("tracking"))->SetNumberField(TEXT("maxDeg"), McpCharJson::RoundTo(Max));
	// written
	Rule(TEXT("written"), 1, WriteError <= L.MaxWriteError ? 0 : 1, FString::Printf(TEXT("the baked clip read back within %.2f cm of the simulated pose"), L.MaxWriteError), WriteError);
	Result->SetObjectField(TEXT("rules"), Rules);
	Result->SetNumberField(TEXT("peakEnergy"), McpCharJson::RoundTo(PeakKE, 0.01));
	Result->SetNumberField(TEXT("peakClipEnergy"), McpCharJson::RoundTo(PeakAnim, 0.01));
	Result->SetNumberField(TEXT("hitEnergy"), McpCharJson::RoundTo(HitEnergy, 0.01));
	Result->SetNumberField(TEXT("gravityEnergy"), McpCharJson::RoundTo(Out.GravityEnergy, 0.01));
	Result->SetStringField(TEXT("verdict"), bAll ? TEXT("pass") : TEXT("fail"));
	return bAll;
}
} // namespace McpPhysAnim
