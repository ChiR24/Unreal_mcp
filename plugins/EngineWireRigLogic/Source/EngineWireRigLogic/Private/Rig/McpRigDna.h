// Copyright (c) 2025 EngineWire Contributors
#pragma once

// The engine side of the MetaHuman rig profiles: a DNA read into the plain behaviour of McpRig.h and its meshes, a pruned behaviour written
// back as DNA through RigLogic's own writer, and a rig evaluated through RigLogic (FRigLogic / FRigInstance) with
// its joints composed the way the RigLogic anim node composes them.

#include "Rig/McpRig.h"

#if MCP_HAS_RIGLOGIC
class IDNAReader;
class FRigLogic;
class FRigInstance;

namespace McpRig
{
struct FMesh
{
	FString Name;
	TArray<FVector3f> Positions;
	/** Per vertex: (joint, weight) pairs. */
	TArray<TArray<TPair<uint16, float>>> Skin;
	TArray<FIntVector3> Triangles;
	/** Per blend shape target: its channel, vertices and deltas. */
	TArray<int32> TargetChannels;
	TArray<TArray<uint32>> TargetVertices;
	TArray<TArray<FVector3f>> TargetDeltas;
};

bool ReadBehavior(const IDNAReader& Reader, FBehavior& Out, FString& Why);
/** Mesh Index of the DNA; blend shape targets when asked. */
void ReadMesh(const IDNAReader& Reader, int32 Index, bool bBlendShapes, FMesh& Out);
/** The source DNA with Rig's joint groups and LOD joint lists, as a new reader; Bytes holds the DNA written. Null with
 *  Code WRITE_FAILED when the DNA could not be written, READ_BACK_FAILED when the bytes written do not read back. */
TSharedPtr<IDNAReader> WriteBehavior(const IDNAReader& Source, const FBehavior& Rig, TArray<uint8>& Bytes, FString& Code, FString& Why);

/** A rig evaluated through RigLogic, with no RigLogic pruning of small values. */
class FEval
{
public:
	explicit FEval(const TSharedPtr<IDNAReader>& Reader);
	~FEval();
	bool IsValid() const { return Logic.IsValid(); }
	int32 Lods() const;
	int32 RawControls() const;
	int32 Joints() const { return Parents.Num(); }
	void SetLOD(int32 Lod);
	int32 GuiControls() const;
	/** Raw control values (missing ones 0); returns the cycles RigLogic's Calculate took. */
	uint64 Run(TArrayView<const float> Raw);
	/** GUI control values (missing ones 0) mapped to raw controls through the DNA's GUI-to-raw table, then
	 *  calculated; returns the cycles the mapping and Calculate took together. */
	uint64 RunGui(TArrayView<const float> Gui);
	/** Per GUI control: the range its GUI-to-raw entries cover (0 to 0 for one with none). */
	void GuiRanges(TArray<FVector2f>& Out) const;
	/** Model-space joint transforms of the last run: neutral composed with the deltas for the LOD's joints. */
	void World(TArray<FTransform>& Out) const;
	const TArray<FTransform>& NeutralWorld() const { return Neutral; }
	/** The joints the anim node moves at the current LOD: rows evaluated there, bone kept. */
	const TArray<uint16>& MovedJoints() const { return LodJoints[Lod]; }
	TArrayView<const float> BlendShapes() const;
	TArrayView<const float> JointDeltas() const;

private:
	TSharedPtr<IDNAReader> Reader;
	TUniquePtr<FRigLogic> Logic;
	TUniquePtr<FRigInstance> Instance;
	TArray<int32> Parents;
	TArray<int32> Topo;
	TArray<FTransform> Local;
	TArray<FTransform> Neutral;
	TArray<TArray<uint16>> LodJoints;
	int32 Lod = 0;
};

/** Vertex Index of Mesh skinned by World (against the neutral pose), with blend shape Weights (per channel) added. */
FVector3d Deform(const FMesh& Mesh, int32 Index, const TArray<FTransform>& Skinning, const TArray<FVector3f>& Shaped);
/** Per joint: inverse neutral x world, the skinning transform. */
void SkinningTransforms(const FEval& Eval, const TArray<FTransform>& World, TArray<FTransform>& Out);
/** Mesh positions with the blend shape targets weighted by channel Weights. */
void Shape(const FMesh& Mesh, TArrayView<const float> Weights, TArray<FVector3f>& Out);
} // namespace McpRig
#endif
