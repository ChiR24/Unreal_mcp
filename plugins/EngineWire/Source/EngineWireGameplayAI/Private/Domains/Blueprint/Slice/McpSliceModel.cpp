// Copyright (c) 2025 EngineWire Contributors
// The vertical slice's director as a pure model: its state, one step at a location, and the spec it stores.
#include "Domains/Blueprint/Slice/McpSlice.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace McpSlice {
namespace {
bool IsSet(const TArray<bool> &Flags, int32 Index) { return Flags.IsValidIndex(Index) && Flags[Index]; }

TArray<TSharedPtr<FJsonValue>> Rows(const TArray<FEntity> &Entities) {
  TArray<TSharedPtr<FJsonValue>> Out;
  for (const FEntity &E : Entities) {
    const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
    Row->SetStringField(TEXT("name"), E.Name);
    Row->SetNumberField(TEXT("type"), E.Type);
    Row->SetBoolField(TEXT("consumes"), E.bConsumes);
    Out.Add(MakeShared<FJsonValueObject>(Row));
  }
  return Out;
}

bool ReadRows(const TSharedPtr<FJsonObject> &Root, const TCHAR *Field, int32 Types, bool bTyped, TArray<FEntity> &Out) {
  const TArray<TSharedPtr<FJsonValue>> *Entries = nullptr;
  if (!Root->TryGetArrayField(Field, Entries)) {
    return false;
  }
  for (const TSharedPtr<FJsonValue> &Value : *Entries) {
    const TSharedPtr<FJsonObject> Row = Value.IsValid() ? Value->AsObject() : nullptr;
    if (!Row) {
      return false;
    }
    FEntity &E = Out.AddDefaulted_GetRef();
    E.Name = Row->GetStringField(TEXT("name"));
    E.Type = static_cast<int32>(Row->GetNumberField(TEXT("type")));
    E.bConsumes = Row->GetBoolField(TEXT("consumes"));
    if (bTyped && (E.Type < 0 || E.Type >= Types)) {
      return false;
    }
  }
  return true;
}
} // namespace

FState Initial(const FSpec &Spec) {
  FState S;
  S.Held.Init(0, Spec.Types.Num());
  S.Taken.Init(false, Spec.Keys.Num());
  S.Opened.Init(false, Spec.Locks.Num());
  S.Reached.Init(false, Spec.Goals.Num());
  S.Got.Init(false, Spec.Treasures.Num());
  return S;
}

void Step(const FSpec &Spec, const FTouch &Touch, FState &S) {
  for (int32 I = 0; I < Spec.Keys.Num(); ++I) {
    if (!S.Taken[I] && IsSet(Touch.Keys, I)) {
      S.Taken[I] = true;
      ++S.Held[Spec.Keys[I].Type];
    }
  }
  for (int32 I = 0; I < Spec.Treasures.Num(); ++I) {
    if (!S.Got[I] && IsSet(Touch.Treasures, I)) {
      S.Got[I] = true;
      ++S.Score;
    }
  }
  for (int32 I = 0; I < Spec.Locks.Num(); ++I) {
    const int32 Type = Spec.Locks[I].Type;
    if (!S.Opened[I] && IsSet(Touch.Locks, I) && S.Held[Type] > 0) {
      S.Opened[I] = true;
      S.Held[Type] -= Spec.Locks[I].bConsumes ? 1 : 0;
    }
  }
  for (int32 I = 0; I < Spec.Goals.Num(); ++I) {
    S.Reached[I] = S.Reached[I] || IsSet(Touch.Goals, I);
  }
  bool bAll = true;
  for (const bool bReached : S.Reached) {
    bAll = bAll && bReached;
  }
  for (const bool bGot : S.Got) {
    bAll = bAll && (bGot || !Spec.bRequireTreasures);
  }
  S.bWon = S.bWon || bAll;
}

bool Same(const FSpec &Spec, const FState &Want, const FState &Have, FString &OutWhy) {
  auto Agree = [&OutWhy](const TCHAR *What, const TArray<FEntity> &Entities, const TArray<bool> &A, const TArray<bool> &B) {
    for (int32 I = 0; I < Entities.Num(); ++I) {
      if (IsSet(A, I) != IsSet(B, I)) {
        OutWhy = FString::Printf(TEXT("%s %s: the model says %s, the director %s"), What, *Entities[I].Name, IsSet(A, I) ? TEXT("yes") : TEXT("no"),
                                 IsSet(B, I) ? TEXT("yes") : TEXT("no"));
        return false;
      }
    }
    return true;
  };
  if (!Agree(TEXT("taken"), Spec.Keys, Want.Taken, Have.Taken) || !Agree(TEXT("opened"), Spec.Locks, Want.Opened, Have.Opened) ||
      !Agree(TEXT("reached"), Spec.Goals, Want.Reached, Have.Reached) || !Agree(TEXT("got"), Spec.Treasures, Want.Got, Have.Got)) {
    return false;
  }
  for (int32 T = 0; T < Spec.Types.Num(); ++T) {
    const int32 A = Want.Held.IsValidIndex(T) ? Want.Held[T] : 0, B = Have.Held.IsValidIndex(T) ? Have.Held[T] : 0;
    if (A != B) {
      OutWhy = FString::Printf(TEXT("%s keys held: the model says %d, the director %d"), *Spec.Types[T], A, B);
      return false;
    }
  }
  if (Want.Score != Have.Score || Want.bWon != Have.bWon) {
    OutWhy = FString::Printf(TEXT("score %d won %s by the model, score %d won %s on the director"), Want.Score, Want.bWon ? TEXT("yes") : TEXT("no"), Have.Score,
                             Have.bWon ? TEXT("yes") : TEXT("no"));
    return false;
  }
  return true;
}

FString Store(const FSpec &Spec) {
  const TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
  TArray<TSharedPtr<FJsonValue>> Types;
  for (const FString &Type : Spec.Types) {
    Types.Add(MakeShared<FJsonValueString>(Type));
  }
  Root->SetArrayField(TEXT("types"), Types);
  Root->SetArrayField(TEXT("keys"), Rows(Spec.Keys));
  Root->SetArrayField(TEXT("locks"), Rows(Spec.Locks));
  Root->SetArrayField(TEXT("goals"), Rows(Spec.Goals));
  Root->SetArrayField(TEXT("treasures"), Rows(Spec.Treasures));
  Root->SetBoolField(TEXT("requireTreasures"), Spec.bRequireTreasures);
  Root->SetNumberField(TEXT("reach"), Spec.Reach);
  Root->SetNumberField(TEXT("timeLimit"), Spec.TimeLimit);
  Root->SetStringField(TEXT("nextLevel"), Spec.NextLevel);
  FString Out;
  const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Out);
  FJsonSerializer::Serialize(Root.ToSharedRef(), Writer);
  return Out;
}

bool Parse(const FString &Text, FSpec &Out, FString &OutWhy) {
  TSharedPtr<FJsonObject> Root;
  const TArray<TSharedPtr<FJsonValue>> *Types = nullptr;
  if (!FJsonSerializer::Deserialize(TJsonReaderFactory<TCHAR>::Create(Text), Root) || !Root || !Root->TryGetArrayField(TEXT("types"), Types)) {
    OutWhy = TEXT("the director's SliceSpec is not the JSON compile_vertical_slice writes");
    return false;
  }
  Out = FSpec();
  for (const TSharedPtr<FJsonValue> &Type : *Types) {
    Out.Types.Add(Type.IsValid() ? Type->AsString() : FString());
  }
  const int32 N = Out.Types.Num();
  if (!ReadRows(Root, TEXT("keys"), N, true, Out.Keys) || !ReadRows(Root, TEXT("locks"), N, true, Out.Locks) ||
      !ReadRows(Root, TEXT("goals"), N, false, Out.Goals) || !ReadRows(Root, TEXT("treasures"), N, false, Out.Treasures)) {
    OutWhy = TEXT("the director's SliceSpec is not the JSON compile_vertical_slice writes");
    return false;
  }
  Out.bRequireTreasures = Root->GetBoolField(TEXT("requireTreasures"));
  Out.Reach = Root->GetNumberField(TEXT("reach"));
  Out.TimeLimit = Root->GetNumberField(TEXT("timeLimit"));
  Out.NextLevel = Root->GetStringField(TEXT("nextLevel"));
  return true;
}
} // namespace McpSlice
