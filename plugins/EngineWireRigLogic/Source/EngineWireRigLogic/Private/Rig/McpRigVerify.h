// Copyright (c) 2025 EngineWire Contributors
#pragma once

// The checks of verify_rig_performance, each a rule over the rig evaluated through RigLogic.
// - Responses are measured in one unit, cm: a joint's translation as it is, its rotation as the chord it moves the
//   farthest point it carries (along its axis), its scale delta times that reach, and a blend shape channel's weight times its largest vertex
//   delta. So "how far an expression moves the face" compares joints and blend shapes alike.
// - Expressions are GUI controls swept from rest (0) to each end of their GUI-to-raw range, each end its own
//   expression, through the DNA's own GUI-to-raw mapping and corrective (PSD) stage.

#include "Rig/McpRigSource.h"

#if MCP_HAS_RIGLOGIC
class FJsonObject;
class USkeletalMesh;

namespace McpRig
{
struct FScale
{
	TArray<double> JointReach;
	TArray<double> ShapeReach;
};

/** Reach per joint (the neutral joints and the vertices of any LOD it carries) and per blend shape channel. */
FScale MeasureScale(const FBehavior& Rig, const FEval& Eval, const FGeometry& Geometry, int32 Channels);

/** The last run's outputs as one cm vector (9 per joint, then one per channel). */
void Response(const FEval& Eval, const FScale& Scale, TArray<float>& Out);

struct FExpression
{
	int32 Control = INDEX_NONE;
	float Value = 0.f;
};

/** Each GUI control's ends, as expressions (an end at 0 is none). */
TArray<FExpression> Expressions(const FEval& Eval);

/** Saturation and agonist conflicts over the expressions, as rules into Rules with their findings into Report.
 *  Steps per sweep; a plateau is the end of a sweep that moves less than 1% of the sweep's mean step, failing when
 *  longer than PlateauLimit of the sweep; a conflict is two expressions of different controls whose responses point
 *  apart (cosine below -CosLimit) and together cancel at least CancelLimit of the larger. */
int32 CheckExpressions(FEval& Eval, const FScale& Scale, const TArray<FString>& GuiNames, int32 Steps, double PlateauLimit, double CosLimit, double CancelLimit,
	FJsonObject& Rules, FJsonObject& Report);

/** Eyelid-eyeball and lip-teeth contact: skin vertices in each zone (within ZoneRadius of the eye or teeth mesh at
 *  rest) deformed with the target over the expressions, Random random settings and Frames (raw control settings, a
 *  performance's), their signed depth against the
 *  target's nearest triangles from a spatial hash; a vertex fails when it goes deeper than at rest by Tolerance. */
int32 CheckContact(FEval& Eval, const TArray<FString>& GuiNames, const FGeometry& Geometry, int32 Lod, const TArray<FString>& Skin, const TArray<FString>& Eyes, const TArray<FString>& Teeth,
	double ZoneRadius, double Tolerance, int32 Random, int32 Seed, const TArray<TArray<float>>& Frames, FJsonObject& Rules, FJsonObject& Report);

/** Per LOD p95 of one frame of the face over Samples random raw control settings (each curve-fed control on with
 *  probability 0.15, uniform in its range): RigLogic's own anim node (FAnimNode_RigLogic) evaluated on the LOD's
 *  bones of Mesh (or, with none, of a transient skeleton of the DNA's joints) plus the component-space pose, and the
 *  crowd gate: the sum over LODs of Crowd[l] x p95 within BudgetMs. RigLogic's Calculate alone is reported beside it. */
int32 CheckBudget(FEval& Eval, const FBehavior& Rig, const TSharedPtr<IDNAReader>& Reader, USkeletalMesh* Mesh, const TArray<TArray<float>>& Frames, const TArray<int32>& Crowd, double BudgetMs,
	int32 Samples, int32 Seed, FJsonObject& Rules, FJsonObject& Report);

/** The raw controls RigLogic's anim node reads from animation curves (driver-joint controls come from the pose), and
 *  the curve names it reads them by (object_attribute). */
void CurveControls(const IDNAReader& Reader, const FBehavior& Rig, int32 Raw, TArray<int32>& Controls, TArray<FName>& Names);

/** LiveLink Face: the rig's curve-fed controls against the properties a MetaHuman Live Link Face subject streams (the
 *  raw controls of MetaHuman's GUI-to-raw conversion), and Samples random frames streamed through Live Link's remap
 *  asset (ULiveLinkRemapAsset) into RigLogic's anim node, posing the face as the same values set as curves do. */
int32 CheckLiveLink(FEval& Eval, const FBehavior& Rig, const TSharedPtr<IDNAReader>& Reader, USkeletalMesh* Mesh, int32 Samples, int32 Seed, FJsonObject& Rules, FJsonObject& Report);

/** A MetaHuman Performance's processed frames (UMetaHumanPerformance::GetAnimationData, raw control curves by name) as
 *  raw control settings of the rig, at most MaxFrames spread evenly over the take, with the rules performanceCoverage
 *  (every curve-fed control of the rig is among the frames' curves) and performanceRange (every value within its
 *  control's range). False with Code and Why when Path holds no performance or it has no processed frames. */
bool ReadPerformance(const FString& Path, const IDNAReader& Reader, const FBehavior& Rig, int32 MaxFrames, TArray<TArray<float>>& Frames, FJsonObject& Rules, FJsonObject& Report, FString& Code,
	FString& Why);

/** The DNA's LOD pyramid against a skeletal mesh one to one: as many LODs, every joint the DNA lists at a LOD a bone the
 *  mesh keeps at that LOD and no other bone kept (beyond the list's parents), and (with an actor) its LOD sync component's custom mapping for the mesh's component
 *  monotonic and within the mesh's LODs. */
int32 CheckLodSync(const FBehavior& Rig, USkeletalMesh* Mesh, const FString& ActorName, FJsonObject& Rules, FJsonObject& Report, FString& Code, FString& Why);

/** A skeletal mesh built one to one from the DNA at Path (replacing a skeletal mesh there) through the MetaHuman SDK's
 *  Interchange DNA import, with the DNA attached as its DNA asset user data, and each LOD keeping only the bones Rig
 *  lists there (closed under parents); null with Code (DNA_IMPORT_UNAVAILABLE, ASSET_EXISTS, IMPORT_FAILED) and the
 *  reason. */
USkeletalMesh* BuildSkeletalMesh(const TSharedPtr<IDNAReader>& Reader, const FBehavior& Rig, const FString& Path, FString& Code, FString& Why);
} // namespace McpRig
#endif
