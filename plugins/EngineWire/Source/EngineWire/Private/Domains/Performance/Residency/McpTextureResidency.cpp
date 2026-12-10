// Copyright (c) 2025 EngineWire Contributors
//
// system_control texture_residency: the memory the level's textures hold now, as the texture streamer has left them,
// beside what they would hold whole. Each texture the loaded level's primitives load (what their materials reference,
// every slot of every component, as the streamer gathers them) with its resident and requested mips, the bytes of its
// resident mips and of all of them, and how many components hold it. A request may first let the streamer finish:
// one full streaming update, then every pending mip request completed (settleSeconds). A named texture the level no
// longer references is listed under notHeld with what it still holds if loaded. Read only.

#include "Domains/Performance/Residency/McpTextureResidency.h"

#include "Components/PrimitiveComponent.h"
#include "ContentStreaming.h"
#include "Editor.h"
#include "Engine/Texture.h"
#include "EngineWireSubsystem.h"
#include "Domains/Performance/Manifest/McpPerfBudgetLevel.h"
#include "Foundation/BridgeHelpers/Assets/McpTextureBuilds.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsResponses.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsTransforms.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInterface.h"

namespace McpTextureResidency
{
namespace
{
constexpr double BytesPerMB = 1024.0 * 1024.0;

struct FHeld
{
	const UTexture* Texture = nullptr;
	int32 Holders = 0;
	double ResidentBytes = 0.0;
	double FullBytes = 0.0;
};

bool CVarOn(const TCHAR* Name)
{
	const IConsoleVariable* Var = IConsoleManager::Get().FindConsoleVariable(Name);
	return Var && Var->GetInt() != 0;
}

TSharedPtr<FJsonObject> RowOf(const FHeld& Held)
{
	TSharedPtr<FJsonObject> Row = McpHandlerUtils::CreateResultObject();
	Row->SetStringField(TEXT("texture"), Held.Texture->GetPathName());
	const FStreamableRenderResourceState& State = Held.Texture->GetStreamableResourceState();
	Row->SetBoolField(TEXT("streamed"), Held.Texture->IsStreamable());
	Row->SetNumberField(TEXT("mips"), State.IsValid() ? State.MaxNumLODs : 0);
	Row->SetNumberField(TEXT("residentMips"), State.IsValid() ? State.NumResidentLODs : 0);
	Row->SetNumberField(TEXT("requestedMips"), State.IsValid() ? State.NumRequestedLODs : 0);
	Row->SetNumberField(TEXT("residentMB"), McpRoundTo(Held.ResidentBytes / BytesPerMB, 1000.0));
	Row->SetNumberField(TEXT("fullMB"), McpRoundTo(Held.FullBytes / BytesPerMB, 1000.0));
	Row->SetNumberField(TEXT("heldBy"), Held.Holders);
	return Row;
}
} // namespace

bool Handle(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	UWorld* World = GEditor && GEditor->PlayWorld ? GEditor->PlayWorld.Get() : McpHandlerUtils::GetEditorWorld();
	if (!World)
	{
		Bridge.SendAutomationError(Socket, RequestId, TEXT("texture_residency reads the loaded level: load one."), TEXT("NO_WORLD"));
		return true;
	}
	double Settle = 0.0;
	Payload->TryGetNumberField(TEXT("settleSeconds"), Settle);
	double Limit = 50.0;
	Payload->TryGetNumberField(TEXT("limit"), Limit);
	if (Settle < 0.0 || Settle > 120.0 || Limit < 0.0)
	{
		Bridge.SendAutomationError(Socket, RequestId, TEXT("settleSeconds runs from 0 to 120 and limit is 0 or more."), TEXT("INVALID_ARGUMENT"));
		return true;
	}
	TSet<FString> Only;
	const TArray<TSharedPtr<FJsonValue>>* Named = nullptr;
	if (Payload->TryGetArrayField(TEXT("textures"), Named))
	{
		for (const TSharedPtr<FJsonValue>& Value : *Named)
		{
			FString Path = Value->AsString().TrimStartAndEnd();
			Only.Add(Path.Contains(TEXT(".")) ? Path : Path + TEXT(".") + FPackageName::GetShortName(Path));
		}
	}
	int32 Pending = 0;
	if (Settle > 0.0)
	{
		// One update over every streamed asset, so each one's wanted mips are decided now, then the reads finished.
		IStreamingManager::Get().UpdateResourceStreaming(0.f, true);
		Pending = IStreamingManager::Get().BlockTillAllRequestsFinished(float(Settle));
	}
	TMap<const UTexture*, int32> Holders;
	McpPerfBudgets::ForEachComponent<UPrimitiveComponent>(World, [&Holders](const AActor*, UPrimitiveComponent* Component) {
		TArray<UMaterialInterface*> Materials;
		Component->GetUsedMaterials(Materials);
		TSet<const UTexture*> Textures;
		for (const UMaterialInterface* Material : Materials)
		{
			if (Material)
			{
				Material->GetReferencedTexturesAndOverrides(Textures);
			}
		}
		Textures.Remove(nullptr);
		for (const UTexture* Texture : Textures)
		{
			++Holders.FindOrAdd(Texture);
		}
	});
	TArray<const UTexture*> Referenced;
	Holders.GetKeys(Referenced);
	McpFinishTextureBuilds(Referenced);
	TArray<FHeld> Rows;
	double Resident = 0.0, Full = 0.0;
	TSet<FString> Found;
	for (const TPair<const UTexture*, int32>& Pair : Holders)
	{
		const FString Path = Pair.Key->GetPathName();
		if (!Only.IsEmpty() && !Only.Contains(Path))
		{
			continue;
		}
		Found.Add(Path);
		FHeld Held{Pair.Key, Pair.Value, double(Pair.Key->CalcTextureMemorySizeEnum(TMC_ResidentMips)), double(Pair.Key->CalcTextureMemorySizeEnum(TMC_AllMips))};
		Resident += Held.ResidentBytes;
		Full += Held.FullBytes;
		Rows.Add(Held);
	}
	Rows.Sort([](const FHeld& A, const FHeld& B) { return A.ResidentBytes > B.ResidentBytes; });
	TArray<TSharedPtr<FJsonValue>> Listed;
	for (int32 At = 0; At < Rows.Num() && At < int32(Limit); ++At)
	{
		Listed.Add(MakeShared<FJsonValueObject>(RowOf(Rows[At])));
	}
	// A named texture nothing in the level references: what it still holds if something keeps it loaded (an editor keeps
	// every asset a loaded material references; a cooked level would not load it at all).
	TArray<TSharedPtr<FJsonValue>> Missing;
	double Unheld = 0.0;
	for (const FString& Path : Only)
	{
		if (Found.Contains(Path))
		{
			continue;
		}
		if (const UTexture* Loaded = FindObject<UTexture>(nullptr, *Path))
		{
			McpFinishTextureBuilds({Loaded});
			const FHeld Held{Loaded, 0, double(Loaded->CalcTextureMemorySizeEnum(TMC_ResidentMips)), double(Loaded->CalcTextureMemorySizeEnum(TMC_AllMips))};
			Unheld += Held.ResidentBytes;
			Missing.Add(MakeShared<FJsonValueObject>(RowOf(Held)));
			continue;
		}
		TSharedPtr<FJsonObject> Row = McpHandlerUtils::CreateResultObject();
		Row->SetStringField(TEXT("texture"), Path);
		Row->SetBoolField(TEXT("loaded"), false);
		Missing.Add(MakeShared<FJsonValueObject>(Row));
	}
	TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
	Result->SetArrayField(TEXT("textures"), Listed);
	Result->SetNumberField(TEXT("count"), Rows.Num());
	Result->SetNumberField(TEXT("moreNotShown"), FMath::Max(0, Rows.Num() - Listed.Num()));
	Result->SetNumberField(TEXT("residentMB"), McpRoundTo(Resident / BytesPerMB, 1000.0));
	Result->SetNumberField(TEXT("fullMB"), McpRoundTo(Full / BytesPerMB, 1000.0));
	Result->SetBoolField(TEXT("streaming"), CVarOn(TEXT("r.TextureStreaming")));
	Result->SetNumberField(TEXT("requestsPending"), Pending);
	if (!Missing.IsEmpty())
	{
		Result->SetArrayField(TEXT("notHeld"), Missing);
		Result->SetNumberField(TEXT("notHeldResidentMB"), McpRoundTo(Unheld / BytesPerMB, 1000.0));
	}
	Result->SetStringField(TEXT("world"), World->GetOutermost()->GetName());
	const FString Message = FString::Printf(TEXT("%d texture(s) the level holds: %.2f MB resident of %.2f MB whole."), Rows.Num(), Resident / BytesPerMB, Full / BytesPerMB);
	Bridge.SendAutomationResponse(Socket, RequestId, true, Message, Result, FString());
	return true;
}
} // namespace McpTextureResidency
