// Copyright (c) 2025 EngineWire Contributors
//
// verify_customizable_object and make_customizable_object: the requests. A made object is authored, saved and then
// put through the same sweep as a verified one, so it answers with the verdict of the instances it gives.

#include "Mutable/McpMutable.h"

#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetToolsCreate.h"

#if MCP_HAS_MUTABLE
#include "AssetToolsModule.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "EditorAssetLibrary.h"
#include "Engine/SkeletalMesh.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Materials/MaterialInterface.h"
#include "Misc/PackageName.h"
#include "MuCO/CustomizableObject.h"
#include "MuCOE/CustomizableObjectFactory.h"
#include "Safety/McpSafeOperations.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"

namespace McpMutable
{
bool HandleVerifyCustomizableObject(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	const FString Path = GetJsonStringField(Payload, TEXT("objectPath"));
	UCustomizableObject* Object = Cast<UCustomizableObject>(UEditorAssetLibrary::LoadAsset(Path));
	if (!Object)
	{
		Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("No customizable object at '%s'."), *Path), TEXT("ASSET_NOT_FOUND"));
		return true;
	}
	StartSweep(Bridge, RequestId, Payload, Socket, *Object, nullptr);
	return true;
}

bool HandleMakeCustomizableObject(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	if (!GEditor || McpHandlerUtils::IsPlaySessionRunning())
	{
		Bridge.SendAutomationError(Socket, RequestId, TEXT("A customizable object is made in the editor, not during Play: stop Play first."), TEXT("PIE_ACTIVE"));
		return true;
	}
	const FString MeshPath = GetJsonStringField(Payload, TEXT("meshPath"));
	USkeletalMesh* Mesh = Cast<USkeletalMesh>(UEditorAssetLibrary::LoadAsset(MeshPath));
	if (!Mesh)
	{
		Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("'%s' is no skeletal mesh."), *MeshPath), TEXT("ASSET_NOT_FOUND"));
		return true;
	}
	TArray<TPair<FString, UMaterialInterface*>> Looks;
	for (const TSharedPtr<FJsonValue>& Entry : Payload->HasTypedField<EJson::Array>(TEXT("looks")) ? Payload->GetArrayField(TEXT("looks")) : TArray<TSharedPtr<FJsonValue>>())
	{
		const TSharedPtr<FJsonObject> Look = Entry->AsObject();
		const FString Name = Look ? GetJsonStringField(Look, TEXT("name")) : FString();
		UMaterialInterface* Material = Look ? Cast<UMaterialInterface>(UEditorAssetLibrary::LoadAsset(GetJsonStringField(Look, TEXT("material")))) : nullptr;
		if (Name.IsEmpty() || !Material || Looks.ContainsByPredicate([&Name](const TPair<FString, UMaterialInterface*>& Each) { return Each.Key == Name; }))
		{
			Bridge.SendAutomationError(Socket, RequestId, TEXT("Each look needs its own name and a material that loads."), TEXT("INVALID_ARGUMENT"));
			return true;
		}
		Looks.Emplace(Name, Material);
	}
	FString PackageName = GetJsonStringField(Payload, TEXT("objectPath"), Mesh->GetPackage()->GetName() + TEXT("_CO"));
	FString AssetName = FPackageName::GetShortName(PackageName);
	if (!FPackageName::IsValidLongPackageName(PackageName))
	{
		Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("'%s' is no asset path (/Game/...)."), *PackageName), TEXT("INVALID_ARGUMENT"));
		return true;
	}
	IAssetTools& Tools = FModuleManager::LoadModuleChecked<FAssetToolsModule>(TEXT("AssetTools")).Get();
	Tools.CreateUniqueAssetName(PackageName, TEXT(""), PackageName, AssetName);
	FString MakeError, MakeCode;
	UCustomizableObject* Object = Cast<UCustomizableObject>(McpCreateAssetChecked(AssetName, FPackageName::GetLongPackagePath(PackageName), UCustomizableObject::StaticClass(),
		NewObject<UCustomizableObjectFactory>(), MakeError, MakeCode));
	if (!Object)
	{
		Bridge.SendAutomationError(Socket, RequestId, MakeError, *MakeCode);
		return true;
	}
	const FString Failed = Author(*Object, *Mesh, GetJsonStringField(Payload, TEXT("componentName"), TEXT("Body")), GetJsonStringField(Payload, TEXT("meshParameter"), TEXT("BodyMesh")),
		GetJsonStringField(Payload, TEXT("lookParameter"), TEXT("Look")), Looks);
	if (!Failed.IsEmpty())
	{
		McpSafeOperations::McpDeleteAssetAndFile(Object->GetOutermost()->GetName());  // nothing half-built is left
		Bridge.SendAutomationError(Socket, RequestId, Failed + TEXT(" Nothing was kept."), TEXT("BUILD_FAILED"));
		return true;
	}
	const TSharedPtr<FJsonObject> Extra = MakeShared<FJsonObject>();
	Extra->SetBoolField(TEXT("saved"), McpSafeAssetSave(Object));
	StartSweep(Bridge, RequestId, Payload, Socket, *Object, Extra);
	return true;
}
} // namespace McpMutable
#else
namespace McpMutable
{
static bool NotBuilt(UEngineWireSubsystem& Bridge, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	Bridge.SendAutomationError(Socket, RequestId, TEXT("This engine's Mutable plugin predates the customizable object API EngineWire builds on (code compile parameters and the graph's mesh-section pins), so nothing of it was linked: use a newer engine."), TEXT("ENGINE_VERSION_UNSUPPORTED"));
	return true;
}

bool HandleVerifyCustomizableObject(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>&, TSharedPtr<FMcpBridgeWebSocket> Socket) { return NotBuilt(Bridge, RequestId, Socket); }
bool HandleMakeCustomizableObject(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>&, TSharedPtr<FMcpBridgeWebSocket> Socket) { return NotBuilt(Bridge, RequestId, Socket); }
} // namespace McpMutable
#endif
