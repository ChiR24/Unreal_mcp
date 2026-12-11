// Copyright (c) 2025 EngineWire Contributors
// Glass optics (build_environment compile_glass, audit_glass): what a glass does to light, from measured data, and the
// caustics it throws, traced.
//  - Index of refraction by the Sellmeier equation n^2 = 1 + sum B_i l^2 / (l^2 - C_i), l in micrometres, with each
//    glass's published coefficients (Schott N-BK7 and N-SF11, Malitson's fused silica, Malitson and Dodge's sapphire
//    (ordinary ray), Peter's diamond, Daimon and Masumura's water at 20 C, Sultanova's PMMA and polycarbonate), at the
//    three wavelengths an RGB pipeline stands for (630, 532 and 465 nm), so the red, green and blue caustics fall
//    apart as a prism's do. The Abbe number (n_d - 1) / (n_F - n_C) is reported for the glass.
//  - Reflection by the exact Fresnel equations for unpolarised light (the mean of s and p), total internal reflection
//    past the critical angle, refraction by Snell's law.
//  - Absorption by the Beer-Lambert law: a tint given as the transmittance through a thickness becomes an absorption
//    coefficient per channel, sigma = -ln(T) / d, applied over the path each photon really travels inside.
//  - Caustics by photon tracing (Jensen 1996): photons from the key light over the glass's silhouette, each carrying
//    an equal share of the light's flux through the glass's projected area, each traced per channel through the glass
//    triangles (a bounding volume hierarchy built with the surface area heuristic), split at every surface by Russian
//    roulette on the Fresnel reflectance (unbiased), attenuated inside, and then through the level's collision to the
//    surface it lands on. The landing points are projected along the light onto a plane across it, and the irradiance
//    there is the k-nearest-neighbour density estimate (Loftsgaarden and Quesenberry 1965) read from summed-area tables of
//    photon counts: at each texel the smallest square holding at least k photons.
#pragma once

#include "CoreMinimal.h"

namespace McpGlassOptics {
struct FGlass {
  FString Name;
  TArray<double, TInlineAllocator<4>> B, C; // Sellmeier coefficients, C in square micrometres
  FString Source;
};
bool FindGlass(const FString &Name, FGlass &Out);
TArray<FString> GlassNames();
double Index(const FGlass &Glass, double Micrometres);
// The three wavelengths of the R, G and B channels, micrometres.
constexpr double Wavelengths[3] = {0.630, 0.532, 0.465};
FVector3d IndexRgb(const FGlass &Glass);
double Abbe(const FGlass &Glass);

// Unpolarised Fresnel reflectance at a boundary from index N1 to N2, CosI the cosine of the incidence angle (>= 0);
// 1 past the critical angle.
double Fresnel(double N1, double N2, double CosI);
// Normal-incidence reflectance ((n - 1) / (n + 1))^2 against air.
double F0(double N);
// The refracted direction of unit D through a surface of unit normal Nrm (facing against D), from N1 to N2; false on
// total internal reflection.
bool Refract(const FVector3d &D, const FVector3d &Nrm, double N1, double N2, FVector3d &Out);
FVector3d Reflect(const FVector3d &D, const FVector3d &Nrm);
// Beer-Lambert: the absorption coefficient (per cm) of a channel whose transmittance through Thickness cm is T.
double Absorption(double T, double ThicknessCm);

// Triangles of the glass, world space, outward normals by winding.
struct FTriangles {
  TArray<FVector3d> A, B, C;
};
// Moller-Trumbore: the distance along the ray (Origin, Dir) to triangle I, or a negative on a miss.
double RayTriangle(const FTriangles &Tris, int32 I, const FVector3d &Origin, const FVector3d &Dir);
// Triangles [First, First + Count) of Tris as closed solids: positions within a hundred-thousandth of the surface's size
// of one another are one corner, and every edge between two
// corners is met as often one way as the other, so the surface is closed and wound one way throughout. Each shell (the
// triangles its edges join) is then turned to face out of the solid by the sign of the volume it encloses: outward where
// it lies inside an even number of the others (a solid), inward where inside an odd number (a cavity in one). False with
// OutWhy for an open or inconsistently wound surface. OutVolume: the solid's volume, cavities taken out.
bool CloseShells(FTriangles &Tris, int32 First, int32 Count, double &OutVolume, FString &OutWhy);
// A bounding volume hierarchy over triangles, built top down with binned surface-area-heuristic splits.
class FBvh {
public:
  void Build(const FTriangles &Tris);
  // The nearest hit of the ray (Origin, unit Dir) beyond MinT, triangle SkipTri left out: its distance and triangle;
  // false on a miss.
  bool Trace(const FVector3d &Origin, const FVector3d &Dir, double MinT, double &OutT, int32 &OutTri, int32 SkipTri = -1) const;
  FVector3d Normal(int32 Tri) const;
  FBox3d Bounds() const { return Nodes.Num() ? Nodes[0].Box : FBox3d(ForceInit); }
  int32 Num() const { return Tris ? Tris->A.Num() : 0; }

private:
  struct FNode {
    FBox3d Box;
    int32 Left = -1, Right = -1, First = 0, Count = 0; // a leaf when Left < 0
  };
  TArray<FNode> Nodes;
  TArray<int32> Order;
  const FTriangles *Tris = nullptr;
  int32 BuildNode(int32 First, int32 Count, const TArray<FVector3d> &Centroids, int32 Depth);
};

// One photon's walk through the glass for one channel: where and which way it leaves, its surviving power share, and
// the length it travelled inside. Absorption attenuates the power rather than ending the walk; bLeft is false only for a
// photon that meets the glass again after MaxBounces surfaces (still inside it, or turned back onto it). bEntered: it
// went into the glass (light through it); false for light the glass's outside reflected away.
struct FWalk {
  FVector3d Exit, Dir;
  double Power = 1, Inside = 0;
  int32 Bounces = 0;
  bool bHit = false, bLeft = false, bEntered = false;
};
// Walks a photon entering along Dir from Origin outside the glass. Rand returns uniform [0, 1). From each surface the
// next is found past that surface's own triangle and past the rounding of the coordinates alone, so the far face of a
// slab of any thickness is met; after the last surface allowed, the photon's way out is still looked for.
FWalk Walk(const FBvh &Bvh, const FVector3d &Origin, const FVector3d &Dir, double N, double SigmaPerCm, TFunctionRef<double()> Rand, int32 MaxBounces = 24);

// A k-nearest-neighbour density over a square grid (texels of TexelCm): per texel, the smallest square centred on it, of
// half-side 0, 1, 2, 4, ... texels and last one reaching every texel of the grid, holding at least K photons (Counts),
// its Weights over its area inside the grid; zero where even the whole grid holds fewer. Weights are flux; the result is flux per square cm.
TArray<double> KnnDensity(const TArray<double> &Weights, const TArray<int32> &Counts, int32 Width, int32 Height, double TexelCm, int32 K);
} // namespace McpGlassOptics
