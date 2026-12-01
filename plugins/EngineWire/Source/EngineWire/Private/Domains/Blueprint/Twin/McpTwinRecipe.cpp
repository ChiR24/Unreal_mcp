// Copyright (c) 2025 EngineWire Contributors
// The digital twin as a behaviour recipe (McpBlueprintBehaviour::Author), built from its bindings: plain engine nodes
// and the MQTT plugin's own Blueprint calls, so the twin runs in a packaged game with no plugin code of ours.
//   BeginPlay: Make MQTTURL from BrokerHost, BrokerPort, BrokerUsername, BrokerPassword -> Create Client -> TwinClient
//              -> Connect, its OnConnect a matching event TwinConnected -> per binding: Subscribe(topic) -> Set On
//              Message Handler, a matching event TwinMessage<i> -> Get Payload String -> TwinApply<i>.
//   TwinRead(Payload, Field) -> Value, Found: the read McpTwin::Read models.
//   TwinApply<i>(Payload): TwinRead -> when found and the target is valid, mapped, into the setter or property.
#include "Domains/Blueprint/Twin/McpTwin.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "UObject/UnrealType.h"

namespace McpTwin {
namespace {
const TCHAR *const Strings = TEXT("/Script/Engine.KismetStringLibrary");
const TCHAR *const Math = TEXT("/Script/Engine.KismetMathLibrary");
const TCHAR *const System = TEXT("/Script/Engine.KismetSystemLibrary");
const TCHAR *const Subsystem = TEXT("/Script/MQTTCore.MQTTSubsystem");
const TCHAR *const Client = TEXT("/Script/MQTTCore.MQTTClientObject");
const TCHAR *const Subscription = TEXT("/Script/MQTTCore.MQTTSubscriptionObject");

struct FSteps {
  TArray<TSharedPtr<FJsonValue>> Out;
  TSharedPtr<FJsonObject> Node(const FString &Id, const FString &Type, const FString &Member = FString(), const FString &Class = FString()) {
    const TSharedPtr<FJsonObject> Step = MakeShared<FJsonObject>();
    Step->SetStringField(TEXT("edit"), TEXT("create_node"));
    Step->SetStringField(TEXT("id"), Id);
    Step->SetStringField(TEXT("nodeType"), Type);
    if (!Member.IsEmpty()) {
      Step->SetStringField(TEXT("memberName"), Member);
    }
    if (!Class.IsEmpty()) {
      Step->SetStringField(TEXT("memberClass"), Class);
    }
    Out.Add(MakeShared<FJsonValueObject>(Step));
    return Step;
  }
  TSharedPtr<FJsonObject> Call(const FString &Id, const FString &Member, const FString &Class, std::initializer_list<TPair<const TCHAR *, FString>> Defaults = {}) {
    const TSharedPtr<FJsonObject> Step = Node(Id, TEXT("CallFunction"), Member, Class);
    if (Defaults.size() > 0) {
      const TSharedPtr<FJsonObject> Pins = MakeShared<FJsonObject>();
      for (const TPair<const TCHAR *, FString> &Each : Defaults) {
        Pins->SetStringField(Each.Key, Each.Value);
      }
      Step->SetObjectField(TEXT("pinDefaults"), Pins);
    }
    return Step;
  }
  void Link(const FString &From, const FString &To) {
    const TSharedPtr<FJsonObject> Step = MakeShared<FJsonObject>();
    Step->SetStringField(TEXT("edit"), TEXT("connect_pins"));
    Step->SetStringField(TEXT("from"), From);
    Step->SetStringField(TEXT("to"), To);
    Out.Add(MakeShared<FJsonValueObject>(Step));
  }
};

TSharedPtr<FJsonValue> Variable(const FString &Name, const FString &Type, const FString &Default, bool bEditable) {
  const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
  Out->SetStringField(TEXT("variableName"), Name);
  Out->SetStringField(TEXT("variableType"), Type);
  if (!Default.IsEmpty()) {
    Out->SetStringField(TEXT("defaultValue"), Default);
  }
  Out->SetStringField(TEXT("category"), TEXT("Twin"));
  Out->SetBoolField(TEXT("instanceEditable"), bEditable);
  return MakeShared<FJsonValueObject>(Out);
}

TSharedPtr<FJsonValue> Pin(const FString &Name, const FString &Type) {
  const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
  Out->SetStringField(TEXT("name"), Name);
  Out->SetStringField(TEXT("type"), Type);
  return MakeShared<FJsonValueObject>(Out);
}

TSharedPtr<FJsonValue> Function(const FString &Id, const FString &Name, TArray<TSharedPtr<FJsonValue>> Inputs, TArray<TSharedPtr<FJsonValue>> Outputs,
                                bool bPure, const FSteps &Steps) {
  const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
  Out->SetStringField(TEXT("id"), Id);
  Out->SetStringField(TEXT("functionName"), Name);
  Out->SetArrayField(TEXT("inputs"), Inputs);
  Out->SetArrayField(TEXT("outputs"), Outputs);
  Out->SetBoolField(TEXT("pure"), bPure);
  Out->SetArrayField(TEXT("operations"), Steps.Out);
  return MakeShared<FJsonValueObject>(Out);
}

FString ColorText(const FLinearColor &Color) {
  return FString::Printf(TEXT("(R=%f,G=%f,B=%f,A=%f)"), Color.R, Color.G, Color.B, Color.A);
}

// TwinRead: the text after the first "field": in the payload (the payload itself with no field), unquoted; a leading true
// or on reads 1, else its leading number. A text read of the first such key, not a JSON parse: a nested key of that name
// written before it is read first (McpTwin::Read, which the audit holds the graph to, reads it the same way).
FSteps ReadSteps() {
  FSteps S;
  S.Call(TEXT("trOpen"), TEXT("Concat_StrStr"), Strings, {{TEXT("A"), TEXT("\"")}});
  // The key with its colon, so a string value equal to the key is not taken for it; JSON keys are case-sensitive.
  S.Call(TEXT("trKey"), TEXT("Concat_StrStr"), Strings, {{TEXT("B"), TEXT("\":")}});
  S.Call(TEXT("trAfterKey"), TEXT("Split"), Strings, {{TEXT("SearchCase"), TEXT("CaseSensitive")}});
  S.Call(TEXT("trWhole"), TEXT("IsEmpty"), Strings);
  S.Call(TEXT("trSource"), TEXT("SelectString"), Math);
  S.Call(TEXT("trClean"), TEXT("Replace"), Strings, {{TEXT("From"), TEXT("\"")}});
  S.Call(TEXT("trTrim"), TEXT("Trim"), Strings);
  S.Call(TEXT("trTrue"), TEXT("StartsWith"), Strings, {{TEXT("InPrefix"), TEXT("true")}});
  S.Call(TEXT("trOn"), TEXT("StartsWith"), Strings, {{TEXT("InPrefix"), TEXT("on")}});
  S.Call(TEXT("trWord"), TEXT("BooleanOR"), Math);
  S.Call(TEXT("trNumber"), TEXT("Conv_StringToDouble"), Strings);
  S.Call(TEXT("trValue"), TEXT("SelectFloat"), Math, {{TEXT("A"), TEXT("1.0")}});
  S.Call(TEXT("trFound"), TEXT("BooleanOR"), Math);
  for (const TPair<const TCHAR *, const TCHAR *> &L : std::initializer_list<TPair<const TCHAR *, const TCHAR *>>{
           {TEXT("$twr.Field"), TEXT("$trOpen.B")}, {TEXT("$trOpen.ReturnValue"), TEXT("$trKey.A")},
           {TEXT("$twr.Payload"), TEXT("$trAfterKey.SourceString")}, {TEXT("$trKey.ReturnValue"), TEXT("$trAfterKey.InStr")},
           {TEXT("$twr.Field"), TEXT("$trWhole.InString")},
           {TEXT("$twr.Payload"), TEXT("$trSource.A")}, {TEXT("$trAfterKey.RightS"), TEXT("$trSource.B")},
           {TEXT("$trWhole.ReturnValue"), TEXT("$trSource.bPickA")}, {TEXT("$trSource.ReturnValue"), TEXT("$trClean.SourceString")},
           {TEXT("$trClean.ReturnValue"), TEXT("$trTrim.SourceString")}, {TEXT("$trTrim.ReturnValue"), TEXT("$trTrue.SourceString")},
           {TEXT("$trTrim.ReturnValue"), TEXT("$trOn.SourceString")}, {TEXT("$trTrue.ReturnValue"), TEXT("$trWord.A")},
           {TEXT("$trOn.ReturnValue"), TEXT("$trWord.B")}, {TEXT("$trClean.ReturnValue"), TEXT("$trNumber.InString")},
           {TEXT("$trNumber.ReturnValue"), TEXT("$trValue.B")}, {TEXT("$trWord.ReturnValue"), TEXT("$trValue.bPickA")},
           {TEXT("$trWhole.ReturnValue"), TEXT("$trFound.A")}, {TEXT("$trAfterKey.ReturnValue"), TEXT("$trFound.B")},
           {TEXT("$trValue.ReturnValue"), TEXT("$twr_return.Value")}, {TEXT("$trFound.ReturnValue"), TEXT("$twr_return.Found")}}) {
    S.Link(L.Key, L.Value);
  }
  return S;
}

// TwinApply<i>: the read, mapped for the binding's kind, into its setter or property when found and the target is set.
FSteps ApplySteps(const FBinding &B, const FResolved &R, int32 I) {
  FSteps S;
  const FString P = FString::Printf(TEXT("ta%d"), I), Fn = FString::Printf(TEXT("$twa%d"), I), Target = FString::Printf(TEXT("Target%d"), I);
  const FString ClassPath = R.Object->GetClass()->GetPathName();
  const TSharedPtr<FJsonObject> Read = S.Call(P + TEXT("Read"), TEXT("TwinRead"), FString());
  if (!B.Field.IsEmpty()) {
    const TSharedPtr<FJsonObject> Pins = MakeShared<FJsonObject>();
    Pins->SetStringField(TEXT("Field"), B.Field);
    Read->SetObjectField(TEXT("pinDefaults"), Pins);
  }
  S.Node(P + TEXT("Target"), TEXT("VariableGet"), Target);
  S.Call(P + TEXT("Valid"), TEXT("IsValid"), System);
  S.Call(P + TEXT("Ready"), TEXT("BooleanAND"), Math);
  S.Node(P + TEXT("Branch"), TEXT("Branch"));
  S.Link(Fn + TEXT(".Payload"), TEXT("$") + P + TEXT("Read.Payload"));
  S.Link(TEXT("$") + P + TEXT("Target.") + Target, TEXT("$") + P + TEXT("Valid.Object"));
  S.Link(TEXT("$") + P + TEXT("Read.Found"), TEXT("$") + P + TEXT("Ready.A"));
  S.Link(TEXT("$") + P + TEXT("Valid.ReturnValue"), TEXT("$") + P + TEXT("Ready.B"));
  S.Link(TEXT("$") + P + TEXT("Ready.ReturnValue"), TEXT("$") + P + TEXT("Branch.Condition"));
  S.Link(Fn + TEXT(".then"), TEXT("$") + P + TEXT("Branch.execute"));
  FString Value = TEXT("$") + P + TEXT("Read.Value");
  const bool bColor = B.Kind == EKind::Color;
  if (B.Kind == EKind::Bool) {
    S.Call(P + TEXT("On"), TEXT("Greater_DoubleDouble"), Math, {{TEXT("B"), FString::SanitizeFloat(B.Threshold)}});
    S.Link(Value, TEXT("$") + P + TEXT("On.A"));
    Value = TEXT("$") + P + TEXT("On.ReturnValue");
  } else if (B.bMapped || bColor) {
    S.Call(P + TEXT("Map"), TEXT("MapRangeClamped"), Math,
           {{TEXT("InRangeA"), FString::SanitizeFloat(B.bMapped ? B.InMin : 0.0)}, {TEXT("InRangeB"), FString::SanitizeFloat(B.bMapped ? B.InMax : 1.0)},
            {TEXT("OutRangeA"), FString::SanitizeFloat(bColor ? 0.0 : B.OutMin)}, {TEXT("OutRangeB"), FString::SanitizeFloat(bColor ? 1.0 : B.OutMax)}});
    S.Link(Value, TEXT("$") + P + TEXT("Map.Value"));
    Value = TEXT("$") + P + TEXT("Map.ReturnValue");
  }
  if (bColor) {
    S.Call(P + TEXT("Ramp"), TEXT("LinearColorLerp"), Math, {{TEXT("A"), ColorText(B.Low)}, {TEXT("B"), ColorText(B.High)}});
    S.Link(Value, TEXT("$") + P + TEXT("Ramp.Alpha"));
    Value = TEXT("$") + P + TEXT("Ramp.ReturnValue");
  } else if (B.Kind == EKind::Integer) {
    S.Call(P + TEXT("Round"), TEXT("Round"), Math);
    S.Link(Value, TEXT("$") + P + TEXT("Round.A"));
    Value = TEXT("$") + P + TEXT("Round.ReturnValue");
  }
  S.Node(P + TEXT("Drive"), B.bProperty ? TEXT("VariableSet") : TEXT("CallFunction"), B.Member, ClassPath);
  S.Link(TEXT("$") + P + TEXT("Target.") + Target, TEXT("$") + P + TEXT("Drive.self"));
  S.Link(Value, TEXT("$") + P + TEXT("Drive.") + R.Value->GetName());
  S.Link(TEXT("$") + P + TEXT("Branch.then"), TEXT("$") + P + TEXT("Drive.execute"));
  return S;
}
} // namespace

TSharedPtr<FJsonObject> Recipe(const TArray<FBinding> &Bindings, const TArray<FResolved> &Resolved, const FBroker &Broker) {
  const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
  Out->SetStringField(TEXT("description"), TEXT("A digital twin: MQTT messages drive actors in the level."));
  Out->SetStringField(TEXT("tag"), TEXT("DigitalTwin"));
  TArray<TSharedPtr<FJsonValue>> Variables = {
      Variable(TEXT("BrokerHost"), TEXT("String"), Broker.Host, true), Variable(TEXT("BrokerPort"), TEXT("Int"), FString::FromInt(Broker.Port), true),
      Variable(TEXT("BrokerUsername"), TEXT("String"), Broker.Username, true), Variable(TEXT("BrokerPassword"), TEXT("String"), FString(), true),
      Variable(TEXT("TwinClient"), FString(TEXT("Object:")) + Client, FString(), false),
      // The bindings, so the audit judges the twin as it stands; quoted, as a string's export text.
      Variable(TEXT("TwinSpec"), TEXT("String"), Store(Bindings), false)};
  TArray<TSharedPtr<FJsonValue>> Functions = {Function(TEXT("twr"), TEXT("TwinRead"), {Pin(TEXT("Payload"), TEXT("String")), Pin(TEXT("Field"), TEXT("String"))},
                                                       {Pin(TEXT("Value"), TEXT("Double")), Pin(TEXT("Found"), TEXT("Bool"))}, true, ReadSteps())};
  for (int32 I = 0; I < Bindings.Num(); ++I) {
    Variables.Add(Variable(FString::Printf(TEXT("Target%d"), I), TEXT("Object:") + Resolved[I].Object->GetClass()->GetPathName(), FString(), true));
    Functions.Add(Function(FString::Printf(TEXT("twa%d"), I), FString::Printf(TEXT("TwinApply%d"), I), {Pin(TEXT("Payload"), TEXT("String"))}, {}, false,
                           ApplySteps(Bindings[I], Resolved[I], I)));
  }
  Out->SetArrayField(TEXT("variables"), Variables);
  Out->SetArrayField(TEXT("functions"), Functions);
  const TSharedPtr<FJsonObject> Hook = MakeShared<FJsonObject>();
  Hook->SetStringField(TEXT("id"), TEXT("twBegin"));
  Hook->SetStringField(TEXT("event"), TEXT("BeginPlay"));
  Out->SetArrayField(TEXT("hooks"), {MakeShared<FJsonValueObject>(Hook)});

  FSteps G;
  G.Node(TEXT("tgUrl"), TEXT("K2Node_MakeStruct"))->SetStringField(TEXT("structPath"), TEXT("/Script/MQTTCore.MQTTURL"));
  for (const TCHAR *Field : {TEXT("Host"), TEXT("Port"), TEXT("Username"), TEXT("Password")}) {
    G.Node(FString(TEXT("tgBroker")) + Field, TEXT("VariableGet"), FString(TEXT("Broker")) + Field);
    G.Link(FString(TEXT("$tgBroker")) + Field + TEXT(".Broker") + Field, FString(TEXT("$tgUrl.")) + Field);
  }
  G.Call(TEXT("tgCreate"), TEXT("GetOrCreateClient"), Subsystem);
  G.Node(TEXT("tgKeep"), TEXT("VariableSet"), TEXT("TwinClient"));
  G.Call(TEXT("tgConnect"), TEXT("Connect"), Client);
  G.Node(TEXT("tgOnConnect"), TEXT("CreateDelegate"), TEXT("Connect"), Client)->SetStringField(TEXT("pinName"), TEXT("InOnConnect"));
  G.Out.Last()->AsObject()->SetStringField(TEXT("eventName"), TEXT("TwinConnected"));
  for (const TPair<const TCHAR *, const TCHAR *> &L : std::initializer_list<TPair<const TCHAR *, const TCHAR *>>{
           {TEXT("$tgUrl.MQTTURL"), TEXT("$tgCreate.InURL")}, {TEXT("$tgCreate.ReturnValue"), TEXT("$tgKeep.TwinClient")},
           {TEXT("$tgKeep.Output_Get"), TEXT("$tgConnect.self")}, {TEXT("$tgOnConnect.OutputDelegate"), TEXT("$tgConnect.InOnConnect")},
           {TEXT("$twBegin.then"), TEXT("$tgCreate.execute")}, {TEXT("$tgCreate.then"), TEXT("$tgKeep.execute")},
           {TEXT("$tgKeep.then"), TEXT("$tgConnect.execute")}}) {
    G.Link(L.Key, L.Value);
  }
  FString Then = TEXT("$tgOnConnect_event.then");
  for (int32 I = 0; I < Bindings.Num(); ++I) {
    const FString P = FString::Printf(TEXT("tg%d"), I);
    G.Node(P + TEXT("Client"), TEXT("VariableGet"), TEXT("TwinClient"));
    G.Call(P + TEXT("Subscribe"), TEXT("Subscribe"), Client, {{TEXT("InTopic"), Bindings[I].Topic}});
    G.Call(P + TEXT("Handle"), TEXT("SetOnMessageHandler"), Subscription);
    G.Node(P + TEXT("OnMessage"), TEXT("CreateDelegate"), TEXT("SetOnMessageHandler"), Subscription)->SetStringField(TEXT("pinName"), TEXT("OnMessageCallback"));
    G.Out.Last()->AsObject()->SetStringField(TEXT("eventName"), FString::Printf(TEXT("TwinMessage%d"), I));
    G.Call(P + TEXT("Payload"), TEXT("GetPayloadString"), Subsystem);
    G.Call(P + TEXT("Apply"), FString::Printf(TEXT("TwinApply%d"), I), FString());
    G.Link(TEXT("$") + P + TEXT("Client.TwinClient"), TEXT("$") + P + TEXT("Subscribe.self"));
    G.Link(TEXT("$") + P + TEXT("Subscribe.ReturnValue"), TEXT("$") + P + TEXT("Handle.self"));
    G.Link(TEXT("$") + P + TEXT("OnMessage.OutputDelegate"), TEXT("$") + P + TEXT("Handle.OnMessageCallback"));
    G.Link(Then, TEXT("$") + P + TEXT("Subscribe.execute"));
    G.Link(TEXT("$") + P + TEXT("Subscribe.then"), TEXT("$") + P + TEXT("Handle.execute"));
    G.Link(TEXT("$") + P + TEXT("OnMessage_event.Message"), TEXT("$") + P + TEXT("Payload.InClientMessage"));
    G.Link(TEXT("$") + P + TEXT("Payload.ReturnValue"), TEXT("$") + P + TEXT("Apply.Payload"));
    G.Link(TEXT("$") + P + TEXT("OnMessage_event.then"), TEXT("$") + P + TEXT("Apply.execute"));
    Then = TEXT("$") + P + TEXT("Handle.then");
  }
  Out->SetArrayField(TEXT("eventGraph"), G.Out);
  return Out;
}
} // namespace McpTwin
