// Copyright (c) 2025 EngineWire Contributors
// The pure parts of digital twins: MQTT topic filters (validity, matching, overlap), the payload read and the mapping
// the twin's graph performs, written here the same way so the audit can say what each target should hold.
#include "Domains/Blueprint/Twin/McpTwin.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonWriter.h"

namespace McpTwin {
namespace {
// Topic levels compare case-sensitively (MQTT 4.7.3); FString's == ignores case.
// The levels between slashes, empty ones kept: "a//b/" is a, "", b, "".
TArray<FString> Levels(const FString &Text) {
  TArray<FString> Out = {FString()};
  for (const TCHAR Char : Text) {
    if (Char == TEXT('/')) {
      Out.Add(FString());
    } else {
      Out.Last().AppendChar(Char);
    }
  }
  return Out;
}

const TCHAR *KindName(EKind Kind) {
  return Kind == EKind::Integer ? TEXT("integer") : Kind == EKind::Bool ? TEXT("bool") : Kind == EKind::Color ? TEXT("color") : TEXT("number");
}

TSharedPtr<FJsonObject> ColorJson(const FLinearColor &Color) {
  const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
  Out->SetNumberField(TEXT("r"), Color.R);
  Out->SetNumberField(TEXT("g"), Color.G);
  Out->SetNumberField(TEXT("b"), Color.B);
  Out->SetNumberField(TEXT("a"), Color.A);
  return Out;
}

FLinearColor ColorFrom(const TSharedPtr<FJsonObject> &Object, const TCHAR *Field, const FLinearColor &Default) {
  const TSharedPtr<FJsonObject> *Color = nullptr;
  if (!Object->TryGetObjectField(Field, Color)) {
    return Default;
  }
  double R = 0, G = 0, B = 0, A = 1;
  (*Color)->TryGetNumberField(TEXT("r"), R);
  (*Color)->TryGetNumberField(TEXT("g"), G);
  (*Color)->TryGetNumberField(TEXT("b"), B);
  (*Color)->TryGetNumberField(TEXT("a"), A);
  return FLinearColor(float(R), float(G), float(B), float(A));
}
} // namespace

bool ValidFilter(const FString &Filter, FString &OutWhy) {
  if (Filter.IsEmpty() || Filter.Len() > 65535) {
    OutWhy = TEXT("a topic filter is one to 65535 characters");
    return false;
  }
  const TArray<FString> Parts = Levels(Filter);
  for (int32 Each = 0; Each < Parts.Num(); ++Each) {
    if (Parts[Each].Contains(TEXT("#")) && (Parts[Each] != TEXT("#") || Each != Parts.Num() - 1)) {
      OutWhy = FString::Printf(TEXT("'%s': # stands alone as the last level"), *Filter);
      return false;
    }
    if (Parts[Each].Contains(TEXT("+")) && Parts[Each] != TEXT("+")) {
      OutWhy = FString::Printf(TEXT("'%s': + stands alone as a whole level"), *Filter);
      return false;
    }
  }
  return true;
}

bool Matches(const FString &Filter, const FString &Topic) {
  if (Topic.Contains(TEXT("+")) || Topic.Contains(TEXT("#"))) {
    return false;
  }
  const TArray<FString> F = Levels(Filter), T = Levels(Topic);
  if (Topic.StartsWith(TEXT("$")) && F.Num() > 0 && (F[0] == TEXT("+") || F[0] == TEXT("#"))) {
    return false;
  }
  for (int32 Each = 0; Each < F.Num(); ++Each) {
    if (F[Each] == TEXT("#")) {
      return true; // also its parent: sport/# matches sport
    }
    if (Each >= T.Num() || (F[Each] != TEXT("+") && !F[Each].Equals(T[Each], ESearchCase::CaseSensitive))) {
      return false;
    }
  }
  return F.Num() == T.Num();
}

bool Overlap(const FString &A, const FString &B) {
  const TArray<FString> X = Levels(A), Y = Levels(B);
  // A wildcard first level matches no topic starting with $ (4.7.2), so it shares none with a filter that names one.
  const auto Hides = [](const TArray<FString> &Wild, const TArray<FString> &Named) {
    return (Wild[0] == TEXT("+") || Wild[0] == TEXT("#")) && Named[0].StartsWith(TEXT("$"));
  };
  if (Hides(X, Y) || Hides(Y, X)) {
    return false;
  }
  for (int32 Each = 0;; ++Each) {
    const bool bXEnd = Each >= X.Num(), bYEnd = Each >= Y.Num();
    if (bXEnd || bYEnd) {
      // One ended: the other matches it only through a # that is all it has left.
      return (bXEnd && bYEnd) || (bXEnd ? Y.Num() == Each + 1 && Y[Each] == TEXT("#") : X.Num() == Each + 1 && X[Each] == TEXT("#"));
    }
    if (X[Each] == TEXT("#") || Y[Each] == TEXT("#")) {
      return true;
    }
    if (X[Each] != TEXT("+") && Y[Each] != TEXT("+") && !X[Each].Equals(Y[Each], ESearchCase::CaseSensitive)) {
      return false;
    }
  }
}

FString SampleTopic(const FString &Filter) {
  TArray<FString> Parts = Levels(Filter);
  for (FString &Part : Parts) {
    Part = Part == TEXT("+") || Part == TEXT("#") ? TEXT("sample") : Part;
  }
  return FString::Join(Parts, TEXT("/"));
}

bool Read(const FString &Payload, const FString &Field, double &OutValue) {
  const bool bWhole = Field.IsEmpty();
  // The key with its colon, case-sensitive as JSON keys are: a string value equal to the key is not taken for it.
  FString Left, Rest;
  const bool bFound = !bWhole && Payload.Split(TEXT("\"") + Field + TEXT("\":"), &Left, &Rest, ESearchCase::CaseSensitive, ESearchDir::FromStart);
  const FString Clean = (bWhole ? Payload : bFound ? Rest : FString()).Replace(TEXT("\""), TEXT(""), ESearchCase::IgnoreCase);
  const FString Trimmed = Clean.TrimStart();
  const bool bWord = Trimmed.StartsWith(TEXT("true"), ESearchCase::IgnoreCase) || Trimmed.StartsWith(TEXT("on"), ESearchCase::IgnoreCase);
  OutValue = bWord ? 1.0 : FCString::Atod(*Clean);
  return bWhole || bFound;
}

double Scaled(const FBinding &Binding, double Value) {
  if (Binding.Kind == EKind::Bool) {
    return Value > Binding.Threshold ? 1.0 : 0.0;
  }
  const double Mapped = Binding.bMapped ? FMath::GetMappedRangeValueClamped(FVector2D(Binding.InMin, Binding.InMax), FVector2D(Binding.OutMin, Binding.OutMax), Value) : Value;
  return Binding.Kind == EKind::Integer ? double(FMath::RoundToInt(Mapped)) : Mapped;
}

FLinearColor ColorOf(const FBinding &Binding, double Value) {
  const float Alpha = float(FMath::GetMappedRangeValueClamped(FVector2D(Binding.bMapped ? Binding.InMin : 0.0, Binding.bMapped ? Binding.InMax : 1.0), FVector2D(0.0, 1.0), Value));
  return Binding.Low + Alpha * (Binding.High - Binding.Low);
}

TArray<FString> SamplePayloads(const FBinding &Binding) {
  TArray<FString> Values;
  if (Binding.Kind == EKind::Bool) {
    Values = {TEXT("ON"), TEXT("off"), TEXT("true"), FString::SanitizeFloat(Binding.Threshold + 1.0), FString::SanitizeFloat(Binding.Threshold - 1.0)};
  } else {
    const double Low = Binding.bMapped ? FMath::Min(Binding.InMin, Binding.InMax) : 0.0, High = Binding.bMapped ? FMath::Max(Binding.InMin, Binding.InMax) : 10.0;
    for (const double Share : {-0.25, 0.3, 1.25}) {
      Values.Add(FString::SanitizeFloat(Low + Share * (High - Low)));
    }
  }
  TArray<FString> Out;
  for (const FString &Value : Values) {
    const bool bWord = !Value.IsNumeric();
    Out.Add(Binding.Field.IsEmpty() ? Value
                                     : FString::Printf(TEXT("{\"ts\": 1700000000, \"%s\": %s%s%s, \"unit\": \"x\"}"), *Binding.Field,
                                                       bWord ? TEXT("\"") : TEXT(""), *Value, bWord ? TEXT("\"") : TEXT("")));
  }
  return Out;
}

FString Store(const TArray<FBinding> &Bindings) {
  TArray<TSharedPtr<FJsonValue>> Rows;
  for (const FBinding &B : Bindings) {
    const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
    Row->SetStringField(TEXT("topic"), B.Topic);
    Row->SetStringField(TEXT("field"), B.Field);
    Row->SetStringField(TEXT("target"), B.Target);
    Row->SetStringField(TEXT("component"), B.Component);
    Row->SetStringField(B.bProperty ? TEXT("property") : TEXT("function"), B.Member);
    Row->SetStringField(TEXT("readProperty"), B.ReadBack);
    Row->SetStringField(TEXT("kind"), KindName(B.Kind));
    if (B.bMapped) {
      const TSharedPtr<FJsonObject> Map = MakeShared<FJsonObject>();
      Map->SetNumberField(TEXT("inMin"), B.InMin);
      Map->SetNumberField(TEXT("inMax"), B.InMax);
      Map->SetNumberField(TEXT("outMin"), B.OutMin);
      Map->SetNumberField(TEXT("outMax"), B.OutMax);
      Row->SetObjectField(TEXT("map"), Map);
    }
    Row->SetNumberField(TEXT("threshold"), B.Threshold);
    const TSharedPtr<FJsonObject> Colors = MakeShared<FJsonObject>();
    Colors->SetObjectField(TEXT("low"), ColorJson(B.Low));
    Colors->SetObjectField(TEXT("high"), ColorJson(B.High));
    Row->SetObjectField(TEXT("colors"), Colors);
    Rows.Add(MakeShared<FJsonValueObject>(Row));
  }
  FString Out;
  const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Out);
  FJsonSerializer::Serialize(Rows, Writer);
  return Out;
}

bool ReadBinding(const TSharedPtr<FJsonObject> &Entry, FBinding &Out, FString &OutWhy) {
  Out.Topic = Entry->GetStringField(TEXT("topic"));
  Out.Target = Entry->GetStringField(TEXT("target"));
  Entry->TryGetStringField(TEXT("field"), Out.Field);
  Entry->TryGetStringField(TEXT("component"), Out.Component);
  Entry->TryGetStringField(TEXT("readProperty"), Out.ReadBack);
  FString Function, Property, Kind;
  Entry->TryGetStringField(TEXT("function"), Function);
  Entry->TryGetStringField(TEXT("property"), Property);
  if (!ValidFilter(Out.Topic, OutWhy) || Out.Target.IsEmpty() || Function.IsEmpty() == Property.IsEmpty()) {
    OutWhy = !OutWhy.IsEmpty() ? OutWhy : Out.Target.IsEmpty() ? TEXT("target names the actor it drives") : TEXT("name one of function (a setter) or property");
    return false;
  }
  Out.bProperty = !Property.IsEmpty();
  Out.Member = Out.bProperty ? Property : Function;
  if (Entry->TryGetStringField(TEXT("kind"), Kind)) {
    Out.Kind = Kind == TEXT("integer") ? EKind::Integer : Kind == TEXT("bool") ? EKind::Bool : Kind == TEXT("color") ? EKind::Color : EKind::Number;
  }
  const TSharedPtr<FJsonObject> *Map = nullptr;
  if (Entry->TryGetObjectField(TEXT("map"), Map)) {
    Out.bMapped = true;
    Out.InMin = (*Map)->GetNumberField(TEXT("inMin"));
    Out.InMax = (*Map)->GetNumberField(TEXT("inMax"));
    Out.OutMin = (*Map)->GetNumberField(TEXT("outMin"));
    Out.OutMax = (*Map)->GetNumberField(TEXT("outMax"));
    if (FMath::IsNearlyEqual(Out.InMin, Out.InMax)) {
      OutWhy = FString::Printf(TEXT("%s: map's inMin and inMax are the same"), *Out.Topic);
      return false;
    }
  }
  Entry->TryGetNumberField(TEXT("threshold"), Out.Threshold);
  const TSharedPtr<FJsonObject> *Colors = nullptr;
  if (Entry->TryGetObjectField(TEXT("colors"), Colors)) {
    Out.Low = ColorFrom(*Colors, TEXT("low"), Out.Low);
    Out.High = ColorFrom(*Colors, TEXT("high"), Out.High);
  }
  return true;
}

bool Parse(const FString &Text, TArray<FBinding> &Out, FString &OutWhy) {
  TArray<TSharedPtr<FJsonValue>> Rows;
  if (!FJsonSerializer::Deserialize(TJsonReaderFactory<TCHAR>::Create(Text), Rows)) {
    OutWhy = TEXT("the twin's TwinSpec is not the JSON compile_digital_twin writes");
    return false;
  }
  for (const TSharedPtr<FJsonValue> &Row : Rows) {
    FBinding Binding;
    const TSharedPtr<FJsonObject> *Object = nullptr;
    if (!Row->TryGetObject(Object) || !ReadBinding(*Object, Binding, OutWhy)) {
      return false;
    }
    Out.Add(Binding);
  }
  return true;
}
} // namespace McpTwin
