// Copyright (c) 2025 EngineWire Contributors

#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Features/IModularFeature.h"
#include "Features/IModularFeatures.h"

class USkeletalMesh;

/**
 * The Character pack's two solvers whose code links an optional engine plugin: the modular rig assembly (Control Rig's
 * modular rig controller, in the EngineWireModularRig module) and the foot lock's Full Body IK solve (the IK Rig's, in
 * EngineWireFullBodyIK). Each is a module of its own that EngineWire's StartupModule loads only where that plugin's
 * module loads, and that registers its solver here when its engine has the API, so the Character pack, which loads in
 * every project, links neither plugin. The pack reads the mesh or clip and plans (the skeleton, its chains, the foot
 * plan), hands the solver plain data, and refuses the action when no solver is registered. Game thread only.
 */
namespace McpRig
{
/** A bone in reference pose: its parent's index, its transform relative to the parent and in the mesh's space. */
struct FBone
{
	FName Name;
	int32 Parent = INDEX_NONE;
	FTransform Local;       // reference pose, relative to the parent
	FTransform Component;   // reference pose, in the mesh's space
};

/** A skeleton in reference pose; Component is filled from Local by Resolve. */
struct FSkeleton
{
	TArray<FBone> Bones;

	void Resolve()
	{
		for (int32 I = 0; I < Bones.Num(); ++I)
		{
			FBone& B = Bones[I];
			B.Component = Bones.IsValidIndex(B.Parent) && B.Parent < I ? B.Local * Bones[B.Parent].Component : B.Local;
		}
	}

	TArray<int32> Children(int32 Bone) const
	{
		TArray<int32> Out;
		for (int32 I = 0; I < Bones.Num(); ++I)
		{
			if (Bones[I].Parent == Bone) Out.Add(I);
		}
		return Out;
	}

	int32 Find(FName Name) const
	{
		for (int32 I = 0; I < Bones.Num(); ++I)
		{
			if (Bones[I].Name == Name) return I;
		}
		return INDEX_NONE;
	}
};

/** A limb of the skeleton, found by its shape: the chain of bones a rig module drives. */
struct FChain
{
	FString Kind;               // spine, neck, shoulder, arm, leg, finger, tail, chain
	TArray<int32> Bones;        // from its start to its end
	int32 Parent = INDEX_NONE;  // the chain it hangs from
	int32 Side = 0;             // -1, 0, 1 across the mirror plane, or between paired limbs where the mesh has none (0: midline)
};

/** A Modular Control Rig to assemble at OutPath for Mesh, one module per chain under a root module. */
struct FModularRigRequest
{
	USkeletalMesh* Mesh = nullptr;
	FString OutPath;
	FSkeleton Skeleton;
	TArray<FChain> Chains;
	/** Whether the body was read from the mesh's surface; then Lateral, Forward and Up are its axes. */
	bool bAnatomy = false;
	FVector3d Lateral = FVector3d::XAxisVector; // across the mirror plane
	FVector3d Forward = FVector3d::YAxisVector; // the way the feet point
	FVector3d Up = FVector3d::ZAxisVector;
	/** The request as the caller sent it (leftAxis, moduleSettings, save). */
	TSharedPtr<FJsonObject> Payload;
};

/** The assembled rig's answer (Result and Message), or why there is none (Error and Code; with Result too when the rig
 *  was assembled and then discarded, its module rows and proof as the error's detail). */
struct FModularRigResult
{
	TSharedPtr<FJsonObject> Result;
	FString Message;
	FString Error;
	FString Code;
};

class IModularRigSolver : public IModularFeature
{
public:
	static FName FeatureName() { return FName(TEXT("McpModularRigSolver")); }
	virtual ~IModularRigSolver() = default;
	/** Assembles, proves and saves the rig; false with Out.Error and Out.Code, and nothing left at OutPath, when it
	 *  cannot. */
	virtual bool Assemble(const FModularRigRequest& In, FModularRigResult& Out) = 0;
};

/**
 * The foot lock's solve: an IK Rig (the Full Body IK solver from Pelvis, one goal per ankle) run over every key of Input.
 * The rig is made in the transient package under RigPath's name; the caller moves it to RigPath once the clip it solved
 * is known good. Poses are per key, per bone of Mesh's reference skeleton, in component space, and are the caller's,
 * read where they lie; targets are per point, per key, in component space.
 */
struct FFootLockRequest
{
	USkeletalMesh* Mesh = nullptr;
	FString RigPath;
	int32 Iterations = 64;
	int32 Pelvis = 0;
	TArray<FName> Points;                 // ankle then ball of every limb
	TArray<int32> PointBone;
	TArray<bool> bGoal;                   // a goal on this point (an ankle; a ball follows its foot)
	TArray<int32> BallOf;                 // per ankle, the ball of its limb, or INDEX_NONE
	const TArray<TArray<FTransform>>* Input = nullptr;   // the solve's input pose
	const TArray<TArray<FTransform>>* Source = nullptr;  // the clip's own pose: the root's motion and each foot's orientation
	TArray<TArray<FVector3d>> Target;     // where each point is driven
	TArray<TArray<double>> Weight;        // how hard it is held, 0 to 1
};

struct FFootLockResult
{
	UObject* Rig = nullptr;               // the IK Rig made, in the transient package
	TArray<TArray<FTransform>> Output;    // per key, per bone, component space
	int32 Goals = 0;
	double Residual = 0.0;                // the farthest a fully held point ends from its target, cm
	int32 Point = INDEX_NONE, Key = INDEX_NONE;
	FString Error, Code;
};

class IFullBodyIKSolver : public IModularFeature
{
public:
	static FName FeatureName() { return FName(TEXT("McpFullBodyIKSolver")); }
	virtual ~IFullBodyIKSolver() = default;
	/** The class of the IK Rig the solve makes, for the caller's checks of the path it goes to. */
	virtual UClass* RigClass() const = 0;
	virtual bool SolveFootLock(const FFootLockRequest& In, FFootLockResult& Out) = 0;
};

/** The registered solver of that kind, or null while its module is not loaded (or its engine lacks the API). */
template <class TSolver>
TSolver* FindSolver()
{
	IModularFeatures& Features = IModularFeatures::Get();
	return Features.IsModularFeatureAvailable(TSolver::FeatureName()) ? &Features.GetModularFeature<TSolver>(TSolver::FeatureName()) : nullptr;
}
} // namespace McpRig
