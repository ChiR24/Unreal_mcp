// Copyright (c) 2025 EngineWire Contributors

#include "Rig/McpRigDna.h"

#if MCP_HAS_RIGLOGIC
#include "DNAReader.h"
#include "DNAUtils.h"
#include "RigInstance.h"
#include "RigLogic.h"
#include "dna/BinaryStreamWriter.h"
#include "trio/streams/MemoryStream.h"

namespace McpRig
{
namespace
{
/** A raw control the RigLogic anim node fills from a driver joint's rotation (FDNAIndexMapping's naming): a quaternion
 *  component, in [-1, 1]. */
bool DriverJointControl(const FString& Name)
{
	for (const TCHAR* Suffix : {TEXT(".x"), TEXT(".y"), TEXT(".z"), TEXT(".w"), TEXT(".qx"), TEXT(".qy"), TEXT(".qz"), TEXT(".qw")})
		if (Name.EndsWith(Suffix, ESearchCase::CaseSensitive)) return true;
	return false;
}

void ReadInputRanges(const IDNAReader& R, FBehavior& Out)
{
	const int32 Raw = R.GetRawControlCount(), Psd = R.GetPSDCount(), Ml = R.GetMLControlCount(), Rbf = R.GetRBFPoseControlCount();
	const int32 Cols = FMath::Max3(int32(R.GetJointColumnCount()), Raw + Psd + Ml + Rbf, Out.InputCount);
	const FVector2d Unbounded(-UE_DOUBLE_BIG_NUMBER, UE_DOUBLE_BIG_NUMBER);
	Out.InputRanges.Init(Unbounded, Cols);
	for (int32 C = 0; C < Raw; ++C)
	{
		const bool bDriver = DriverJointControl(R.GetRawControlName(uint16(C)));
		Out.InputRanges[C] = bDriver ? FVector2d(-1.0, 1.0) : FVector2d(0.0, 1.0);
		(bDriver ? Out.DriverControls : Out.CurveControls) += 1;
	}
	// PSDs: each output's inputs and the product of its weights, as RigLogic's PSD net builds them.
	const TArrayView<const uint16> Rows = R.GetPSDRowIndices(), Columns = R.GetPSDColumnIndices();
	const TArrayView<const float> Values = R.GetPSDValues();
	TMap<int32, TPair<double, TArray<int32>>> Psds;
	for (int32 I = 0; I < FMath::Min3(Rows.Num(), Columns.Num(), Values.Num()); ++I)
	{
		TPair<double, TArray<int32>>* P = Psds.Find(Rows[I]);
		if (!P) P = &Psds.Add(Rows[I], TPair<double, TArray<int32>>(1.0, TArray<int32>()));
		P->Key *= Values[I];
		P->Value.Add(Columns[I]);
	}
	TArray<uint8> State;
	State.Init(0, Cols);
	TFunction<FVector2d(int32)> Range = [&](int32 C) -> FVector2d
	{
		if (!Out.InputRanges.IsValidIndex(C)) return Unbounded;
		const TPair<double, TArray<int32>>* P = Psds.Find(C);
		if (!P || State[C] == 2) return Out.InputRanges[C];
		if (State[C] == 1) return Unbounded;  // a cycle: no bound
		State[C] = 1;
		TArray<FVector2d> In;
		for (const int32 I : P->Value) In.Add(Range(I));
		Out.InputRanges[C] = PsdRange(P->Key, In);
		State[C] = 2;
		return Out.InputRanges[C];
	};
	for (int32 C = Raw; C < FMath::Min(Cols, Raw + Psd); ++C)
	{
		Range(C);
		++Out.PsdControls;
	}
	// Machine-learned and RBF outputs keep no bound.
	Out.MlControls = Ml;
	Out.RbfControls = Rbf;
}
} // namespace

bool ReadBehavior(const IDNAReader& R, FBehavior& Out, FString& Why)
{
	Out = FBehavior();
	Out.LodCount = R.GetLODCount();
	Out.InputCount = R.GetJointColumnCount();
	const int32 Joints = R.GetJointCount();
	if (Joints == 0 || Out.LodCount == 0)
	{
		Why = TEXT("the DNA has no joints or no LODs");
		return false;
	}
	for (int32 J = 0; J < Joints; ++J)
	{
		Out.JointNames.Add(R.GetJointName(uint16(J)));
		const int32 P = R.GetJointParentIndex(uint16(J));
		Out.Parents.Add(P == J || P >= Joints ? INDEX_NONE : P);
	}
	for (int32 L = 0; L < Out.LodCount; ++L) Out.LodJoints.Add(TArray<uint16>(R.GetJointIndicesForLOD(uint16(L))));
	for (int32 G = 0; G < R.GetJointGroupCount(); ++G)
	{
		FGroup& Group = Out.Groups.AddDefaulted_GetRef();
		Group.Lods = TArray<uint16>(R.GetJointGroupLODs(uint16(G)));
		Group.Inputs = TArray<uint16>(R.GetJointGroupInputIndices(uint16(G)));
		Group.Outputs = TArray<uint16>(R.GetJointGroupOutputIndices(uint16(G)));
		Group.Values = TArray<float>(R.GetJointGroupValues(uint16(G)));
		Group.Joints = TArray<uint16>(R.GetJointGroupJointIndices(uint16(G)));
		if (Group.Values.Num() != Group.Inputs.Num() * Group.Outputs.Num())
		{
			Why = FString::Printf(TEXT("joint group %d holds %d values for %d x %d"), G, Group.Values.Num(), Group.Outputs.Num(), Group.Inputs.Num());
			return false;
		}
	}
	ReadInputRanges(R, Out);
	return true;
}

void ReadMesh(const IDNAReader& R, int32 Index, bool bBlendShapes, FMesh& Out)
{
	const uint16 M = uint16(Index);
	Out = FMesh();
	Out.Name = R.GetMeshName(M);
	const TArrayView<const float> X = R.GetVertexPositionXs(M), Y = R.GetVertexPositionYs(M), Z = R.GetVertexPositionZs(M);
	for (int32 V = 0; V < X.Num(); ++V) Out.Positions.Add(FVector3f(X[V], Y[V], Z[V]));
	Out.Skin.SetNum(Out.Positions.Num());
	const uint32 Weighted = FMath::Min(R.GetSkinWeightsCount(M), uint32(Out.Positions.Num()));
	for (uint32 V = 0; V < Weighted; ++V)
	{
		const TArrayView<const float> W = R.GetSkinWeightsValues(M, V);
		const TArrayView<const uint16> J = R.GetSkinWeightsJointIndices(M, V);
		for (int32 I = 0; I < FMath::Min(W.Num(), J.Num()); ++I)
			if (W[I] > 0.f) Out.Skin[V].Add({J[I], W[I]});
	}
	for (uint32 F = 0; F < R.GetFaceCount(M); ++F)
	{
		const TArrayView<const uint32> Layouts = R.GetFaceVertexLayoutIndices(M, F);
		TArray<int32> Corners;
		for (const uint32 L : Layouts) Corners.Add(R.GetVertexLayout(M, L).Position);
		for (int32 I = 2; I < Corners.Num(); ++I) Out.Triangles.Add(FIntVector3(Corners[0], Corners[I - 1], Corners[I]));
	}
	if (!bBlendShapes) return;
	for (uint16 T = 0; T < R.GetBlendShapeTargetCount(M); ++T)
	{
		Out.TargetChannels.Add(R.GetBlendShapeChannelIndex(M, T));
		Out.TargetVertices.Add(TArray<uint32>(R.GetBlendShapeTargetVertexIndices(M, T)));
		const TArrayView<const float> DX = R.GetBlendShapeTargetDeltaXs(M, T), DY = R.GetBlendShapeTargetDeltaYs(M, T), DZ = R.GetBlendShapeTargetDeltaZs(M, T);
		TArray<FVector3f>& D = Out.TargetDeltas.AddDefaulted_GetRef();
		for (int32 I = 0; I < DX.Num(); ++I) D.Add(FVector3f(DX[I], DY[I], DZ[I]));
	}
}

TSharedPtr<IDNAReader> WriteBehavior(const IDNAReader& Source, const FBehavior& Rig, TArray<uint8>& Bytes, FString& Code, FString& Why)
{
	Code = TEXT("WRITE_FAILED");
	if (!Source.Unwrap())
	{
		Why = TEXT("this DNA has no RigLogic reader behind it to copy from (a skeletal-mesh-backed DNA)");
		return nullptr;
	}
	trio::MemoryStream* Stream = trio::MemoryStream::create();
	dna::BinaryStreamWriter* Writer = dna::BinaryStreamWriter::create(Stream);
	Writer->setFrom(Source.Unwrap(), dna::DataLayer::All);
	for (int32 G = 0; G < Rig.Groups.Num(); ++G)
	{
		const FGroup& Group = Rig.Groups[G];
		Writer->setJointGroupLODs(uint16(G), Group.Lods.GetData(), uint16(Group.Lods.Num()));
		Writer->setJointGroupInputIndices(uint16(G), Group.Inputs.GetData(), uint16(Group.Inputs.Num()));
		Writer->setJointGroupOutputIndices(uint16(G), Group.Outputs.GetData(), uint16(Group.Outputs.Num()));
		Writer->setJointGroupValues(uint16(G), Group.Values.GetData(), uint32(Group.Values.Num()));
		Writer->setJointGroupJointIndices(uint16(G), Group.Joints.GetData(), uint16(Group.Joints.Num()));
	}
	Writer->clearJointIndices();
	Writer->clearLODJointMappings();
	for (int32 L = 0; L < Rig.LodJoints.Num(); ++L)
	{
		Writer->setJointIndices(uint16(L), Rig.LodJoints[L].GetData(), uint16(Rig.LodJoints[L].Num()));
		Writer->setLODJointMapping(uint16(L), uint16(L));
	}
	Writer->write();
	dna::BinaryStreamWriter::destroy(Writer);
	Stream->open();
	Stream->seek(0);
	Bytes.SetNumUninitialized(int64(Stream->size()));
	const size_t Read = Bytes.Num() ? Stream->read(reinterpret_cast<char*>(Bytes.GetData()), size_t(Bytes.Num())) : 0;
	Stream->close();
	trio::MemoryStream::destroy(Stream);
	if (Bytes.Num() == 0 || Read != size_t(Bytes.Num()))
	{
		Why = FString::Printf(TEXT("RigLogic's DNA writer produced %lld bytes, of which %llu could be taken. Nothing was changed."), int64(Bytes.Num()), uint64(Read));
		return nullptr;
	}
	// Written: what follows is reading those bytes back.
	TSharedPtr<IDNAReader> Out = LoadDNAFromBuffer(&Bytes, FDNAConfig::Source());
	if (!Out.IsValid())
	{
		Code = TEXT("READ_BACK_FAILED");
		Why = FString::Printf(TEXT("the pruned DNA was written (%lld bytes) and does not read back. Nothing was changed."), int64(Bytes.Num()));
	}
	return Out;
}
} // namespace McpRig
#endif
