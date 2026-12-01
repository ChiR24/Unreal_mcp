// Copyright (c) 2025 EngineWire Contributors
//
// manage_asset calibrate_material_costs: what each material math operator costs in pixel-shader instructions on this
// editor's shader platform, measured by compiling chains of it over per-pixel values, saved for simplify_material_graph.

#include "Domains/AssetWorkflow/EGraph/McpMaterialEGraphHandlers.h"

#include "Domains/AssetWorkflow/Analysis/McpAssetAnalysisShared.h"
#include "Domains/AssetWorkflow/EGraph/McpMaterialEGraph.h"
#include "Domains/AssetWorkflow/EGraph/McpMaterialEGraphLive.h"
#include "Domains/AssetWorkflow/GraphIr/McpGraphIrCore.h"
#include "Foundation/BridgeHelpers/Assets/McpMaterialRecompile.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformTime.h"
#include "MaterialEditingLibrary.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpression.h"
#include "Materials/MaterialExpressionComponentMask.h"
#include "Materials/MaterialExpressionMultiply.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialExpressionTextureCoordinate.h"
#include "Materials/MaterialExpressionVertexColor.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "UObject/Package.h"

namespace McpMaterialEGraph
{
// ------------------------------------------------------------------------------------------------------- calibration

namespace
{
// A transient unlit material whose emissive is a chain of N applications of Op over values that vary per pixel, so
// neither the translator's preshader nor the shader compiler can fold the chain away.
UMaterial* ChainMaterial(FName Op, int32 Steps, bool bUniformBase)
{
	UMaterial* Material = NewObject<UMaterial>(GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(), UMaterial::StaticClass(), TEXT("EGraphCalibration")), RF_Transient);
	Material->SetShadingModel(MSM_Unlit);
	auto Make = [Material](UClass* Class, int32 X, int32 Y) { return UMaterialEditingLibrary::CreateMaterialExpression(Material, Class, X, Y); };
	UMaterialExpression* Coord = Make(UMaterialExpressionTextureCoordinate::StaticClass(), -2000, 0);
	UMaterialExpression* Color = Make(UMaterialExpressionVertexColor::StaticClass(), -2000, 300);
	// Varying operands: the two UV components and the four vertex colour channels.
	TArray<TPair<UMaterialExpression*, FString>> Pool = {{Coord, TEXT("")}, {Color, TEXT("R")}, {Color, TEXT("G")}, {Color, TEXT("B")}, {Color, TEXT("A")}};
	auto Scalar = [&](UMaterialExpression* Source, const FString& Pin) -> TPair<UMaterialExpression*, FString>
	{
		if (Source != Coord)
		{
			return {Source, Pin};
		}
		UMaterialExpressionComponentMask* M = Cast<UMaterialExpressionComponentMask>(Make(UMaterialExpressionComponentMask::StaticClass(), -1800, 0));
		M->R = true;
		M->G = false;
		M->B = false;
		M->A = false;
		UMaterialEditingLibrary::ConnectMaterialExpressions(Coord, TEXT(""), M, TEXT(""));
		return {M, TEXT("")};
	};
	TPair<UMaterialExpression*, FString> Value = Scalar(Coord, TEXT(""));
	if (bUniformBase)
	{
		UMaterialExpressionScalarParameter* P = Cast<UMaterialExpressionScalarParameter>(Make(UMaterialExpressionScalarParameter::StaticClass(), -2000, -300));
		P->ParameterName = TEXT("CalibrationBase");
		P->DefaultValue = 0.37f;
		Value = {P, TEXT("")};
	}
	auto Operand = [&](int32 Step) -> TPair<UMaterialExpression*, FString>
	{
		if (bUniformBase)
		{
			UMaterialExpressionScalarParameter* P = Cast<UMaterialExpressionScalarParameter>(Make(UMaterialExpressionScalarParameter::StaticClass(), -2000, -300 - 100 * Step));
			P->ParameterName = FName(*FString::Printf(TEXT("CalibrationOperand%d"), Step));
			P->DefaultValue = 0.5f + 0.01f * Step;
			return {P, TEXT("")};
		}
		const TPair<UMaterialExpression*, FString>& Pick = Pool[1 + Step % 4];
		return Pick;
	};
	auto Connect = [](const TPair<UMaterialExpression*, FString>& From, UMaterialExpression* To, const TCHAR* Pin)
	{
		UMaterialEditingLibrary::ConnectMaterialExpressions(From.Key, From.Value, To, Pin);
	};
	static const TMap<FName, TPair<UClass*, int32>> Classes = [] {
		TMap<FName, TPair<UClass*, int32>> Map;
		auto Find = [](const TCHAR* Name) { return McpGraphIr::FindClass(Name, UMaterialExpression::StaticClass()); };
		Map.Add(TEXT("Add"), {Find(TEXT("MaterialExpressionAdd")), 2});
		Map.Add(TEXT("Sub"), {Find(TEXT("MaterialExpressionSubtract")), 2});
		Map.Add(TEXT("Mul"), {Find(TEXT("MaterialExpressionMultiply")), 2});
		Map.Add(TEXT("Div"), {Find(TEXT("MaterialExpressionDivide")), 2});
		Map.Add(TEXT("Min"), {Find(TEXT("MaterialExpressionMin")), 2});
		Map.Add(TEXT("Max"), {Find(TEXT("MaterialExpressionMax")), 2});
		Map.Add(TEXT("Lerp"), {Find(TEXT("MaterialExpressionLinearInterpolate")), 3});
		Map.Add(TEXT("Clamp"), {Find(TEXT("MaterialExpressionClamp")), 3});
		Map.Add(TEXT("PPow"), {Find(TEXT("MaterialExpressionPower")), 2});
		Map.Add(TEXT("Sat"), {Find(TEXT("MaterialExpressionSaturate")), 1});
		Map.Add(TEXT("Abs"), {Find(TEXT("MaterialExpressionAbs")), 1});
		Map.Add(TEXT("OneMinus"), {Find(TEXT("MaterialExpressionOneMinus")), 1});
		Map.Add(TEXT("Sqrt"), {Find(TEXT("MaterialExpressionSquareRoot")), 1});
		Map.Add(TEXT("Floor"), {Find(TEXT("MaterialExpressionFloor")), 1});
		Map.Add(TEXT("Ceil"), {Find(TEXT("MaterialExpressionCeil")), 1});
		Map.Add(TEXT("Frac"), {Find(TEXT("MaterialExpressionFrac")), 1});
		Map.Add(TEXT("Sin"), {Find(TEXT("MaterialExpressionSine")), 1});
		Map.Add(TEXT("Cos"), {Find(TEXT("MaterialExpressionCosine")), 1});
		return Map;
	}();
	const TPair<UClass*, int32>* Spec = Classes.Find(Op);
	for (int32 Step = 0; Spec && Spec->Key && Step < Steps; ++Step)
	{
		UMaterialExpression* E = Make(Spec->Key, -1600 + 120 * Step, 0);
		if (Spec->Value == 1)
		{
			// Unary: op(x) then * v, so consecutive steps never fold (the Mul's own cost is taken off afterwards).
			Connect(Value, E, TEXT(""));
			UMaterialExpression* M = Make(UMaterialExpressionMultiply::StaticClass(), -1550 + 120 * Step, 100);
			Connect({E, TEXT("")}, M, TEXT("A"));
			Connect(Operand(Step), M, TEXT("B"));
			Value = {M, TEXT("")};
			continue;
		}
		if (Op == TEXT("PPow"))
		{
			Connect(Value, E, TEXT("Base"));
			Connect(Operand(Step), E, TEXT("Exp"));
		}
		else if (Spec->Value == 2)
		{
			Connect(Value, E, TEXT("A"));
			Connect(Operand(Step), E, TEXT("B"));
		}
		else if (Op == TEXT("Lerp"))
		{
			Connect(Value, E, TEXT("A"));
			Connect(Operand(Step), E, TEXT("B"));
			Connect(Operand(Step + 1), E, TEXT("Alpha"));
		}
		else
		{
			Connect(Value, E, TEXT(""));
			Connect(Operand(Step), E, TEXT("Min"));
			Connect(Operand(Step + 1), E, TEXT("Max"));
		}
		Value = {E, TEXT("")};
	}
	UMaterialEditingLibrary::ConnectMaterialProperty(Value.Key, Value.Value, MP_EmissiveColor);
	McpRecompileMaterialHost(Material);
	return Material;
}

int32 PixelCount(FName Op, int32 Steps, bool bUniform)
{
	UMaterial* Material = ChainMaterial(Op, Steps, bUniform);
	const FStats Stats = Measure(*Material);
	Material->MarkAsGarbage();
	return Stats.Pixel;
}
} // namespace

bool HandleCalibrate(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	const int32 Steps = FMath::Clamp(static_cast<int32>(GetJsonNumberField(Payload, TEXT("steps"), 8)), 2, 32);
	const double Began = FPlatformTime::Seconds();
	const int32 Base = PixelCount(TEXT("None"), 0, false);
	if (Base <= 0)
	{
		Bridge->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("the editor reports no pixel shader instructions on %s, so there is nothing to measure against"), *PlatformName()), TEXT("NO_SHADER_STATISTICS"));
		return true;
	}
	const double MulCost = static_cast<double>(PixelCount(TEXT("Mul"), Steps, false) - Base) / Steps;
	TSharedPtr<FJsonObject> Ops = MakeShared<FJsonObject>();
	const TArray<FName> Unary = {TEXT("Sat"), TEXT("Abs"), TEXT("OneMinus"), TEXT("Sqrt"), TEXT("Floor"), TEXT("Ceil"), TEXT("Frac"), TEXT("Sin"), TEXT("Cos")};
	for (const FName Op : {FName(TEXT("Add")), FName(TEXT("Sub")), FName(TEXT("Mul")), FName(TEXT("Div")), FName(TEXT("Min")), FName(TEXT("Max")), FName(TEXT("Lerp")), FName(TEXT("Clamp")), FName(TEXT("PPow")),
			 FName(TEXT("Sat")), FName(TEXT("Abs")), FName(TEXT("OneMinus")), FName(TEXT("Sqrt")), FName(TEXT("Floor")), FName(TEXT("Ceil")), FName(TEXT("Frac")), FName(TEXT("Sin")), FName(TEXT("Cos"))})
	{
		const double PerStep = Op == TEXT("Mul") ? MulCost : static_cast<double>(PixelCount(Op, Steps, false) - Base) / Steps - (Unary.Contains(Op) ? MulCost : 0.0);
		Ops->SetNumberField(Op.ToString(), FMath::RoundToDouble(FMath::Max(PerStep, 0.0) * 100.0) / 100.0);
	}
	// The same chain over parameters: the preshader computes it, so the pixel shader should not grow.
	const int32 UniformBase = PixelCount(TEXT("None"), 0, true);
	const double UniformPerStep = static_cast<double>(PixelCount(TEXT("Mul"), Steps, true) - UniformBase) / Steps;

	TSharedPtr<FJsonObject> File = MakeShared<FJsonObject>();
	File->SetStringField(TEXT("platform"), PlatformName());
	File->SetStringField(TEXT("measuredAt"), FDateTime::UtcNow().ToIso8601());
	File->SetNumberField(TEXT("steps"), Steps);
	File->SetNumberField(TEXT("baselinePixelInstructions"), Base);
	File->SetNumberField(TEXT("uniformMulPerStep"), UniformPerStep);
	File->SetObjectField(TEXT("ops"), Ops);
	TSharedPtr<FJsonObject> Opaque = MakeShared<FJsonObject>();
	for (const TPair<FString, double>& Item : DefaultCosts().Opaque)
	{
		Opaque->SetNumberField(Item.Key, Item.Value);
	}
	File->SetObjectField(TEXT("opaque"), Opaque);
	FString Text;
	FJsonSerializer::Serialize(File.ToSharedRef(), TJsonWriterFactory<>::Create(&Text));
	IPlatformFile& Platform = FPlatformFileManager::Get().GetPlatformFile();
	Platform.CreateDirectoryTree(*FPaths::GetPath(CostFile()));
	const bool bSaved = FFileHelper::SaveStringToFile(Text, *CostFile());

	TSharedPtr<FJsonObject> Out = McpHandlerUtils::CreateResultObject();
	Out->SetStringField(TEXT("platform"), PlatformName());
	Out->SetNumberField(TEXT("baselinePixelInstructions"), Base);
	Out->SetObjectField(TEXT("ops"), Ops);
	Out->SetNumberField(TEXT("uniformMulPerStep"), UniformPerStep);
	Out->SetBoolField(TEXT("saved"), bSaved);
	Out->SetStringField(TEXT("file"), CostFile());
	Out->SetNumberField(TEXT("seconds"), FPlatformTime::Seconds() - Began);
	Bridge->SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Measured %d operator costs on %s (a Mul is %.2f pixel-shader instructions; over parameters %.2f)."),
		Ops->Values.Num(), *PlatformName(), MulCost, UniformPerStep), Out);
	return true;
}
} // namespace McpMaterialEGraph
