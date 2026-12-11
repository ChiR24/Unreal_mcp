// Copyright (c) 2025 EngineWire Contributors
//
// verify_customizable_object's run: the object compiled (the compiler's errors and warnings caught from the log), its
// enum and bool parameters read as choices, and the planned instances generated one after another on the editor's
// ticker, each measured (triangles, vertices, bones, materials, time) once Mutable reports it done.

#include "Mutable/McpMutable.h"

#if MCP_HAS_MUTABLE
#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "Engine/SkeletalMesh.h"
#include "Misc/OutputDeviceRedirector.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Engine/Texture2D.h"
#include "Materials/MaterialInstance.h"
#include "Materials/MaterialInterface.h"
#include "Mutable/McpMutableCompileLog.h"
#include "MuCO/CustomizableObject.h"
#include "MuCO/CustomizableObjectInstance.h"
#include "MuCO/CustomizableObjectParameterTypeDefinitions.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "UObject/StrongObjectPtr.h"

namespace McpMutable
{
namespace
{
// A texture by what it holds where its CPU copy of mip 0 is loaded (Mutable makes new texture objects every update, so a
// name tells two looks apart even when they are the same), else by its size, format and name.
FString TextureLook(const UTexture* Texture)
{
	const UTexture2D* Texture2D = Cast<UTexture2D>(Texture);
	const FTexturePlatformData* Platform = Texture2D ? Texture2D->GetPlatformData() : nullptr;
	if (!Platform || Platform->Mips.IsEmpty())
	{
		return GetPathNameSafe(Texture);
	}
	const FByteBulkData& Bulk = Platform->Mips[0].BulkData;
	uint32 Crc = 0;
	if (Bulk.IsBulkDataLoaded() && Bulk.GetBulkDataSize() > 0)
	{
		Crc = FCrc::MemCrc32(Bulk.LockReadOnly(), static_cast<int32>(Bulk.GetBulkDataSize()));
		Bulk.Unlock();
		return FString::Printf(TEXT("%dx%d:%08x"), Platform->SizeX, Platform->SizeY, Crc);
	}
	return FString::Printf(TEXT("%dx%d format %d %s"), Platform->SizeX, Platform->SizeY, static_cast<int32>(Platform->PixelFormat), *GetPathNameSafe(Texture));
}

// A material by its parent path and the parameter values an instance sets: an option that only changes a colour,
// a scalar or a texture is a different look (only the material's name was compared, so such options read dead).
FString MaterialLook(const UMaterialInterface* Material)
{
	FString Out = GetPathNameSafe(Material);
	if (const UMaterialInstance* Instance = Cast<UMaterialInstance>(Material))
	{
		Out = GetPathNameSafe(Instance->Parent);
		for (const FScalarParameterValue& Each : Instance->ScalarParameterValues)
		{
			Out += FString::Printf(TEXT("|%s=%g"), *Each.ParameterInfo.Name.ToString(), Each.ParameterValue);
		}
		for (const FVectorParameterValue& Each : Instance->VectorParameterValues)
		{
			Out += FString::Printf(TEXT("|%s=%s"), *Each.ParameterInfo.Name.ToString(), *Each.ParameterValue.ToString());
		}
		for (const FTextureParameterValue& Each : Instance->TextureParameterValues)
		{
			Out += FString::Printf(TEXT("|%s=%s"), *Each.ParameterInfo.Name.ToString(), *TextureLook(Each.ParameterValue));
		}
	}
	return Out;
}

FString Name(EUpdateResult Result)
{
	switch (Result)
	{
	case EUpdateResult::Success: return TEXT("Success");
	case EUpdateResult::Warning: return TEXT("Warning");
	case EUpdateResult::ErrorOptimized: return TEXT("ErrorOptimized");
	case EUpdateResult::ErrorReplaced: return TEXT("ErrorReplaced");
	case EUpdateResult::ErrorDiscarded: return TEXT("ErrorDiscarded");
	case EUpdateResult::Error16BitBoneIndex: return TEXT("Error16BitBoneIndex");
	case EUpdateResult::ErrorUncompiled: return TEXT("ErrorUncompiled");
	default: return TEXT("Error");
	}
}

class FSweep : public TSharedFromThis<FSweep>
{
public:
	TWeakObjectPtr<UEngineWireSubsystem> Bridge;
	FString RequestId;
	TSharedPtr<FMcpBridgeWebSocket> Socket;
	TStrongObjectPtr<UCustomizableObject> Object;
	TArray<FChoice> Choices;
	TArray<FString> Unswept, Errors, Warnings;
	TArray<TArray<int32>> Plan;
	TArray<FOutcome> Outcomes;
	FBudget Budget;
	int32 Pairs = 0, Covered = 0;
	double Deadline = 0.0, Started = 0.0;
	bool bWaiting = false;
	TSharedPtr<FJsonObject> Extra;
	TStrongObjectPtr<UCustomizableObjectInstance> Instance;

	void Start()
	{
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Self = AsShared()](float) { return Self->Tick(); }));
	}

private:
	bool Tick()
	{
		if (FPlatformTime::Seconds() > Deadline || Outcomes.Num() == Plan.Num())
		{
			Finish(Outcomes.Num() < Plan.Num());
			return false;
		}
		if (!bWaiting)
		{
			Launch(Plan[Outcomes.Num()]);
		}
		return true;
	}

	void Launch(const TArray<int32>& Picks)
	{
		Instance.Reset(NewObject<UCustomizableObjectInstance>(GetTransientPackage()));
		Instance->SetObject(Object.Get());
		for (int32 Choice = 0; Choice < Choices.Num(); ++Choice)
		{
			if (Choices[Choice].bBool)
			{
				Instance->SetBoolParameterSelectedOption(Choices[Choice].Name, Picks[Choice] == 1);
			}
			else
			{
#if MCP_HAS_MUTABLE_ENUM_PARAMETER_SETTER
				Instance->SetEnumParameterSelectedOption(Choices[Choice].Name, Choices[Choice].Options[Picks[Choice]]);
#else
				Instance->SetIntParameterSelectedOption(Choices[Choice].Name, Choices[Choice].Options[Picks[Choice]]);
#endif
			}
		}
		bWaiting = true;
		Started = FPlatformTime::Seconds();
		FInstanceUpdateNativeDelegate Done;
		Done.AddSP(this, &FSweep::Updated);
		Instance->UpdateSkeletalMeshAsyncResult(Done, true, true);
	}

	void Updated(const FUpdateContext& Context)
	{
		FOutcome& Outcome = Outcomes.AddDefaulted_GetRef();
		Outcome.Picks = Plan[Outcomes.Num() - 1];
		Outcome.Result = Name(Context.UpdateResult);
		Outcome.Milliseconds = 1000.0 * (FPlatformTime::Seconds() - Started);
		TArray<FString> Looks;
		for (const FName& Component : Instance->GetComponentNames())
		{
			const USkeletalMesh* Mesh = Instance->GetComponentMeshSkeletalMesh(Component);
			const FSkeletalMeshRenderData* Render = Mesh ? Mesh->GetResourceForRendering() : nullptr;
			const FSkeletalMeshLODRenderData* Lod = Render && !Render->LODRenderData.IsEmpty() ? &Render->LODRenderData[0] : nullptr;
			TArray<FString> Drawn;
			for (const FSkeletalMaterial& Material : Mesh ? Mesh->GetMaterials() : TArray<FSkeletalMaterial>())
			{
				Drawn.Add(MaterialLook(Material.MaterialInterface));
			}
			for (const UMaterialInterface* Override : Instance->GetSkeletalMeshComponentOverrideMaterials(Component))
			{
				Drawn.Add(MaterialLook(Override));
			}
			// The shape too, where the vertex positions are kept on the CPU: a morph option moves them without changing a count.
			const FPositionVertexBuffer* Positions = Lod ? &Lod->StaticVertexBuffers.PositionVertexBuffer : nullptr;
			if (Positions && Positions->GetVertexData() && Positions->GetNumVertices() > 0)
			{
				Drawn.Add(FString::Printf(TEXT("shape %08x"), FCrc::MemCrc32(Positions->GetVertexData(), static_cast<int32>(Positions->GetNumVertices() * Positions->GetStride()))));
			}
			Drawn.Add(GetPathNameSafe(Mesh ? Mesh->GetOverlayMaterial() : nullptr));
			const int32 Triangles = Lod ? static_cast<int32>(Lod->GetTotalFaces()) : 0, Vertices = Lod ? static_cast<int32>(Lod->GetNumVertices()) : 0;
			Outcome.Triangles += Triangles;
			Outcome.Vertices += Vertices;
			Outcome.Bones = FMath::Max(Outcome.Bones, Mesh ? Mesh->GetRefSkeleton().GetRawBoneNum() : 0);
			Outcome.Materials += Mesh ? Mesh->GetMaterials().Num() : 0;
			Looks.Add(FString::Printf(TEXT("%s: %d/%d [%s]"), *Component.ToString(), Triangles, Vertices, *FString::Join(Drawn, TEXT(","))));
		}
		Outcome.Look = FString::Join(Looks, TEXT("; "));
		bWaiting = false;
	}

	void Finish(bool bTimedOut)
	{
		UEngineWireSubsystem* Live = Bridge.Get();
		if (!Live)
		{
			return;
		}
		if (bTimedOut)
		{
			Warnings.Add(FString::Printf(TEXT("Stopped after %d of %d instances: the time ran out (timeoutSeconds)."), Outcomes.Num(), Plan.Num()));
		}
		const TSharedPtr<FJsonObject> Result = Judge(Choices, Outcomes, Budget, Errors, Warnings, Unswept, Pairs, Covered);
		Result->SetStringField(TEXT("objectPath"), Object->GetPathName());
		if (Extra)
		{
			for (const auto& Field : Extra->Values)
			{
				Result->SetField(Field.Key, Field.Value);
			}
		}
		// Answered from the core ticker, after the dispatch ended: inside the request's brackets again (principal, change
		// watch, undo block, journal), which a reply sent straight from here would skip. make_customizable_object sweeps
		// with its own fields (Extra), verify_customizable_object without.
		const FString Message = FString::Printf(TEXT("%s: %d instances of %d choices; %s."), *Object->GetName(), Outcomes.Num(), Choices.Num(),
			*Result->GetStringField(TEXT("verdict")));
		Live->RunLatentReply(RequestId, Extra ? TEXT("animation_physics make_customizable_object") : TEXT("animation_physics verify_customizable_object"),
			[Live, Socket = Socket, RequestId = RequestId, Message, Result]()
			{
				Live->SendAutomationResponse(Socket, RequestId, true, Message, Result);
			});
		Instance.Reset();
	}
};
} // namespace

bool Compile(UCustomizableObject& Object, TArray<FString>& OutErrors, TArray<FString>& OutWarnings)
{
	FMutableCompileLog Log;
	GLog->AddOutputDevice(&Log);
	bool bFinished = false, bFailed = false, bErrors = false;
	FCompileParams Params;
	Params.bAsync = false;
	Params.bSkipIfCompiled = false;
	Params.bSkipIfNotOutOfDate = false;
	Params.CallbackNative.BindLambda([&](const FCompileCallbackParams& Result)
	{
		bFinished = true;
		bFailed = Result.bRequestFailed;
		bErrors = Result.bErrors;
	});
	Object.Compile(Params);
	// Lines another device's redirector still holds from the compiler's threads are delivered before the device goes.
	GLog->FlushThreadedLogs();
	GLog->RemoveOutputDevice(&Log);
	Log.Take(OutErrors, OutWarnings);
	if ((bFailed || bErrors || !bFinished) && OutErrors.IsEmpty())
	{
		OutErrors.Add(bFinished ? TEXT("The compiler reported errors (see the Mutable message log).") : TEXT("The compile did not finish."));
	}
	return OutErrors.IsEmpty();
}

void StartSweep(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket, UCustomizableObject& Object,
	const TSharedPtr<FJsonObject>& Extra)
{
	const TSharedRef<FSweep> Sweep = MakeShared<FSweep>();
	Sweep->Bridge = &Bridge;
	Sweep->RequestId = RequestId;
	Sweep->Socket = Socket;
	Sweep->Object.Reset(&Object);
	Sweep->Extra = Extra;
	Sweep->Budget.MaxTriangles = static_cast<int32>(GetJsonNumberField(Payload, TEXT("maxTriangles"), 0.0));
	Sweep->Budget.MaxBones = static_cast<int32>(GetJsonNumberField(Payload, TEXT("maxBones"), 0.0));
	Sweep->Budget.MaxMaterials = static_cast<int32>(GetJsonNumberField(Payload, TEXT("maxMaterials"), 0.0));
	Sweep->Budget.SlowMs = GetJsonNumberField(Payload, TEXT("slowMs"), 2000.0);
	Sweep->Deadline = FPlatformTime::Seconds() + FMath::Clamp(GetJsonNumberField(Payload, TEXT("timeoutSeconds"), 120.0), 5.0, 1800.0);
	Compile(Object, Sweep->Errors, Sweep->Warnings);
	for (int32 Index = 0; Index < Object.GetParameterCount() && Sweep->Errors.IsEmpty(); ++Index)
	{
		const FString& Name = Object.GetParameterName(Index);
		const EMutableParameterType Type = Object.GetParameterTypeByName(Name);
		FChoice Choice;
		Choice.Name = Name;
#if MCP_HAS_MUTABLE_PARAMETER_RANGES
		const bool bRanged = Object.IsParameterMultidimensional(Name);
#else
		const bool bRanged = false;
#endif
#if MCP_HAS_MUTABLE_ENUM_PARAMETER_TYPE
		const EMutableParameterType EnumType = EMutableParameterType::Enum;
#else
		const EMutableParameterType EnumType = EMutableParameterType::Int;
#endif
		if (Type == EMutableParameterType::Bool && !bRanged)
		{
			Choice.bBool = true;
			Choice.Options = {TEXT("false"), TEXT("true")};
			Choice.Default = Object.GetBoolParameterDefaultValue(Name) ? 1 : 0;
		}
		else if (Type == EnumType && !bRanged)
		{
			for (int32 Value = 0; Value < Object.GetEnumParameterNumValues(Name); ++Value)
			{
				Choice.Options.Add(Object.GetEnumParameterValue(Name, Value));
			}
			Choice.Default = Object.GetEnumParameterDefaultValue(Name);
		}
		if (Choice.Options.IsEmpty())
		{
			Sweep->Unswept.Add(Name);
			continue;
		}
		Sweep->Choices.Add(MoveTemp(Choice));
	}
	if (Sweep->Errors.IsEmpty())
	{
		Sweep->Plan = PlanSweep(Sweep->Choices, FMath::Clamp(static_cast<int32>(GetJsonNumberField(Payload, TEXT("maxInstances"), 64.0)), 1, 1024), Sweep->Pairs, Sweep->Covered);
	}
	Sweep->Start();
}
} // namespace McpMutable
#endif
