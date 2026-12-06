// Copyright (c) 2025 EngineWire Contributors
//
// allocate_budgets' reply rows (McpBudgetAllocate.h): a plan's bytes and losses, and the textures and meshes it changes.

#include "Domains/Performance/Allocate/McpBudgetAllocateReply.h"

#include "Engine/StaticMesh.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsTransforms.h"

namespace McpBudgetAllocate
{
namespace
{
double MB(double Bytes)
{
	return McpRoundTo(Bytes / BytesPerMB, 100.0);
}

TSharedPtr<FJsonObject> TextureRow(const FTexture& Texture, int32 Drop, double Target)
{
	TSharedPtr<FJsonObject> Json = MakeShared<FJsonObject>();
	Json->SetStringField(TEXT("texture"), Texture.Path);
	Json->SetNumberField(TEXT("side"), Texture.Side);
	Json->SetNumberField(TEXT("lodBiasFrom"), Texture.LODBias);
	Json->SetNumberField(TEXT("lodBias"), Drop);
	Json->SetNumberField(TEXT("newSide"), Texture.Side >> Drop);
	Json->SetNumberField(TEXT("memoryMB"), MB(BytesAt(Texture, Drop)));
	// Saved against what the texture holds now, not against full detail: a row never shows a saving that adds memory.
	Json->SetNumberField(TEXT("savedMB"), MB(BytesAt(Texture, Texture.LODBias) - BytesAt(Texture, Drop)));
	Json->SetNumberField(TEXT("lostMipAreaM2"), McpRoundTo(LossAt(Texture, Drop, Target), 1000.0));
	Json->SetNumberField(TEXT("uses"), Texture.Uses.Num());
	double Pixels = 0.0;
	for (const FUse& Use : Texture.Uses)
	{
		for (const FVector2f& Need : Use.Needs)
		{
			Pixels += Need.Y;
		}
	}
	Json->SetNumberField(TEXT("pixelsSeen"), FMath::RoundToDouble(Pixels));
	return Json;
}

TSharedPtr<FJsonObject> MeshRow(const FMesh& Mesh, int32 Drop, double Target)
{
	TSharedPtr<FJsonObject> Json = MakeShared<FJsonObject>();
	Json->SetStringField(TEXT("mesh"), Mesh.Path);
	Json->SetNumberField(TEXT("lods"), Mesh.LodTriangles.Num());
	Json->SetNumberField(TEXT("minLodFrom"), Mesh.MinLOD);
	Json->SetNumberField(TEXT("minLod"), Drop);
	Json->SetNumberField(TEXT("triangles"), Mesh.LodTriangles[0]);
	Json->SetNumberField(TEXT("newTriangles"), Mesh.LodTriangles[Drop]);
	Json->SetNumberField(TEXT("memoryMB"), MB(MeshBytesAt(Mesh, Drop)));
	Json->SetNumberField(TEXT("savedMB"), MB(MeshBytesAt(Mesh, Mesh.MinLOD) - MeshBytesAt(Mesh, Drop)));
	Json->SetNumberField(TEXT("lostAreaM2"), McpRoundTo(MeshLossAt(Mesh, Drop, Target), 1000.0));
	Json->SetNumberField(TEXT("uses"), Mesh.Uses.Num());
	double Pixels = 0.0;
	for (const FUse& Use : Mesh.Uses)
	{
		Pixels += Use.Pixels;
	}
	Json->SetNumberField(TEXT("pixelsSeen"), FMath::RoundToDouble(Pixels));
	if (!Mesh.LodDeviation.IsEmpty())
	{
		TArray<TSharedPtr<FJsonValue>> Cm, Degrees, Uv;
		for (const FLodDeviation& Deviation : Mesh.LodDeviation)
		{
			Cm.Add(MakeShared<FJsonValueNumber>(McpRoundTo(Deviation.Cm, 10000.0)));
			Degrees.Add(MakeShared<FJsonValueNumber>(McpRoundTo(FMath::RadiansToDegrees(Deviation.NormalRadians), 100.0)));
			Uv.Add(MakeShared<FJsonValueNumber>(McpRoundTo(Deviation.Uv, 100000.0)));
		}
		Json->SetArrayField(TEXT("lodDeviationCm"), Cm);
		Json->SetArrayField(TEXT("lodNormalDegrees"), Degrees);
		Json->SetArrayField(TEXT("lodUvDeviation"), Uv);
	}
	return Json;
}
} // namespace

double WantedArea(const FProblem& Problem)
{
	// Without views, square metres; with them (targets 0), the screen pixels the views want detail on.
	const bool bViews = Problem.TexelTarget <= 0.0;
	double Sum = 0.0;
	for (const FTexture& Texture : Problem.Textures)
	{
		for (const FUse& Use : Texture.Uses)
		{
			if (!bViews)
			{
				Sum += Use.AreaM2;
			}
			for (const FVector2f& Need : bViews ? Use.Needs : TArray<FVector2f>())
			{
				Sum += Need.Y;
			}
		}
	}
	for (const FMesh& Mesh : Problem.Meshes)
	{
		for (const FUse& Use : Mesh.Uses)
		{
			Sum += bViews ? Use.Pixels : Use.AreaM2;
		}
	}
	return FMath::Max(Sum, 1e-9);
}

TArray<TSharedPtr<FJsonValue>> ViewsJson(const TArray<FView>& Views)
{
	TArray<TSharedPtr<FJsonValue>> Out;
	for (const FView& View : Views)
	{
		TSharedPtr<FJsonObject> Json = MakeShared<FJsonObject>();
		Json->SetStringField(TEXT("name"), View.Name);
		Json->SetArrayField(TEXT("location"), {MakeShared<FJsonValueNumber>(McpRoundTo(View.Origin.X, 10.0)), MakeShared<FJsonValueNumber>(McpRoundTo(View.Origin.Y, 10.0)), MakeShared<FJsonValueNumber>(McpRoundTo(View.Origin.Z, 10.0))});
		Json->SetNumberField(TEXT("texelsPerMetreAt1m"), McpRoundTo(View.PixelsAtMetre, 10.0));
		Out.Add(MakeShared<FJsonValueObject>(Json));
	}
	return Out;
}

TSharedPtr<FJsonObject> PlanJson(const FProblem& Problem, const FPlan& Plan, double Wanted)
{
	TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetNumberField(TEXT("memoryMB"), MB(Plan.Bytes));
	Out->SetNumberField(TEXT("meshMemoryMB"), MB(Plan.MeshBytes));
	Out->SetNumberField(TEXT("assetMemoryMB"), MB(Plan.Bytes + Plan.MeshBytes));
	Out->SetBoolField(TEXT("fits"), Plan.bFits);
	Out->SetNumberField(TEXT("lostAreaM2"), McpRoundTo(Plan.Loss, 1000.0));
	Out->SetNumberField(TEXT("lostMipAreaM2"), McpRoundTo(Plan.TextureLoss, 1000.0));
	Out->SetNumberField(TEXT("lostMeshAreaM2"), McpRoundTo(Plan.MeshLoss, 1000.0));
	Out->SetNumberField(TEXT("meanOctavesLost"), McpRoundTo(Plan.Loss / Wanted, 1000.0));
	int32 Textures = 0, Meshes = 0;
	for (const int32 Drop : Plan.Drops)
	{
		Textures += Drop > 0 ? 1 : 0;
	}
	for (const int32 Drop : Plan.MeshDrops)
	{
		Meshes += Drop > 0 ? 1 : 0;
	}
	Out->SetNumberField(TEXT("texturesReduced"), Textures);
	Out->SetNumberField(TEXT("meshesReduced"), Meshes);
	// Every budget: its limit, the plan's use, and the price the allocation put on it (loss per MB, per triangle, ...).
	const TArray<FRow> Rows = RowsOf(Problem);
	TArray<TSharedPtr<FJsonValue>> Budgets;
	for (int32 Row = 0; Row < Rows.Num() && Row < Plan.RowUse.Num(); ++Row)
	{
		const bool bMemory = Rows[Row].View == INDEX_NONE;
		const double Unit = bMemory ? BytesPerMB : 1.0;
		TSharedPtr<FJsonObject> Json = MakeShared<FJsonObject>();
		Json->SetStringField(TEXT("budget"), RowName(Rows[Row].Kind));
		if (!bMemory)
		{
			Json->SetStringField(TEXT("view"), Problem.Views[Rows[Row].View]);
		}
		Json->SetNumberField(TEXT("limit"), McpRoundTo(Rows[Row].Limit / Unit, 1000.0));
		Json->SetNumberField(TEXT("used"), McpRoundTo(Plan.RowUse[Row] / Unit, 1000.0));
		if (Plan.Prices.IsValidIndex(Row))
		{
			Json->SetNumberField(TEXT("price"), Plan.Prices[Row] * Unit);
		}
		Budgets.Add(MakeShared<FJsonValueObject>(Json));
	}
	Out->SetArrayField(TEXT("budgets"), Budgets);
	return Out;
}

TArray<TSharedPtr<FJsonValue>> Changes(const FProblem& Problem, const FPlan& Plan, int32 Limit)
{
	struct FRow
	{
		double Saved;
		TSharedPtr<FJsonObject> Json;
	};
	TArray<FRow> Rows;
	for (int32 At = 0; At < Problem.Textures.Num(); ++At)
	{
		const FTexture& Texture = Problem.Textures[At];
		if (Plan.Used.IsValidIndex(At) && !Plan.Used[At])
		{
			// No picked material samples it: the level holds no reference to it.
			TSharedPtr<FJsonObject> Json = TextureRow(Texture, Texture.LODBias, Problem.TexelTarget);
			Json->SetBoolField(TEXT("unreferenced"), true);
			Json->SetNumberField(TEXT("memoryMB"), 0.0);
			Json->SetNumberField(TEXT("savedMB"), MB(BytesAt(Texture, Texture.LODBias)));
			Rows.Add({BytesAt(Texture, Texture.LODBias), Json});
		}
		// Only a drop above the texture's own LODBias is written (apply keeps a higher one the user set).
		else if (Plan.Drops[At] > Texture.LODBias)
		{
			Rows.Add({BytesAt(Texture, Texture.LODBias) - BytesAt(Texture, Plan.Drops[At]), TextureRow(Texture, Plan.Drops[At], Problem.TexelTarget)});
		}
	}
	for (int32 At = 0; At < Problem.Meshes.Num(); ++At)
	{
		const FMesh& Mesh = Problem.Meshes[At];
		if (Plan.MeshDrops[At] > Mesh.MinLOD)
		{
			Rows.Add({MeshBytesAt(Mesh, Mesh.MinLOD) - MeshBytesAt(Mesh, Plan.MeshDrops[At]), MeshRow(Mesh, Plan.MeshDrops[At], Problem.MeshTarget)});
		}
	}
	Rows.Sort([](const FRow& L, const FRow& R) { return L.Saved > R.Saved; });
	TArray<TSharedPtr<FJsonValue>> Out;
	for (int32 Row = 0; Row < Rows.Num() && Row < Limit; ++Row)
	{
		Out.Add(MakeShared<FJsonValueObject>(Rows[Row].Json));
	}
	return Out;
}
TArray<TSharedPtr<FJsonValue>> SwapsJson(const FProblem& Problem, const FPlan& Plan, int32 Limit)
{
	TArray<TSharedPtr<FJsonValue>> Out;
	for (int32 At = 0; At < Problem.Groups.Num() && At < Plan.Picks.Num() && Out.Num() < Limit; ++At)
	{
		const FSlotGroup& Group = Problem.Groups[At];
		if (Plan.Picks[At] <= 0)
		{
			continue;
		}
		TSharedPtr<FJsonObject> Json = MakeShared<FJsonObject>();
		Json->SetStringField(TEXT("mesh"), Group.Mesh.IsValid() ? Group.Mesh->GetPathName() : FString());
		Json->SetNumberField(TEXT("slot"), Group.Slot);
		Json->SetNumberField(TEXT("components"), Group.Components.Num());
		Json->SetNumberField(TEXT("seenM2"), McpRoundTo(Group.SeenM2, 1000.0));
		Json->SetStringField(TEXT("from"), Problem.Materials[Group.Candidates[0]].Path);
		Json->SetStringField(TEXT("to"), Problem.Materials[Group.Candidates[Plan.Picks[At]]].Path);
		Json->SetNumberField(TEXT("swapLoss"), McpRoundTo(Group.SwapLoss[Plan.Picks[At]], 1000.0));
		Out.Add(MakeShared<FJsonValueObject>(Json));
	}
	return Out;
}
} // namespace McpBudgetAllocate
