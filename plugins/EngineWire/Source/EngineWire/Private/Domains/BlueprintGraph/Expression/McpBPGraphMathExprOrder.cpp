#include "Domains/BlueprintGraph/Expression/McpBPGraphMathExpr.h"

#include "EdGraph/EdGraphPin.h"
#include "Internationalization/Text.h"
#include "K2Node_FormatText.h"
#include "K2Node_MathExpression.h"

namespace McpBlueprintMathExpression
{
namespace
{
// What Node makes its inputs of, as its text has it; empty for a node whose inputs are its own.
TArray<FString> WordsOf(const UEdGraphNode& Node)
{
  if (const UK2Node_MathExpression* const Formula = Cast<UK2Node_MathExpression>(&Node))
  {
    return TokenizeExpression(Formula->Expression);
  }
  TArray<FString> Words;
  const UEdGraphPin* const Format = Node.IsA<UK2Node_FormatText>() ? Node.FindPin(TEXT("Format"), EGPD_Input) : nullptr;
  if (Format && Format->LinkedTo.Num() == 0) // a text wired in names none: its arguments are added by hand
  {
    FText::GetFormatPatternParameters(Format->DefaultTextValue, Words);
    Words.Insert(TEXT("Format"), 0);
  }
  return Words;
}
} // namespace

TArray<UEdGraphPin*> PinsInOrder(const UEdGraphNode& Node)
{
  TArray<UEdGraphPin*> Pins = Node.Pins;
  const TArray<FString> Words = WordsOf(Node);
  if (Words.Num() == 0)
  {
    return Pins;
  }
  const auto Place = [&Words](const UEdGraphPin& Pin)
  {
    const int32 At = Words.IndexOfByKey(Pin.PinName.ToString()); // in any case, as the node finds an input by its name
    return At == INDEX_NONE ? Words.Num() : At;
  };
  Pins.Remove(nullptr);
  Pins.StableSort([&Place](const UEdGraphPin& A, const UEdGraphPin& B) { return Place(A) < Place(B); });
  return Pins;
}
} // namespace McpBlueprintMathExpression
