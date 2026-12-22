// Copyright (c) 2025 EngineWire Contributors

#include "Bake/McpBake.h"

namespace McpBake
{
void Rasterize(const FVector2d& A, const FVector2d& B, const FVector2d& C, int32 R, TFunctionRef<void(int32, int32, const FVector3d&)> Texel, const std::atomic<bool>* Stop)
{
	const double Den = (B.Y - C.Y) * (A.X - C.X) + (C.X - B.X) * (A.Y - C.Y);
	if (FMath::Abs(Den) < 1e-12) return;
	const int32 X0 = FMath::Max(0, FMath::FloorToInt32(FMath::Min3(A.X, B.X, C.X))), X1 = FMath::Min(R - 1, FMath::CeilToInt32(FMath::Max3(A.X, B.X, C.X)));
	const int32 Y0 = FMath::Max(0, FMath::FloorToInt32(FMath::Min3(A.Y, B.Y, C.Y))), Y1 = FMath::Min(R - 1, FMath::CeilToInt32(FMath::Max3(A.Y, B.Y, C.Y)));
	for (int32 Y = Y0; Y <= Y1; ++Y)
	{
		if (Stop && Stop->load(std::memory_order_relaxed)) return;
		for (int32 X = X0; X <= X1; ++X)
		{
			const FVector2d P(X + 0.5, Y + 0.5);
			const double W0 = ((B.Y - C.Y) * (P.X - C.X) + (C.X - B.X) * (P.Y - C.Y)) / Den;
			const double W1 = ((C.Y - A.Y) * (P.X - C.X) + (A.X - C.X) * (P.Y - C.Y)) / Den;
			const double W2 = 1.0 - W0 - W1;
			if (W0 >= -1e-9 && W1 >= -1e-9 && W2 >= -1e-9) Texel(X, Y, FVector3d(W0, W1, W2));
		}
	}
}

void Dilate(FBakeImage& Image, int32 Rings, bool bNearest, const std::atomic<bool>* Stop)
{
	TArray<int32> Grow;
	for (int32 Ring = 0; Ring < Rings; ++Ring)
	{
		Grow.Reset();
		for (int32 Y = 0; Y < Image.H; ++Y)
		{
			if (Stop && Stop->load(std::memory_order_relaxed)) return;
			for (int32 X = 0; X < Image.W; ++X)
			{
				if (Image.Filled[Y * Image.W + X]) continue;
				bool bNext = false;
				for (int32 Dy = -1; Dy <= 1 && !bNext; ++Dy)
					for (int32 Dx = -1; Dx <= 1 && !bNext; ++Dx)
					{
						const int32 Nx = X + Dx, Ny = Y + Dy;
						bNext = Nx >= 0 && Ny >= 0 && Nx < Image.W && Ny < Image.H && Image.Filled[Ny * Image.W + Nx] == 1;
					}
				if (bNext) Grow.Add(Y * Image.W + X);
			}
		}
		if (Grow.Num() == 0) return;
		// Values come from texels filled before this ring (flag 1); the new ones are flagged 2 until the ring ends.
		for (int32 G = 0; G < Grow.Num(); ++G)
		{
			// A row's worth of texels between checks of the stop flag.
			if (G % Image.W == 0 && Stop && Stop->load(std::memory_order_relaxed)) return;
			const int32 I = Grow[G];
			const int32 X = I % Image.W, Y = I / Image.W;
			float* Out = &Image.Data[I * Image.C];
			int32 Count = 0;
			for (int32 Dy = -1; Dy <= 1; ++Dy)
				for (int32 Dx = -1; Dx <= 1; ++Dx)
				{
					const int32 Nx = X + Dx, Ny = Y + Dy;
					if (Nx < 0 || Ny < 0 || Nx >= Image.W || Ny >= Image.H || Image.Filled[Ny * Image.W + Nx] != 1) continue;
					if (bNearest && Count > 0) continue;
					const float* In = &Image.Data[(Ny * Image.W + Nx) * Image.C];
					for (int32 C = 0; C < Image.C; ++C) Out[C] += In[C];
					++Count;
				}
			for (int32 C = 0; C < Image.C; ++C) Out[C] /= float(FMath::Max(1, Count));
			Image.Filled[I] = 2;
		}
		for (int32 G = 0; G < Grow.Num(); ++G)
		{
			if (G % Image.W == 0 && Stop && Stop->load(std::memory_order_relaxed)) return;
			Image.Filled[Grow[G]] = 1;
		}
	}
}

TArray<int32> NearestFilled(const FBakeImage& Image, const std::atomic<bool>* Stop)
{
	auto Stopped = [Stop]() { return Stop && Stop->load(std::memory_order_relaxed); };
	const int32 W = Image.W, H = Image.H;
	// Per column, the row of the nearest filled texel in that column (two sweeps), or INDEX_NONE.
	TArray<int32> Col;
	Col.Init(INDEX_NONE, W * H);
	for (int32 X = 0; X < W; ++X)
	{
		if (Stopped()) return Col;
		for (int32 Y = 0, Last = INDEX_NONE; Y < H; ++Y)
		{
			if (Image.Filled[Y * W + X]) Last = Y;
			Col[Y * W + X] = Last;
		}
		for (int32 Y = H - 1, Last = INDEX_NONE; Y >= 0; --Y)
		{
			if (Image.Filled[Y * W + X]) Last = Y;
			const int32 Up = Col[Y * W + X];
			if (Last != INDEX_NONE && (Up == INDEX_NONE || Last - Y < Y - Up)) Col[Y * W + X] = Last;
		}
	}
	// Per row, the lower envelope of the parabolas (x - q)^2 + g(q)^2 over the columns q holding a filled texel
	// (Felzenszwalb and Huttenlocher), keeping which column wins: the exact Euclidean feature transform.
	TArray<int32> Out;
	Out.Init(INDEX_NONE, W * H);
	TArray<int32> V;
	TArray<double> Z;
	V.SetNumUninitialized(W);
	Z.SetNumUninitialized(W + 1);
	for (int32 Y = 0; Y < H; ++Y)
	{
		if (Stopped()) return Out;
		auto F = [&](int32 Q) { const double Dy = Col[Y * W + Q] - Y; return Dy * Dy + double(Q) * Q; };
		int32 K = -1;
		for (int32 Q = 0; Q < W; ++Q)
		{
			if (Col[Y * W + Q] == INDEX_NONE) continue;
			double S = TNumericLimits<double>::Lowest();
			while (K >= 0 && (S = (F(Q) - F(V[K])) / (2.0 * (Q - V[K]))) <= Z[K]) --K;
			V[++K] = Q;
			Z[K] = K == 0 ? TNumericLimits<double>::Lowest() : S;
			Z[K + 1] = TNumericLimits<double>::Max();
		}
		if (K < 0) continue;
		for (int32 X = 0, J = 0; X < W; ++X)
		{
			while (Z[J + 1] < X) ++J;
			Out[Y * W + X] = Col[Y * W + V[J]] * W + V[J];
		}
	}
	return Out;
}

void FillEmpty(FBakeImage& Image, TArrayView<const int32> Nearest, const std::atomic<bool>* Stop)
{
	for (int32 Y = 0; Y < Image.H; ++Y)
	{
		if (Stop && Stop->load(std::memory_order_relaxed)) return;
		for (int32 I = Y * Image.W; I < (Y + 1) * Image.W; ++I)
			if (!Image.Filled[I] && Nearest[I] != INDEX_NONE)
				for (int32 C = 0; C < Image.C; ++C) Image.Data[I * Image.C + C] = Image.Data[Nearest[I] * Image.C + C];
	}
}

TArray<double> MeanCurvature(TArrayView<const FVector3d> P, TArrayView<const int32> Indices, TArrayView<const FVector3d> Normals, const std::atomic<bool>* Stop)
{
	TArray<FVector3d> K;
	K.Init(FVector3d::ZeroVector, P.Num());
	TArray<double> Area;
	Area.Init(0.0, P.Num());
	for (int32 T = 0; T + 2 < Indices.Num(); T += 3)
	{
		if (T % (3 << 16) == 0 && Stop && Stop->load(std::memory_order_relaxed)) return TArray<double>();
		const int32 V[3] = {Indices[T], Indices[T + 1], Indices[T + 2]};
		const double TriArea = 0.5 * ((P[V[1]] - P[V[0]]) ^ (P[V[2]] - P[V[0]])).Size();
		if (TriArea <= 1e-14) continue;
		double Cot[3];
		bool bObtuse[3];
		for (int32 C = 0; C < 3; ++C)
		{
			const FVector3d A = P[V[(C + 1) % 3]] - P[V[C]], B = P[V[(C + 2) % 3]] - P[V[C]];
			Cot[C] = (A | B) / FMath::Max((A ^ B).Size(), 1e-14);
			bObtuse[C] = (A | B) < 0.0;
		}
		for (int32 C = 0; C < 3; ++C)
		{
			// The angle at C weighs the opposite edge (J, L) for both its ends.
			const int32 J = V[(C + 1) % 3], L = V[(C + 2) % 3];
			K[J] += (P[J] - P[L]) * Cot[C];
			K[L] += (P[L] - P[J]) * Cot[C];
			// Mixed areas: the Voronoi share in a non-obtuse triangle, else half the area at the obtuse corner, a quarter at the others.
			if (!bObtuse[0] && !bObtuse[1] && !bObtuse[2])
			{
				const double E2 = (P[J] - P[L]).SizeSquared();
				Area[J] += E2 * Cot[C] / 8.0;
				Area[L] += E2 * Cot[C] / 8.0;
			}
			else Area[V[C]] += bObtuse[C] ? TriArea / 2.0 : TriArea / 4.0;
		}
	}
	TArray<double> H;
	H.SetNumUninitialized(P.Num());
	for (int32 I = 0; I < P.Num(); ++I) H[I] = Area[I] > 0.0 ? 0.5 * ((K[I] / (2.0 * Area[I])) | Normals[I]) : 0.0;
	return H;
}

FVector3d CosineDirection(int32 I, int32 N, double Rotation)
{
	// Hammersley: (i + 0.5) / n and the radical inverse of i, mapped by Malley's method onto the hemisphere.
	uint32 Bits = uint32(I);
	Bits = (Bits << 16u) | (Bits >> 16u);
	Bits = ((Bits & 0x55555555u) << 1u) | ((Bits & 0xAAAAAAAAu) >> 1u);
	Bits = ((Bits & 0x33333333u) << 2u) | ((Bits & 0xCCCCCCCCu) >> 2u);
	Bits = ((Bits & 0x0F0F0F0Fu) << 4u) | ((Bits & 0xF0F0F0F0u) >> 4u);
	Bits = ((Bits & 0x00FF00FFu) << 8u) | ((Bits & 0xFF00FF00u) >> 8u);
	const double U = (I + 0.5) / N, V = double(Bits) * 2.3283064365386963e-10;
	const double R = FMath::Sqrt(U), Phi = 2.0 * PI * V + Rotation;
	return FVector3d(R * FMath::Cos(Phi), R * FMath::Sin(Phi), FMath::Sqrt(FMath::Max(0.0, 1.0 - U)));
}

FLinearColor IdColor(int32 Slot)
{
	const float Hue = FMath::Fmod(Slot * 0.618033988749895f, 1.0f) * 360.0f;
	return FLinearColor(Hue, 0.75f, 0.95f).HSVToLinearRGB();
}
} // namespace McpBake
