// Copyright (c) 2025 EngineWire Contributors

#if MCP_HAS_EIGEN_HEADERS
#pragma once

#include "CoreMinimal.h"

// The vibration modes of a solid, by the finite element method on its voxels (O'Brien, Shen and Gatchalian 2002;
// James, Barbic and Pai 2006 build modal sound the same way): every solid voxel is a trilinear hexahedron of linear
// isotropic elasticity whose bending is freed from shear locking by Wilson's incompatible modes (Wilson, Taylor,
// Doherty and Ghaboussi 1973; the nine extra modes condensed out element by element), its mass lumped onto its eight
// corners. All voxels are the same cube, so one element stiffness serves them all; a voxel the surface cuts keeps its
// stiffness and mass in proportion to the share of it inside (the finite cell method, Parvizian, Duester and Rank
// 2007), so the body's mass and its sections' stiffness follow the surface rather than the voxels' stairs. The free body's generalized
// eigenproblem K phi = lambda M phi is solved for its lowest modes by Lanczos iteration on the shift-inverted operator
// M^1/2 (K - sigma M)^-1 M^1/2 (Ericsson and Ruhe 1980), with full reorthogonalization and the shifted stiffness
// factored once (sparse LDL^T, approximate minimum degree ordering); the six rigid-body modes at zero are left out.
namespace McpModalFem
{
struct FMaterial
{
    FString Name;
    double YoungPa = 0.0;
    double Poisson = 0.0;
    double DensityKgM3 = 0.0;
    double LossFactor = 0.0; // structural damping: each mode decays at pi f eta (amplitude, 1/s)
};

/** Engineering values (Cremer, Heckl and Petersson, Structure-Borne Sound, 3rd ed., tables 3.1 and 3.2). */
const TArray<FMaterial>& Materials();
const FMaterial* FindMaterial(const FString& Name);

struct FVoxels
{
    int32 X = 0, Y = 0, Z = 0;
    double SizeM = 0.0;           // edge of one voxel
    FVector Origin = FVector::ZeroVector; // corner of voxel (0, 0, 0), cm, in the space the caller voxelized in
    TArray<bool> Solid;           // X * Y * Z, x fastest
    TArray<float> Fill;           // the share of each voxel inside the body (empty: every solid voxel full)

    bool IsSolid(int32 I, int32 J, int32 K) const
    {
        return I >= 0 && J >= 0 && K >= 0 && I < X && J < Y && K < Z && Solid[(K * Y + J) * X + I];
    }
    int32 Count() const;
};

struct FMode
{
    double Hz = 0.0;
    TArray<FVector3d> Shape; // mass-normalized displacement per node (kg^-1/2)
};

struct FResult
{
    TArray<FMode> Modes;              // lowest first, rigid modes left out
    TArray<FIntVector> Nodes;         // grid corner of each node
    int32 Dofs = 0;
    int32 RigidModes = 0;
    double MassKg = 0.0;
    double LargestResidual = 0.0;     // ||K phi - lambda M phi|| / ||lambda M phi|| over the modes returned
};

/** The lowest Count elastic modes of the voxels as a free body. */
bool Solve(const FVoxels& Voxels, const FMaterial& Material, int32 Count, FResult& Out, FString& OutError);
} // namespace McpModalFem

#endif
