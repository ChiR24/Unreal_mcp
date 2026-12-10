// Copyright (c) 2025 EngineWire Contributors

#include "TexGraph/McpTexGraphEngine.h"

#if MCP_HAS_TEXTURE_GRAPH
#include "Blueprint/TG_AsyncExportTask.h"
#include "Dom/JsonObject.h"
#include "Engine/Texture2D.h"
#include "ImageCore.h"
#include "TG_Graph.h"
#include "TG_Node.h"
#include "TG_Pin.h"
#include "TextureGraph.h"
#include "TextureGraphEngine.h"
#include "Expressions/Output/TG_Expression_Output.h"

namespace McpTexGraph
{
namespace
{
TSharedPtr<FJsonObject> Rule(int32 Checked, int32 Failed, const FString& Text)
{
	TSharedPtr<FJsonObject> R = MakeShared<FJsonObject>();
	R->SetNumberField(TEXT("checked"), Checked);
	R->SetNumberField(TEXT("failed"), Failed);
	R->SetStringField(TEXT("text"), Text);
	return R;
}

/** Whether the pin reads back the text it was given; Readable false where its type has no reader. */
bool ReadsBack(const UTG_Pin* Pin, const FString& Text, bool& bReadable)
{
	bReadable = true;
	if (Pin->IsArgScalar())
	{
		float V = 0.0f;
		return Pin->GetValue(V) && FMath::IsNearlyEqual(double(V), FCString::Atod(*Text), 1e-5 * FMath::Max(1.0, FMath::Abs(FCString::Atod(*Text))));
	}
	if (Pin->IsArgBool())
	{
		bool B = false;
		return Pin->GetValue(B) && B == Text.ToBool();
	}
	if (Pin->IsArgColor())
	{
		FLinearColor C, Want;
		return Pin->GetValue(C) && Want.InitFromString(Text) && C.Equals(Want, 1e-5f);
	}
	if (Pin->IsArgVector())
	{
		FVector4f V;
		FVector4 Want;
		return Pin->GetValue(V) && Want.InitFromString(Text) && FVector4(V).Equals(Want, 1e-5);
	}
	if (Pin->IsArgString())
	{
		FString S;
		return Pin->GetValue(S) && S == Text;
	}
	bReadable = false;
	return true;
}
} // namespace

TSharedPtr<FJsonObject> Prove(const FCompiled& Compiled, const FBuilt& Built, int32& OutFailed, const TSharedPtr<FJsonObject>& Report)
{
	TSharedPtr<FJsonObject> Rules = MakeShared<FJsonObject>();
	OutFailed = 0;
	auto Add = [&](const TCHAR* Name, int32 Checked, int32 Failed, const FString& Text)
	{
		OutFailed += Failed;
		Rules->SetObjectField(Name, Rule(Checked, Failed, Text));
	};
	const UTG_Graph* Graph = Built.Asset->Graph();
	TMap<const UTG_Node*, FString> Ids;
	for (const auto& N : Built.Nodes) Ids.Add(N.Value, N.Key);
	int32 Held = 0;
	Graph->ForEachNodes([&](const UTG_Node* Node, uint32) { Held += Node ? 1 : 0; });
	Add(TEXT("nodes"), Compiled.Order.Num(), Held == Compiled.Order.Num() ? 0 : 1, FString::Printf(TEXT("the graph holds %d nodes for %d compiled"), Held, Compiled.Order.Num()));
	TSet<FString> Edges;
	Graph->ForEachEdges([&](const UTG_Pin* From, const UTG_Pin* To)
	{
		const FString* A = Ids.Find(From->GetNodePtr());
		const FString* B = Ids.Find(To->GetNodePtr());
		Edges.Add(FString::Printf(TEXT("%s.%s->%s.%s"), A ? **A : TEXT("?"), *From->GetArgumentName().ToString(), B ? **B : TEXT("?"), *To->GetArgumentName().ToString()));
	});
	int32 Missing = 0;
	for (const FString& E : Built.Edges) Missing += Edges.Contains(E) ? 0 : 1;
	const int32 Extra = Edges.Num() - (Built.Edges.Num() - Missing);
	Add(TEXT("edges"), Built.Edges.Num(), Missing + Extra, FString::Printf(TEXT("%d edges held, %d wired: %d missing, %d not asked for"), Edges.Num(), Built.Edges.Num(), Missing, Extra));
	// order: the engine's own evaluation order puts each source before its users.
	const FTG_GraphTraversal& Walk = Graph->GetTraversal();
	TMap<uint32, int32> Place;
	for (int32 I = 0; I < Walk.TraverseOrder.Num(); ++I) Place.Add(Walk.TraverseOrder[I].IndexRaw(), I);
	int32 Late = 0;
	for (const FNodeSpec& Spec : Compiled.Order)
		for (const auto& In : Spec.Inputs)
		{
			const int32* A = Place.Find(Built.Nodes[In.Value.Node]->GetId().IndexRaw());
			const int32* B = Place.Find(Built.Nodes[Spec.Id]->GetId().IndexRaw());
			Late += A && B && *A < *B ? 0 : 1;
		}
	Add(TEXT("order"), Built.Edges.Num(), Late, FString::Printf(TEXT("the engine evaluates %d nodes in %d waves; %d sources come after a user"), Walk.TraverseOrder.Num(), Walk.NodeWavesCount, Late));
	Report->SetNumberField(TEXT("engineWaves"), Walk.NodeWavesCount);
	// outputs: the graph's output parameters are the outputs asked for.
	TSet<FString> Want, Have;
	for (const FNodeSpec& Spec : Compiled.Order)
		if (Spec.IsOutput()) Want.Add(Spec.OutputName);
	for (const FTG_Id& Id : Graph->GetOutputParamIds()) Have.Add(Graph->GetParamName(Id).ToString());
	const int32 OutputsOff = Want.Difference(Have).Num() + Have.Difference(Want).Num();
	Add(TEXT("outputs"), Want.Num(), OutputsOff, FString::Printf(TEXT("output parameters %s for %s"), *FString::Join(Have.Array(), TEXT(", ")), *FString::Join(Want.Array(), TEXT(", "))));
	// params: each literal read back from its pin.
	int32 Read = 0, Wrong = 0, Unreadable = 0;
	for (const TPair<FString, FString>& P : Built.Params)
	{
		FString Node, Pin;
		P.Key.Split(TEXT("."), &Node, &Pin);
		const UTG_Pin* Found = Built.Nodes[Node]->GetPin(FName(*Pin));
		bool bReadable = false;
		const bool bOk = Found && ReadsBack(Found, P.Value, bReadable);
		Unreadable += bReadable ? 0 : 1;
		Read += bReadable ? 1 : 0;
		Wrong += bOk ? 0 : 1;
	}
	Add(TEXT("params"), Read, Wrong, FString::Printf(TEXT("%d literals read back from their pins (%d of types the pins do not read back: enums, assets, structs)"), Read, Unreadable));
	return Rules;
}

bool Export(const FBuilt& Built, const FCompiled& Compiled, const FString& ExportFolder, const TSharedPtr<FJsonObject>& Report, int32& OutFailed, FString& Code, FString& Why)
{
	if (!TextureGraphEngine::GetBlobber())
	{
		Code = TEXT("EXPORT_UNAVAILABLE");
		Why = TEXT("The Texture Graph engine is not running in this editor (it needs a rendering device; an editor started with -nullrhi has none), so the graph was written but not rendered.");
		return false;
	}
	UTG_AsyncExportTask* Task = UTG_AsyncExportTask::TG_AsyncExportTask(Built.Asset, true, true, true);
	Task->ActivateBlocking(nullptr);
	TArray<TSharedPtr<FJsonValue>> Rows;
	const FString Graph = Built.Asset->GetName();
	const TMap<ETG_TextureFormat, ETextureSourceFormat> SourceFormats = {{ETG_TextureFormat::G8, TSF_G8}, {ETG_TextureFormat::BGRA8, TSF_BGRA8}, {ETG_TextureFormat::R16F, TSF_R16F},
		{ETG_TextureFormat::RGBA16F, TSF_RGBA16F}, {ETG_TextureFormat::R32F, TSF_R32F}, {ETG_TextureFormat::RGBA32F, TSF_RGBA32F}};
	int32 Mismatched = 0;
	for (const FNodeSpec& Spec : Compiled.Order)
	{
		if (!Spec.IsOutput()) continue;
		const FString Name = FString::Printf(TEXT("T_%s_%s"), *Graph, *Spec.OutputName);
		UTexture2D* Texture = LoadObject<UTexture2D>(nullptr, *(ExportFolder / Name + TEXT(".") + Name), nullptr, LOAD_NoWarn | LOAD_Quiet);
		TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("name"), Spec.OutputName);
		FImage Image;
		if (!Texture || !Texture->Source.GetMipImage(Image, 0, 0, 0))
		{
			++OutFailed;
			Row->SetBoolField(TEXT("exported"), false);
			Rows.Add(MakeShared<FJsonValueObject>(Row));
			continue;
		}
		FImage Linear;
		Image.CopyTo(Linear, ERawImageFormat::RGBA32F, EGammaSpace::Linear);
		FLinearColor Sum(0, 0, 0, 0);
		const TArrayView64<FLinearColor> Pixels = Linear.AsRGBA32F();
		for (const FLinearColor& C : Pixels) Sum += C;
		const FLinearColor Mean = Pixels.Num() ? Sum / float(Pixels.Num()) : Sum;
		// The texture as saved against the settings asked for: size, colour space and (when named) format.
		const UTG_Node* Node = Built.Nodes[Spec.Id];
		const FTG_OutputSettings& Asked = Cast<UTG_Expression_Output>(Node->GetExpression())->OutputSettings;
		const ETextureSourceFormat Stored = Texture->Source.GetFormat();
		const UEnum* Formats = StaticEnum<ETextureSourceFormat>();
		bool bSettings = Texture->SRGB == Asked.bSRGB;
		if (Asked.Width != EResolution::Auto) bSettings &= Image.SizeX == int32(Asked.Width);
		if (Asked.Height != EResolution::Auto) bSettings &= Image.SizeY == int32(Asked.Height);
		if (const ETextureSourceFormat* Want = SourceFormats.Find(Asked.TextureFormat)) bSettings &= Stored == *Want;
		Mismatched += bSettings ? 0 : 1;
		Row->SetBoolField(TEXT("asSet"), bSettings);
		Row->SetBoolField(TEXT("srgb"), Texture->SRGB);
		Row->SetStringField(TEXT("format"), Formats ? Formats->GetNameStringByValue(int64(Stored)) : FString());
		Row->SetBoolField(TEXT("exported"), true);
		Row->SetStringField(TEXT("path"), Texture->GetPathName());
		Row->SetNumberField(TEXT("width"), Image.SizeX);
		Row->SetNumberField(TEXT("height"), Image.SizeY);
		TSharedPtr<FJsonObject> M = MakeShared<FJsonObject>();
		M->SetNumberField(TEXT("r"), Mean.R);
		M->SetNumberField(TEXT("g"), Mean.G);
		M->SetNumberField(TEXT("b"), Mean.B);
		M->SetNumberField(TEXT("a"), Mean.A);
		Row->SetObjectField(TEXT("mean"), M);
		Rows.Add(MakeShared<FJsonValueObject>(Row));
	}
	Report->SetArrayField(TEXT("exports"), Rows);
	OutFailed += Mismatched;
	Report->SetNumberField(TEXT("exportsNotAsSet"), Mismatched);
	return true;
}
} // namespace McpTexGraph
#endif
