// Copyright (c) 2025 EngineWire Contributors
//
// verify_build_distribution: the UBA/Horde settings and the editor's distributed build controllers, judged, with the
// Horde server named asked for its info (GET /api/v1/server/info) to see that it answers.

#include "Build/McpBuild.h"

#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "HttpModule.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace McpBuild
{
namespace
{
struct FBdProbe
{
	FFacts Facts;
	bool bSent = false;
	double Deadline = 0.0;
	TSharedPtr<IHttpRequest, ESPMode::ThreadSafe> Request;
	TFunction<void(const FFacts&)> Finish;

	void Done()
	{
		if (!bSent)
		{
			bSent = true;
			Finish(Facts);
		}
	}
};
} // namespace

bool HandleVerifyBuildDistribution(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	TWeakObjectPtr<UEngineWireSubsystem> Owner(&Bridge);
	// Sent at once, or from the Horde probe's HTTP callback after the dispatch ended: inside the request's brackets either
	// way (principal, change watch, undo block, journal), which a reply sent straight from the callback would skip.
	auto Send = [Owner, Socket, RequestId](const FFacts& Done) {
		if (UEngineWireSubsystem* Self = Owner.Get())
		{
			Self->RunLatentReply(RequestId, TEXT("system_control verify_build_distribution"), [Self, Socket, RequestId, Done]() {
				const TSharedPtr<FJsonObject> Result = Verify(Done);
				Self->SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Build distribution checked (Horde %s, shaders through %s): %s."), Done.bHordeEnabled ? TEXT("enabled") : TEXT("off"),
					Done.ShaderController.IsEmpty() ? TEXT("local workers") : *Done.ShaderController, *Result->GetStringField(TEXT("verdict"))), Result);
			});
		}
	};
	FFacts Facts = ReadFacts();
	const FSetting* Server = Facts.Horde.Find(TEXT("Server"));
	FString Url = Server ? Server->Value.TrimStartAndEnd().TrimQuotes() : FString();
	if (!GetJsonBoolField(Payload, TEXT("probe"), true) || Url.IsEmpty())
	{
		Send(Facts);
		return true;
	}
	Facts.bProbed = true;
	if (!Url.StartsWith(TEXT("http://")) && !Url.StartsWith(TEXT("https://")))
	{
		// An ini value is cut at "//" unless quoted, so ServerUrl=https://host reads as "https:".
		Facts.ProbeError = Url.EndsWith(TEXT(":")) ? FString::Printf(TEXT("'%s' is a URL cut at '//': an ini value must quote it (ServerUrl=\"https://...\")"), *Url)
												   : FString::Printf(TEXT("'%s' is not an http or https URL"), *Url);
		Send(Facts);
		return true;
	}
	Url.RemoveFromEnd(TEXT("/"));
	const TSharedPtr<FBdProbe> Probe = MakeShared<FBdProbe>();
	Probe->Facts = MoveTemp(Facts);
	Probe->Finish = Send;
	Probe->Deadline = FPlatformTime::Seconds() + FMath::Clamp(GetJsonNumberField(Payload, TEXT("timeoutSeconds"), 5.0), 1.0, 30.0);
	Probe->Request = FHttpModule::Get().CreateRequest();
	Probe->Request->SetURL(Url + TEXT("/api/v1/server/info"));
	Probe->Request->SetVerb(TEXT("GET"));
	Probe->Request->SetHeader(TEXT("Accept"), TEXT("application/json"));
	Probe->Request->OnProcessRequestComplete().BindLambda([Probe](FHttpRequestPtr, FHttpResponsePtr Response, bool bConnected) {
		if (Probe->bSent)
		{
			return;
		}
		FFacts& Out = Probe->Facts;
		Out.HttpStatus = Response.IsValid() ? Response->GetResponseCode() : 0;
		// A server that answers at all is reachable; 401 and 403 mean it wants a sign-in for this endpoint.
		Out.bReachable = bConnected && Out.HttpStatus > 0 && Out.HttpStatus < 500;
		TSharedPtr<FJsonObject> Body;
		if (Out.bReachable && Out.HttpStatus == 200 && FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Response->GetContentAsString()), Body) && Body.IsValid())
		{
			Body->TryGetStringField(TEXT("serverVersion"), Out.ServerVersion);
		}
		if (!Out.bReachable)
		{
			Out.ProbeError = !bConnected ? FString(TEXT("no connection (refused, unresolved or timed out)")) : FString::Printf(TEXT("HTTP %d"), Out.HttpStatus);
		}
		Probe->Done();
	});
	Probe->Request->ProcessRequest();
	// The probe's time limit: a request still open then is cancelled, which completes it unconnected.
	FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Probe](float) {
		if (Probe->bSent)
		{
			// The request's callback holds the probe: let both go.
			Probe->Request->OnProcessRequestComplete().Unbind();
			Probe->Request.Reset();
			return false;
		}
		if (FPlatformTime::Seconds() < Probe->Deadline)
		{
			return true;
		}
		Probe->Facts.ProbeError = TEXT("no answer in time");
		Probe->Done();
		Probe->Request->OnProcessRequestComplete().Unbind();
		Probe->Request->CancelRequest();
		Probe->Request.Reset();
		return false;
	}), 0.1f);
	return true;
}
} // namespace McpBuild
