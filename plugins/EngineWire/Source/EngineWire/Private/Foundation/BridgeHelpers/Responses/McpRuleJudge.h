// Copyright (c) 2025 EngineWire Contributors
// The rule tally an audit reports: each rule's {checked, failed}, and the first 50 violations as {rule, where}.
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

struct FMcpRuleJudge {
  TMap<FString, TPair<int32, int32>> Rules; // checked, failed
  TArray<TSharedPtr<FJsonValue>> Violations;

  // One check of Rule; Where says what broke it (built only by the caller, so keep it cheap or guard it).
  void operator()(const TCHAR *Rule, bool bHolds, const FString &Where) {
    TPair<int32, int32> &Count = Rules.FindOrAdd(Rule);
    ++Count.Key;
    if (bHolds) {
      return;
    }
    ++Count.Value;
    if (Violations.Num() < 50) {
      const TSharedPtr<FJsonObject> V = MakeShared<FJsonObject>();
      V->SetStringField(TEXT("rule"), Rule);
      V->SetStringField(TEXT("where"), Where);
      Violations.Add(MakeShared<FJsonValueObject>(V));
    }
  }

  int32 Failed() const {
    int32 N = 0;
    for (const TPair<FString, TPair<int32, int32>> &Rule : Rules) {
      N += Rule.Value.Value;
    }
    return N;
  }

  // The broken rules in words, each with the last of its violations, its tally: a message says it to a caller who keeps no more
  // of a proof than its verdict.
  static FString InWords(const TArray<TSharedPtr<FJsonValue>> &Broken) {
    TMap<FString, FString> Last;
    for (const TSharedPtr<FJsonValue> &Violation : Broken) {
      Last.Add(Violation->AsObject()->GetStringField(TEXT("rule")), Violation->AsObject()->GetStringField(TEXT("where")));
    }
    TArray<FString> Said;
    for (const TPair<FString, FString> &Rule : Last) {
      Said.Add(Rule.Key + TEXT(": ") + Rule.Value);
    }
    return FString::Join(Said, TEXT("; "));
  }

  // rules (every name in Names, in that order, zero when never checked), failed and violations, into Out.
  void WriteInto(const TSharedPtr<FJsonObject> &Out, std::initializer_list<const TCHAR *> Names) const {
    const TSharedPtr<FJsonObject> Table = MakeShared<FJsonObject>();
    for (const TCHAR *Name : Names) {
      const TPair<int32, int32> *Count = Rules.Find(Name);
      const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
      Row->SetNumberField(TEXT("checked"), Count ? Count->Key : 0);
      Row->SetNumberField(TEXT("failed"), Count ? Count->Value : 0);
      Table->SetObjectField(Name, Row);
    }
    Out->SetNumberField(TEXT("failed"), Failed());
    Out->SetObjectField(TEXT("rules"), Table);
    Out->SetArrayField(TEXT("violations"), Violations);
  }
};
