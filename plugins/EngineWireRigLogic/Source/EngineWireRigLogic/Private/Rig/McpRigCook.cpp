// Copyright (c) 2025 EngineWire Contributors

#include "Rig/McpRigProfile.h"

#if MCP_HAS_RIGLOGIC
#include "DNAReader.h"
#include "HAL/PlatformTime.h"
#include "Math/RandomStream.h"
#include "Rig/McpRigProve.h"
#include "RigInstance.h"
#include "RigLogic.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"

namespace McpRig
{
namespace
{
FString CookPrecisionName(const FRigLogic& R)
{
	return R.GetConfiguration().FloatingPointTypePerPlatform.GetEnumValue() == ERigLogicFloatingPointType::HalfFloat ? TEXT("half") : TEXT("float");
}
} // namespace

FCookProof ProveCooking(const TSharedPtr<IDNAReader>& Reader, const FRigLogicConfiguration& Config, const FBehavior& Rig, const TArray<double>& Reaches, int32 Runs, int32 Seed)
{
	FCookProof P;
	TUniquePtr<FRigLogic> FromDna;
	double Best = TNumericLimits<double>::Max();
	for (int32 R = 0; R < Runs; ++R)
	{
		const double T = FPlatformTime::Seconds();
		FromDna = MakeUnique<FRigLogic>(Reader.Get(), Config);
		Best = FMath::Min(Best, FPlatformTime::Seconds() - T);
	}
	P.FromDnaMicros = Best * 1e6;
	TArray<uint8> State;
	FMemoryWriter Writer(State);
	FromDna->Dump(&Writer);
	P.StateBytes = State.Num();
	TUniquePtr<FRigLogic> FromState;
	Best = TNumericLimits<double>::Max();
	for (int32 R = 0; R < Runs; ++R)
	{
		FMemoryReader In(State);
		const double T = FPlatformTime::Seconds();
		FromState = MakeUnique<FRigLogic>(&In, Config);
		Best = FMath::Min(Best, FPlatformTime::Seconds() - T);
	}
	P.FromStateMicros = Best * 1e6;
	P.bRestored = FromState.IsValid() && FromState->GetLODCount() == FromDna->GetLODCount();
	if (!P.bRestored) return P;
	P.BuiltPrecision = CookPrecisionName(*FromDna);
	P.RestoredPrecision = CookPrecisionName(*FromState);
	// RigLogic from the DNA at the precision the state restores to.
	FRigLogicConfiguration Same = Config;
	Same.FloatingPointTypePerPlatform = FromState->GetConfiguration().FloatingPointTypePerPlatform;
	TUniquePtr<FRigLogic> AtRestored = MakeUnique<FRigLogic>(Reader.Get(), Same);
	FRigInstance Built(FromDna.Get()), Cooked(FromState.Get()), Twin(AtRestored.Get());
	FRandomStream Rng(Seed);
	TArray<float> C;
	const int32 Joints = Rig.JointNames.Num();
	TArray<double> E;
	for (int32 L = 0; L < FromDna->GetLODCount(); ++L)
	{
		Built.SetLOD(uint16(L));
		Cooked.SetLOD(uint16(L));
		Twin.SetLOD(uint16(L));
		double Moved = 0.0;
		for (int32 S = 0; S < 8; ++S)
		{
			RandomControls(Rng, Rig.InputRanges, Built.GetRawControlCount(), 0.15, C);
			for (int32 I = 0; I < Built.GetRawControlCount(); ++I)
			{
				Built.SetRawControl(uint16(I), C[I]);
				Cooked.SetRawControl(uint16(I), C[I]);
				Twin.SetRawControl(uint16(I), C[I]);
			}
			FromDna->Calculate(&Built);
			FromState->Calculate(&Cooked);
			AtRestored->Calculate(&Twin);
			const TArrayView<const float> JB = Built.GetJointOutputs(), JC = Cooked.GetJointOutputs(), JT = Twin.GetJointOutputs();
			const TArrayView<const float> BC = Cooked.GetBlendShapeOutputs(), BT = Twin.GetBlendShapeOutputs();
			P.ExactGap += JC.Num() == JT.Num() && JC.Num() == JB.Num() && BC.Num() == BT.Num() ? 0.0 : 1.0;
			for (int32 I = 0; I < FMath::Min(JC.Num(), JT.Num()); ++I) P.ExactGap = FMath::Max(P.ExactGap, double(FMath::Abs(JC[I] - JT[I])));
			for (int32 I = 0; I < FMath::Min(BC.Num(), BT.Num()); ++I) P.ExactGap = FMath::Max(P.ExactGap, double(FMath::Abs(BC[I] - BT[I])));
			// Joint outputs are 10 per joint: translation, rotation quaternion (x, y, z, w), scale.
			E.Init(0.0, Joints);
			for (int32 J = 0; J < Joints && (J + 1) * 10 <= FMath::Min(JB.Num(), JC.Num()); ++J)
			{
				const float* A = JB.GetData() + J * 10;
				const float* B = JC.GetData() + J * 10;
				const double Dt = FVector(A[0] - B[0], A[1] - B[1], A[2] - B[2]).Size();
				const double Angle = FQuat(A[3], A[4], A[5], A[6]).GetNormalized().AngularDistance(FQuat(B[3], B[4], B[5], B[6]).GetNormalized());
				const double Ds = FMath::Max3(FMath::Abs(A[7] - B[7]), FMath::Abs(A[8] - B[8]), FMath::Abs(A[9] - B[9]));
				const double Reach = Reaches.IsValidIndex(J) ? Reaches[J] : 0.0;
				E[J] = Dt + Reach * (Chord(1.0, Angle) + Ds);
			}
			for (int32 J = 0; J < Joints; ++J)
			{
				double Sum = 0.0;
				for (int32 K = J, Guard = 0; K >= 0 && Guard <= Joints; K = Rig.Parents.IsValidIndex(K) ? Rig.Parents[K] : -1, ++Guard) Sum += E[K];
				Moved = FMath::Max(Moved, Sum);
			}
			++P.Samples;
		}
		P.LodMoved.Add(Moved);
	}
	return P;
}
} // namespace McpRig
#endif
