// Copyright (c) 2025 EngineWire Contributors

#pragma once

#include "CoreMinimal.h"
#include "McpEGraph.h"
#include "McpGraphIr.h"
#include "Domains/AssetWorkflow/EGraph/McpIrEGraph.h"

/**
 * Material graphs as e-graph terms (T014, T059, plan engine E4), lowered from the graph IR of a Material or Material
 * Function and written back to it as IR ops.
 *
 * Semantics follow Unreal's HLSL material translator, checked against its source: an unwired A or B of Add, Subtract,
 * Multiply, Divide, Min or Max is its ConstA or ConstB; Sine and Cosine multiply by 2 pi / Period when Period > 0;
 * Power is PositiveClampedPow (0 for a base at or below 2.98e-8, pow otherwise) and an exponent of 1 or 0 is folded
 * by the translator; OneMinus is 1 - x; a Clamp's mode makes it a clamp, a max or a min; a scalar broadcasts against a
 * vector. Math whose inputs are all constants or parameters is computed on the CPU as a uniform expression (the
 * preshader), so it costs the pixel shader nothing: the analysis marks such classes Uniform and the cost model prices
 * them at zero. World-space positions are large-world (double) values, whose sums the translator emits as WSAdd: the
 * analysis marks them Lwc and the reassociating rules leave them alone.
 *
 * Every expression the lowering does not model (texture samples, parameters, function calls, custom HLSL, scene
 * inputs) is an opaque node: X:<class> over a key symbol (class, settings, output) and its inputs, so its inputs are
 * still simplified, and two such expressions with the same settings and inputs are one class (they compute the same
 * value: material expressions are pure per pixel).
 */
namespace McpMaterialEGraph
{
enum EFlag : uint32
{
	/** Computable from constants and parameters only: folded into the preshader by the translator. */
	Uniform = 1u << 0,
	/** A large-world (double precision) value, such as an absolute world position. */
	Lwc = 1u << 1,
};

class FAnalysis final : public IMcpEGraphAnalysis
{
public:
	virtual void Make(const FMcpEGraph& Graph, const FMcpENode& Node, FMcpEClassData& Out) const override;
	virtual FMcpTerm ConstantTerm(const FMcpEClassData& Data) const override;
	/** One zero: shader compilers fold x * 0 to 0 and do not keep the sign of zero. */
	virtual bool SignedZero() const override { return false; }
};

/** The analysis every material e-graph uses (stateless). */
const FAnalysis& Analysis();

/** Width of an expression output (1-4), 0 when unknown, from the live expression when the caller has one. */
using FWidthOf = TFunction<int32(const FString& Node, int32 Output)>;

struct FLowerOptions
{
	/** Parameter default values are part of an opaque key. Off, two parameters that differ only in their default are
	 *  one value: what a material instance of a shared parent could set (find_equivalent_materials' second tier). */
	bool bParameterDefaultsInKey = true;
	/** When set, every constant the graph holds (a Constant expression, a component of a Constant2/3/4Vector, the
	 *  ConstA/ConstB-style value of an input left unwired) is lowered by this instead of as a number: Node and Prop
	 *  name where the value lives, Pin the input it feeds (empty for a constant expression), Component its index. The
	 *  shared-parent search lowers each site as a symbol of its own, so a material is a pattern over its constants. */
	TFunction<FMcpEClassId(FMcpEGraph& Graph, const FString& Node, const FString& Prop, const FString& Pin, int32 Component, double Value)> Site;
};

/** Lowers the asset's Expressions graph into Graph (which may already hold other materials: classes are shared, so
 *  equal values across assets are one class). False with an error when the document is not a material one. */
bool Lower(const FMcpIrDocument& Document, const FWidthOf& WidthOf, FMcpEGraph& Graph, McpIrEGraph::FLowering& Out, FString& OutError,
	const FLowerOptions& Options = FLowerOptions());

struct FRuleOptions
{
	/** Rules that hold in real arithmetic but not bit-for-bit in IEEE floats (x * 0 = 0, x - x = 0, x / c = x * (1/c),
	 *  reassociation, distribution). The shader compilers already apply most of them; on by default. */
	bool bFastMath = true;
};

TArray<FMcpRewrite> Rules(const FRuleOptions& Options = FRuleOptions());

/** The subset of Rules the shader compiler itself applies: saturating under these and extracting gives the material
 *  as the compiler emits it, the baseline a rewrite must beat (a gain the compiler makes anyway is no gain). */
TArray<FMcpRewrite> CompilerRules();

/** Pixel-shader cost per operator, measured (calibrate_material_costs) or the defaults. */
struct FCostModel
{
	TMap<FName, double> Ops;
	/** Opaque expressions by class name. */
	TMap<FString, double> Opaque;
	double DefaultOp = 1.0;
	double DefaultOpaque = 1.0;
	/** Paid per expression node, so between equal shader costs the graph with fewer nodes wins. */
	double PerNode = 0.01;
	bool bMeasured = false;
	FString Source;
};

FCostModel DefaultCosts();
FMcpNodeCost CostFunction(const FCostModel& Model);

struct FWriteOptions
{
	/** Keep parameter expressions that no longer feed anything (material instances keep their overrides). */
	bool bKeepParameters = true;
	/** Classes to compute per vertex and read per pixel through a Vertex Interpolator (Interpolate/McpMaterialInterpolate.h). */
	TSet<FMcpEClassId> Interpolate;
};


/** Ops that make the asset compute the extracted choice. */
bool Write(const FMcpIrDocument& Document, const FMcpEGraph& Graph, const McpIrEGraph::FLowering& Lowering, const FMcpExtraction& Extraction,
	const FWriteOptions& Options, TArray<FMcpIrOp>& OutOps, McpIrEGraph::FWriteStats& OutStats, FString& OutError);

/** Opaque operator name for an expression class (X:MaterialExpressionTextureSample). */
FName OpaqueOp(const FString& ClassName);
bool IsOpaqueOp(FName Op);
} // namespace McpMaterialEGraph
