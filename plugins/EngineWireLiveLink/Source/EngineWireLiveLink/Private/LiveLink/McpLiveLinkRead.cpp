// Copyright (c) 2025 EngineWire Contributors
//
// manage_sequence verify_live_link: the subjects as the Live Link client holds them and the level's Live Link
// controller components, gathered into rows for the checks. A transform controller's target is compared with the
// subject's latest frame (times the controller's offset, in world or relative space as the controller applies it).

#include "LiveLink/McpLiveLink.h"

#include "Dom/JsonObject.h"
#include "EngineWireSubsystem.h"

#if MCP_HAS_LIVELINK
#include "Controllers/LiveLinkTransformController.h"
#include "Editor.h"
#include "EngineUtils.h"
#include "Features/IModularFeatures.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "ILiveLinkClient.h"
#if !MCP_HAS_LIVELINK_CLIENT_SOURCE_VALID
#include "LiveLinkClient.h"
#endif
#include "LiveLinkComponentController.h"
#include "LiveLinkControllerBase.h"
#include "LiveLinkPreset.h"
#include "Roles/LiveLinkTransformRole.h"
#include "Roles/LiveLinkTransformTypes.h"
#include "UObject/UObjectIterator.h"
#endif

namespace McpLiveLink
{
#if MCP_HAS_LIVELINK
namespace
{
FString RoleOf(const UClass* Role)
{
	return Role ? ShortRole(Role->GetName()) : FString();
}

// How far a transform controller's target is from where the subject's latest frame puts it. False when there is no
// transform frame to compare with.
bool FollowError(ILiveLinkClient& Client, const ULiveLinkComponentController& Component, const ULiveLinkTransformController& Controller,
	const USceneComponent& Target, double& OutCm, double& OutDeg)
{
	FLiveLinkSubjectFrameData Frame;
	if (!Client.EvaluateFrame_AnyThread(Component.SubjectRepresentation.Subject, ULiveLinkTransformRole::StaticClass(), Frame))
	{
		return false;
	}
	const FLiveLinkTransformStaticData* Static = Frame.StaticData.Cast<FLiveLinkTransformStaticData>();
	const FLiveLinkTransformFrameData* Data = Frame.FrameData.Cast<FLiveLinkTransformFrameData>();
	if (!Static || !Data)
	{
		return false;
	}
	const FLiveLinkTransformControllerData& Apply = Controller.TransformData;
#if MCP_HAS_LIVELINK_TRANSFORM_OFFSET
	const FTransform Expected = Controller.OffsetTransform * Data->Transform;
#else
	const FTransform Expected = Data->Transform;  // the controller has no offset of its own here
#endif
	const FTransform Actual = Apply.bWorldTransform ? Target.GetComponentTransform() : Target.GetRelativeTransform();
	OutCm = Apply.bUseLocation && Static->bIsLocationSupported ? FVector::Dist(Expected.GetLocation(), Actual.GetLocation()) : 0.0;
	OutDeg = Apply.bUseRotation && Static->bIsRotationSupported ? FMath::RadiansToDegrees(Expected.GetRotation().AngularDistance(Actual.GetRotation())) : 0.0;
	return true;
}
} // namespace

ILiveLinkClient* Client()
{
	IModularFeatures& Features = IModularFeatures::Get();
	return Features.IsModularFeatureAvailable(ILiveLinkClient::ModularFeatureName)
		? &Features.GetModularFeature<ILiveLinkClient>(ILiveLinkClient::ModularFeatureName) : nullptr;
}

UClass* FindRole(const FString& Short)
{
	const FString Name = RoleClassName(Short);
	for (TObjectIterator<UClass> It; It; ++It)
	{
		if (It->IsChildOf(ULiveLinkRole::StaticClass()) && !It->HasAnyClassFlags(CLASS_Abstract) && It->GetName().Equals(Name, ESearchCase::IgnoreCase))
		{
			return *It;
		}
	}
	return nullptr;
}

// Whether a subject's source still runs. Older engines answer it only on FLiveLinkClient, the client the LiveLink module
// registers under ILiveLinkClient's feature name and the only one an editor has.
bool SourceAlive(ILiveLinkClient& Client, const FGuid& Source)
{
#if MCP_HAS_LIVELINK_CLIENT_SOURCE_VALID
	return Client.IsSourceStillValid(Source);
#else
	return static_cast<FLiveLinkClient&>(Client).IsSourceStillValid(Source);
#endif
}

TArray<FSubject> GatherSubjects(ILiveLinkClient& Client)
{
	TArray<UClass*> Roles;
	for (TObjectIterator<UClass> It; It; ++It)
	{
		if (It->IsChildOf(ULiveLinkRole::StaticClass()) && !It->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated))
		{
			Roles.Add(*It);
		}
	}
	TArray<FSubject> Out;
	for (const FLiveLinkSubjectKey& Key : Client.GetSubjects(true, true))
	{
		FSubject& Subject = Out.AddDefaulted_GetRef();
		Subject.Name = Key.SubjectName.ToString();
		Subject.Role = RoleOf(Client.GetSubjectRole_AnyThread(Key).Get());
		const bool bVirtual = Client.IsVirtualSubject(Key);
		Subject.Source = bVirtual ? FString() : Client.GetSourceType(Key.Source).ToString();
		Subject.bEnabled = Client.IsSubjectEnabled(Key, false);
		Subject.bHasData = Client.IsSubjectValid(Key);
		Subject.bSourceAlive = bVirtual || SourceAlive(Client, Key.Source);
		for (UClass* Role : Roles)
		{
			if (Client.DoesSubjectSupportsRole_AnyThread(Key, Role))
			{
				Subject.Roles.Add(RoleOf(Role));
			}
		}
	}
	return Out;
}

TArray<FBinding> GatherBindings(ILiveLinkClient& Client, UWorld& World, const AActor* Only)
{
	const bool bPlaying = World.WorldType == EWorldType::PIE || World.WorldType == EWorldType::Game;
	TArray<FBinding> Out;
	for (TActorIterator<AActor> It(&World); It; ++It)
	{
		if (Only && *It != Only)
		{
			continue;
		}
		TInlineComponentArray<ULiveLinkComponentController*> Components(*It);
		for (const ULiveLinkComponentController* Component : Components)
		{
			FBinding Base;
			Base.Actor = It->GetActorLabel();
			Base.Component = Component->GetName();
			Base.Subject = Component->SubjectRepresentation.Subject.ToString();
			Base.Role = RoleOf(Component->SubjectRepresentation.Role.Get());
			Base.bEvaluate = Component->bEvaluateLiveLink;
			Base.bUpdateInEditor = Component->bUpdateInEditor;
			const int32 First = Out.Num();
			for (const TPair<TSubclassOf<ULiveLinkRole>, TObjectPtr<ULiveLinkControllerBase>>& Pair : Component->ControllerMap)
			{
				const ULiveLinkControllerBase* Controller = Pair.Value;
				if (!Controller)
				{
					continue;
				}
				FBinding& Binding = Out.Add_GetRef(Base);
				Binding.Controller = Controller->GetClass()->GetName();
				UActorComponent* Target = Controller->GetAttachedComponent();
				if (Target && Target->IsA(Controller->GetDesiredComponentClass()))
				{
					Binding.Target = Target->GetName();
					Binding.TargetPath = Target->GetPathName(&World);
				}
				const ULiveLinkTransformController* Transform = Cast<ULiveLinkTransformController>(Controller);
				const USceneComponent* Scene = Cast<USceneComponent>(Target);
				if (Transform && Scene && Binding.bEvaluate && (bPlaying || Binding.bUpdateInEditor))
				{
					Binding.bFollowChecked = FollowError(Client, *Component, *Transform, *Scene, Binding.ErrorCm, Binding.ErrorDeg);
				}
			}
			if (Out.Num() == First)
			{
				Out.Add(Base);  // no controller at all
			}
		}
	}
	return Out;
}

bool HandleVerifyLiveLink(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	ILiveLinkClient* LiveLink = Client();
	UWorld* World = GEditor ? (McpHandlerUtils::IsPlaySessionRunning() ? McpHandlerUtils::GetPlayWorld() : McpHandlerUtils::GetEditorWorld()) : nullptr;
	if (!LiveLink || !World)
	{
		Bridge.SendAutomationError(Socket, RequestId, TEXT("The Live Link client is not running."), TEXT("LIVELINK_NOT_BUILT"));
		return true;
	}
	TArray<FString> PresetSubjects;
	const FString PresetPath = GetJsonStringField(Payload, TEXT("presetPath"));
	if (!PresetPath.IsEmpty())
	{
		const ULiveLinkPreset* Preset = Cast<ULiveLinkPreset>(McpHandlerUtils::ResolveObjectFromPath(PresetPath));
		if (!Preset)
		{
			Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("'%s' is not a Live Link preset."), *PresetPath), TEXT("ASSET_NOT_FOUND"));
			return true;
		}
		for (const FLiveLinkSubjectPreset& Subject : Preset->GetSubjectPresets())
		{
			PresetSubjects.Add(Subject.Key.SubjectName.ToString());
		}
	}
	const TSharedPtr<FJsonObject> Result = Verify(GatherSubjects(*LiveLink), GatherBindings(*LiveLink, *World, nullptr), PresetSubjects, World->IsPlayInEditor());
	Result->SetBoolField(TEXT("playing"), World->IsPlayInEditor());
	Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Live Link: %d subjects, %d bindings; %s."), static_cast<int32>(Result->GetNumberField(TEXT("subjects"))),
		static_cast<int32>(Result->GetNumberField(TEXT("bindings"))), *Result->GetStringField(TEXT("verdict"))), Result);
	return true;
}
#else
bool HandleVerifyLiveLink(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>&, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	Bridge.SendAutomationError(Socket, RequestId, TEXT("This engine's Live Link plugin lacks the API EngineWire's Live Link bridge is written against (a controller component set by the component it drives), so nothing of it was linked: use a newer engine."), TEXT("ENGINE_VERSION_UNSUPPORTED"));
	return true;
}
#endif
} // namespace McpLiveLink
