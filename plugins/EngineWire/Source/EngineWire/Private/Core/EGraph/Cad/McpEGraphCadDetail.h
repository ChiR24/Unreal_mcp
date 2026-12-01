// Copyright (c) 2025 EngineWire Contributors
//
// Shared pieces of the CAD decompiler (Public/McpEGraphCad.h): operator names, reading instances and vectors back out
// of e-classes, building terms, and the list solvers.

#pragma once

#include "CoreMinimal.h"
#include "McpEGraphCad.h"

namespace McpEGraphCadDetail
{
#define MCP_CAD_OP(Name) inline const FName Name(TEXT(#Name))
MCP_CAD_OP(Mesh);
MCP_CAD_OP(Vec3);
MCP_CAD_OP(Translate);
MCP_CAD_OP(Rotate);
MCP_CAD_OP(Scale);
MCP_CAD_OP(Union);
MCP_CAD_OP(MapT);
MCP_CAD_OP(MapTR);
MCP_CAD_OP(MapTRS);
MCP_CAD_OP(List);
MCP_CAD_OP(RList);
MCP_CAD_OP(Rep);
MCP_CAD_OP(Tab);
MCP_CAD_OP(Tab2);
MCP_CAD_OP(Polar);
#undef MCP_CAD_OP

/** One instance as the e-graph holds it: the values, and the classes of each part (for lifting without copies). */
struct FInstanceView
{
	FMcpCadInstance Value;
	FMcpEClassId Class = INDEX_NONE;
	FMcpEClassId PClass = INDEX_NONE, RClass = INDEX_NONE, SClass = INDEX_NONE, MeshClass = INDEX_NONE;
	/** (Rotate r (Scale s mesh)) and (Scale s mesh). */
	FMcpEClassId RotateClass = INDEX_NONE, ScaleClass = INDEX_NONE;
};

FMcpTerm VecTerm(const FVector& V);
/** A constant (Vec3 x y z) node of the class. */
bool ReadVec(const FMcpEGraph& Graph, FMcpEClassId Class, FVector& Out);
/** A (Translate (Vec3) (Rotate (Vec3) (Scale (Vec3) (Mesh name)))) node of the class. */
bool ReadInstance(const FMcpEGraph& Graph, FMcpEClassId Class, FInstanceView& Out);
/** Every child of the node read as an instance, or false. */
bool ReadInstances(const FMcpEGraph& Graph, const FMcpENode& Node, TArray<FInstanceView>& Out);

/** (Union ...) of the part's instances, or the one instance itself. */
FMcpEClassId UnionOf(FMcpEGraph& Graph, TConstArrayView<FInstanceView> Part);
/** Unions Made into Class; 1 when that changed the graph. */
int32 Join(FMcpEGraph& Graph, FMcpEClassId Class, FMcpEClassId Made, FName Why);
/** The set along its principal axis, row-major across it, and by angle round its centroid. */
TArray<TArray<FInstanceView>> Orders(TConstArrayView<FInstanceView> Set, double Tolerance);
/** Adds the set's splits by mesh, by equal-step runs of its order and by rings; returns the unions made. */
int32 Partition(FMcpEGraph& Graph, FMcpEClassId Class, const TArray<FInstanceView>& Set, const FMcpCadOptions& Options);

enum class EListKind : uint8
{
	Position,
	Rotation,
	Scale,
};

/** Closed forms that give Values in order within Tolerance (Rep, Tab, Tab2, and Polar for positions), each with the
 *  largest difference it has from Values. */
struct FSolved
{
	FMcpTerm Term;
	double Error = 0.0;
};
TArray<FSolved> Solve(TConstArrayView<FVector> Values, EListKind Kind, double Tolerance, int32 MinRun);

/** The values a list form gives (List, RList, Rep, Tab, Tab2, Polar). */
bool EvaluateList(const FMcpTerm& Term, TArray<FVector>& Out, FString& OutError);

/** Smallest difference between two rotations, in degrees. */
double AngleBetween(const FVector& A, const FVector& B);
} // namespace McpEGraphCadDetail
