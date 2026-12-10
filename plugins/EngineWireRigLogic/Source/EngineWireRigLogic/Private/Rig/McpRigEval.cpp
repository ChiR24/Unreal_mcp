// Copyright (c) 2025 EngineWire Contributors

#include "Rig/McpRigDna.h"

#if MCP_HAS_RIGLOGIC
#include "DNAReader.h"
#include "HAL/PlatformTime.h"
#include "RigInstance.h"
#include "RigLogic.h"

namespace McpRig
{
namespace
{
constexpr int32 Attrs = 10;  // RigLogic's outputs per joint: translation, quaternion (x, y, z, w), scale

FTransform Compose(const float* N, const float* D)
{
	return FTransform(FQuat(N[3], N[4], N[5], N[6]) * FQuat(D[3], D[4], D[5], D[6]), FVector(N[0] + D[0], N[1] + D[1], N[2] + D[2]), FVector(N[7] + D[7], N[8] + D[8], N[9] + D[9]));
}
} // namespace

FEval::FEval(const TSharedPtr<IDNAReader>& InReader) : Reader(InReader)
{
	if (!Reader.IsValid() || !Reader->Unwrap()) return;
	FRigLogicConfiguration Config;
	Config.RotationType = ERigLogicRotationType::Quaternions;
	Config.TranslationPruningThreshold = 0.f;
	Config.RotationPruningThreshold = 0.f;
	Config.ScalePruningThreshold = 0.f;
	Logic = MakeUnique<FRigLogic>(Reader.Get(), Config);
	Instance = MakeUnique<FRigInstance>(Logic.Get());
	const int32 Count = Reader->GetJointCount();
	for (int32 J = 0; J < Count; ++J)
	{
		const int32 P = Reader->GetJointParentIndex(uint16(J));
		Parents.Add(P == J || P >= Count ? INDEX_NONE : P);
	}
	// Parents before children, whatever order the DNA lists them in.
	TArray<bool> Placed;
	Placed.Init(false, Count);
	for (int32 Pass = 0; Topo.Num() < Count && Pass <= Count; ++Pass)
		for (int32 J = 0; J < Count; ++J)
			if (!Placed[J] && (Parents[J] == INDEX_NONE || Placed[Parents[J]]))
			{
				Placed[J] = true;
				Topo.Add(J);
			}
	const TArrayView<const float> N = Logic->GetNeutralJointValues();
	static const float Zero[Attrs] = {0, 0, 0, 0, 0, 0, 1, 0, 0, 0};
	Local.SetNum(Count);
	Neutral.SetNum(Count);
	for (const int32 J : Topo)
	{
		Local[J] = Compose(N.GetData() + J * Attrs, Zero);
		Neutral[J] = Parents[J] == INDEX_NONE ? Local[J] : Local[J] * Neutral[Parents[J]];
	}
	// The joints the anim node moves at each LOD: those with rows evaluated there (RigLogic's variable attributes) whose
	// bones the mesh keeps, the DNA's list for the LOD closed under parents as a bone container always is.
	for (int32 L = 0; L < Logic->GetLODCount(); ++L)
	{
		TSet<uint16> Kept;
		for (const uint16 J : Logic->GetJointIndicesForLOD(uint16(L)))
			for (int32 A = J; A != INDEX_NONE && !Kept.Contains(uint16(A)); A = Parents[A]) Kept.Add(uint16(A));
		TSet<uint16> Moved;
		for (const uint16 Attr : Logic->GetJointVariableAttributeIndices(uint16(L)))
			if (Kept.Contains(uint16(Attr / Attrs))) Moved.Add(uint16(Attr / Attrs));
		TArray<uint16>& List = LodJoints.Add_GetRef(Moved.Array());
		List.Sort();
	}
}

FEval::~FEval() = default;

int32 FEval::Lods() const { return Logic.IsValid() ? Logic->GetLODCount() : 0; }
int32 FEval::RawControls() const { return Instance.IsValid() ? Instance->GetRawControlCount() : 0; }

void FEval::SetLOD(int32 InLod)
{
	Lod = FMath::Clamp(InLod, 0, Lods() - 1);
	Instance->SetLOD(uint16(Lod));
}

uint64 FEval::Run(TArrayView<const float> Raw)
{
	const int32 Count = Instance->GetRawControlCount();
	for (int32 I = 0; I < Count; ++I) Instance->SetRawControl(uint16(I), Raw.IsValidIndex(I) ? Raw[I] : 0.f);
	const uint64 Start = FPlatformTime::Cycles64();
	Logic->Calculate(Instance.Get());
	return FPlatformTime::Cycles64() - Start;
}

int32 FEval::GuiControls() const { return Instance.IsValid() ? Instance->GetGUIControlCount() : 0; }

uint64 FEval::RunGui(TArrayView<const float> Gui)
{
	const int32 Count = Instance->GetGUIControlCount();
	for (int32 I = 0; I < Count; ++I) Instance->SetGUIControl(uint16(I), Gui.IsValidIndex(I) ? Gui[I] : 0.f);
	const uint64 Start = FPlatformTime::Cycles64();
	Logic->MapGUIToRawControls(Instance.Get());
	Logic->Calculate(Instance.Get());
	return FPlatformTime::Cycles64() - Start;
}

void FEval::GuiRanges(TArray<FVector2f>& Out) const
{
	Out.Init(FVector2f(TNumericLimits<float>::Max(), TNumericLimits<float>::Lowest()), GuiControls());
	const TArrayView<const uint16> In = Reader->GetGUIToRawInputIndices();
	const TArrayView<const float> From = Reader->GetGUIToRawFromValues(), To = Reader->GetGUIToRawToValues();
	for (int32 I = 0; I < FMath::Min3(In.Num(), From.Num(), To.Num()); ++I)
		if (Out.IsValidIndex(In[I])) Out[In[I]] = FVector2f(FMath::Min3(Out[In[I]].X, From[I], To[I]), FMath::Max3(Out[In[I]].Y, From[I], To[I]));
	for (FVector2f& R : Out)
		if (R.X > R.Y) R = FVector2f::ZeroVector;
}

void FEval::World(TArray<FTransform>& Out) const
{
	const TArrayView<const float> N = Logic->GetNeutralJointValues();
	const TArrayView<const float> D = Instance->GetJointOutputs();
	TArray<FTransform> L = Local;
	for (const uint16 J : LodJoints[Lod]) L[J] = Compose(N.GetData() + J * Attrs, D.GetData() + J * Attrs);
	Out.SetNum(L.Num());
	for (const int32 J : Topo) Out[J] = Parents[J] == INDEX_NONE ? L[J] : L[J] * Out[Parents[J]];
}

TArrayView<const float> FEval::BlendShapes() const { return Instance->GetBlendShapeOutputs(); }
TArrayView<const float> FEval::JointDeltas() const { return Instance->GetJointOutputs(); }

void SkinningTransforms(const FEval& Eval, const TArray<FTransform>& World, TArray<FTransform>& Out)
{
	const TArray<FTransform>& N = Eval.NeutralWorld();
	Out.SetNum(World.Num());
	for (int32 J = 0; J < World.Num(); ++J) Out[J] = N[J].Inverse() * World[J];
}

void Shape(const FMesh& Mesh, TArrayView<const float> Weights, TArray<FVector3f>& Out)
{
	Out = Mesh.Positions;
	for (int32 T = 0; T < Mesh.TargetChannels.Num(); ++T)
	{
		const float W = Weights.IsValidIndex(Mesh.TargetChannels[T]) ? Weights[Mesh.TargetChannels[T]] : 0.f;
		if (W == 0.f) continue;
		const TArray<uint32>& V = Mesh.TargetVertices[T];
		const TArray<FVector3f>& D = Mesh.TargetDeltas[T];
		for (int32 I = 0; I < FMath::Min(V.Num(), D.Num()); ++I)
			if (Out.IsValidIndex(int32(V[I]))) Out[V[I]] += W * D[I];
	}
}

FVector3d Deform(const FMesh& Mesh, int32 Index, const TArray<FTransform>& Skinning, const TArray<FVector3f>& Shaped)
{
	const FVector P(Shaped.IsValidIndex(Index) ? Shaped[Index] : Mesh.Positions[Index]);
	if (Mesh.Skin[Index].Num() == 0) return P;
	FVector Sum = FVector::ZeroVector;
	double Total = 0.0;
	for (const TPair<uint16, float>& W : Mesh.Skin[Index])
		if (Skinning.IsValidIndex(W.Key))
		{
			Sum += double(W.Value) * Skinning[W.Key].TransformPosition(P);
			Total += W.Value;
		}
	return Total > 0.0 ? Sum / Total : P;
}
} // namespace McpRig
#endif
