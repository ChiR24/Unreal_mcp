// Copyright (c) 2025 EngineWire Contributors
//
// manage_sequence bind_live_link_subject: an actor's component is driven by a Live Link subject. The actor gets a Live
// Link controller component (or the one already reading that subject) whose controller for the role drives the chosen
// component. With broadcastFrom, the subject is an actor of the level broadcasting itself (the engine's Live Link
// Broadcast component), a stand-in for a tracker in rehearsal. The broadcast and the binding then each run once, as an
// editor frame would run them, so the answer's checks read the binding working, or not.

#include "LiveLink/McpLiveLink.h"

#include "Dom/JsonObject.h"
#include "EngineWireSubsystem.h"

#if MCP_HAS_LIVELINK
#include "Controllers/LiveLinkTransformController.h"
#include "Editor.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Foundation/McpOwnTransaction.h"
#include "ILiveLinkClient.h"
#if MCP_HAS_LIVELINK_BROADCAST
#include "LiveLinkBroadcastComponent.h"
#endif
#include "LiveLinkComponentController.h"
#include "LiveLinkControllerBase.h"
#include "Roles/LiveLinkTransformRole.h"
#endif

namespace McpLiveLink
{
#if MCP_HAS_LIVELINK
namespace
{
template <typename T>
T* AddComponent(AActor& Actor, const TCHAR* Base)
{
	Actor.Modify();
	T* Component = NewObject<T>(&Actor, MakeUniqueObjectName(&Actor, T::StaticClass(), Base), RF_Transactional);
	Actor.AddInstanceComponent(Component);
	Component->RegisterComponent();
	return Component;
}

#if MCP_HAS_LIVELINK_BROADCAST
// The broadcast of Subject from Actor, made when it has none.
ULiveLinkBroadcastComponent* Broadcast(AActor& Actor, const FName Subject)
{
	TInlineComponentArray<ULiveLinkBroadcastComponent*> Existing(&Actor);
	for (ULiveLinkBroadcastComponent* Component : Existing)
	{
		if (Component->SubjectName == Subject)
		{
			return Component;
		}
	}
	ULiveLinkBroadcastComponent* Component = AddComponent<ULiveLinkBroadcastComponent>(Actor, TEXT("LiveLinkBroadcast"));
	Component->SubjectName = Subject;
#if MCP_HAS_LIVELINK_BROADCAST_MARK_DIRTY
	Component->MarkDirty();
#endif
	// Without MarkDirty (before 5.8) the new component is dirty from its constructor, so its first tick sends the
	// static data for the subject named here.
	return Component;
}
#endif

// The component a controller of Class drives by default: the root when it is of the kind, else the first that is.
UActorComponent* DefaultTarget(AActor& Actor, TSubclassOf<UActorComponent> Kind)
{
	if (Actor.GetRootComponent() && Actor.GetRootComponent()->IsA(Kind))
	{
		return Actor.GetRootComponent();
	}
	return Actor.FindComponentByClass(Kind);
}

UActorComponent* NamedComponent(AActor& Actor, const FString& Name)
{
	TInlineComponentArray<UActorComponent*> Components(&Actor);
	for (UActorComponent* Component : Components)
	{
		if (Component->GetName().Equals(Name, ESearchCase::IgnoreCase))
		{
			return Component;
		}
	}
	return nullptr;
}
} // namespace

bool HandleBindLiveLinkSubject(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	ILiveLinkClient* LiveLink = Client();
	UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	if (!LiveLink || !World)
	{
		Bridge.SendAutomationError(Socket, RequestId, TEXT("The Live Link client is not running."), TEXT("LIVELINK_NOT_BUILT"));
		return true;
	}
	if (GEditor->PlayWorld)
	{
		Bridge.SendAutomationError(Socket, RequestId, TEXT("Stop Play first: the binding is made in the editor level."), TEXT("PIE_ACTIVE"));
		return true;
	}
	const FString SubjectName = GetJsonStringField(Payload, TEXT("subject"));
	const FString ActorName = GetJsonStringField(Payload, TEXT("actorName"));
	const FString From = GetJsonStringField(Payload, TEXT("broadcastFrom"));
	const FString RoleName = GetJsonStringField(Payload, TEXT("role"));
	AActor* Actor = FindActorByNameInWorldForMcp(World, ActorName, false);
	AActor* Source = From.IsEmpty() ? nullptr : FindActorByNameInWorldForMcp(World, From, false);
	UClass* Role = RoleName.IsEmpty() ? nullptr : FindRole(RoleName);
	if (SubjectName.IsEmpty() || (!RoleName.IsEmpty() && !Role))
	{
		Bridge.SendAutomationError(Socket, RequestId, SubjectName.IsEmpty() ? TEXT("Name the subject to bind.")
			: FString::Printf(TEXT("'%s' is not a Live Link role (Transform, Camera, Light, Animation, Basic, ...)."), *RoleName), TEXT("INVALID_ARGUMENT"));
		return true;
	}
#if !MCP_HAS_LIVELINK_BROADCAST
	if (!From.IsEmpty())
	{
		Bridge.SendAutomationError(Socket, RequestId, TEXT("This engine has no Live Link Broadcast component, so an actor cannot broadcast itself as a subject: bind to a subject a Live Link source provides."), TEXT("BROADCAST_UNAVAILABLE"));
		return true;
	}
#endif
	if (!Actor || (!From.IsEmpty() && !Source))
	{
		Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("No actor '%s' in the level."), Actor ? *From : *ActorName), TEXT("NOT_FOUND"));
		return true;
	}
	for (const AActor* Changed : {Actor, Source})
	{
		if (Changed && !McpCapabilityPrincipal::ActiveRequestPermitsObject(Changed))
		{
			Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("%s is in a level outside this caller's paths. Nothing was changed."), *Changed->GetActorLabel()), TEXT("PATH_NOT_PERMITTED"));
			return true;
		}
	}
	const FString TargetName = GetJsonStringField(Payload, TEXT("componentName"));
	UActorComponent* Named = TargetName.IsEmpty() ? nullptr : NamedComponent(*Actor, TargetName);
	if (!TargetName.IsEmpty() && !Named)
	{
		Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("'%s' has no component '%s'."), *ActorName, *TargetName), TEXT("NOT_FOUND"));
		return true;
	}

	const FName Subject(*SubjectName);
	// The broadcast, the controller and its settings are one undo step, taken back when the binding cannot be made.
	FMcpOwnTransaction Transaction(NSLOCTEXT("McpLiveLink", "BindSubject", "Bind Live Link Subject"));
#if MCP_HAS_LIVELINK_BROADCAST
	ULiveLinkBroadcastComponent* Broadcaster = Source ? Broadcast(*Source, Subject) : nullptr;
	if (Broadcaster)
	{
		Broadcaster->TickComponent(0.f, LEVELTICK_All, &Broadcaster->PrimaryComponentTick);
		LiveLink->ForceTick();
	}
	const FString BroadcastName = Broadcaster ? Broadcaster->GetName() : FString();
#else
	const FString BroadcastName;
#endif
	Role = Role ? Role : LiveLink->GetSubjectRole_AnyThread(FLiveLinkSubjectName(Subject)).Get();
	Role = Role ? Role : ULiveLinkTransformRole::StaticClass();

	ULiveLinkComponentController* Binding = nullptr;
	TInlineComponentArray<ULiveLinkComponentController*> Existing(Actor);
	for (ULiveLinkComponentController* Component : Existing)
	{
		Binding = !Binding && Component->SubjectRepresentation.Subject.Name == Subject ? Component : Binding;
	}
	const bool bMade = !Binding;
	Binding = Binding ? Binding : AddComponent<ULiveLinkComponentController>(*Actor, TEXT("LiveLinkController"));
	Binding->Modify();
	Binding->SetSubjectRepresentation(FLiveLinkSubjectRepresentation(FLiveLinkSubjectName(Subject), Role));
	const ULiveLinkControllerBase* ForRole = Binding->ControllerMap.FindRef(Role);
	UActorComponent* Target = Named ? Named : ForRole ? DefaultTarget(*Actor, ForRole->GetDesiredComponentClass()) : nullptr;
	if (!ForRole || !Target || !Target->IsA(ForRole->GetDesiredComponentClass()))
	{
		const FString Why = !ForRole ? FString::Printf(TEXT("No Live Link controller drives the %s role."), *ShortRole(Role->GetName()))
			: FString::Printf(TEXT("'%s' has no %s for the %s controller to drive."), *ActorName, *ForRole->GetDesiredComponentClass()->GetName(), *ForRole->GetClass()->GetName());
		const bool bUndone = Transaction.Undo();
		Bridge.SendAutomationError(Socket, RequestId, Why + (bUndone ? TEXT(" Nothing was changed.") : TEXT(" The changes made could not be undone: use Undo in the editor.")),
			!ForRole ? TEXT("NO_CONTROLLER") : TEXT("NO_TARGET"));
		return true;
	}
	for (const TPair<TSubclassOf<ULiveLinkRole>, TObjectPtr<ULiveLinkControllerBase>>& Pair : Binding->ControllerMap)
	{
		if (Pair.Value && Target->IsA(Pair.Value->GetDesiredComponentClass()))
		{
			Binding->SetControlledComponent(Pair.Key, Target);
		}
		if (ULiveLinkTransformController* Transform = Cast<ULiveLinkTransformController>(Pair.Value))
		{
			Transform->TransformData.bWorldTransform = GetJsonBoolField(Payload, TEXT("worldTransform"), Transform->TransformData.bWorldTransform);
		}
	}
	Binding->bUpdateInEditor = GetJsonBoolField(Payload, TEXT("updateInEditor"), true);
	FProperty* UpdateInEditor = FindFProperty<FProperty>(ULiveLinkComponentController::StaticClass(), GET_MEMBER_NAME_CHECKED(ULiveLinkComponentController, bUpdateInEditor));
	FPropertyChangedEvent Changed(UpdateInEditor);
	Binding->PostEditChangeProperty(Changed);
	if (Binding->bUpdateInEditor)
	{
		Binding->TickComponent(0.f, LEVELTICK_All, &Binding->PrimaryComponentTick);
	}
	Transaction.Keep();

	// The bind is checked on its own actor and subject: every other subject read against this one actor's bindings was
	// reported unbound, even when another actor follows it.
	TArray<FSubject> Subjects = GatherSubjects(*LiveLink);
	Subjects.RemoveAll([&SubjectName](const FSubject& Each) { return Each.Name != SubjectName; });
	const TSharedPtr<FJsonObject> Result = Verify(Subjects, GatherBindings(*LiveLink, *World, Actor), {}, false);
	Result->SetStringField(TEXT("actorName"), Actor->GetActorLabel());
	Result->SetStringField(TEXT("component"), Binding->GetName());
	Result->SetBoolField(TEXT("created"), bMade);
	Result->SetStringField(TEXT("subject"), SubjectName);
	Result->SetStringField(TEXT("role"), ShortRole(Role->GetName()));
	Result->SetStringField(TEXT("target"), Target->GetName());
	Result->SetStringField(TEXT("broadcast"), BroadcastName);
	Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Bound %s.%s to %s as %s; %s."), *Actor->GetActorLabel(), *Target->GetName(),
		*SubjectName, *ShortRole(Role->GetName()), *Result->GetStringField(TEXT("verdict"))), Result);
	return true;
}
#else
bool HandleBindLiveLinkSubject(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>&, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	Bridge.SendAutomationError(Socket, RequestId, TEXT("This engine's Live Link plugin lacks the API EngineWire's Live Link bridge is written against (a controller component set by the component it drives), so nothing of it was linked: use a newer engine."), TEXT("ENGINE_VERSION_UNSUPPORTED"));
	return true;
}
#endif
} // namespace McpLiveLink
