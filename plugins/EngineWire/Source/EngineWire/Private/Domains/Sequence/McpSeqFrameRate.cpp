#include "Domains/Sequence/McpSeqFrameRate.h"

#include "Dom/JsonObject.h"
#include "String/LexFromString.h"

namespace McpSequenceFrameRate {
namespace {
constexpr double MaxFrameRate = 1000000.0;
constexpr int32 DecimalDenominator = 1000;

// The rate as the editor keeps one typed in: 30 is 30/1 and 29.97 is 30000/1001. Kept as 30000/1000, thirty was none of the
// editor's own rates, since the engine compares both halves.
bool BuildDecimalRate(double Value, FFrameRate &OutRate) {
  if (!FMath::IsFinite(Value) || Value <= 0.0 || Value > MaxFrameRate)
    return false;
  const double Scaled = Value * DecimalDenominator;
  if (Scaled > MAX_int32)
    return false;
  const int32 Numerator = FMath::RoundToInt(Scaled);
  if (Numerator <= 0)
    return false;
  for (const int32 Broadcast : {24, 30, 60}) {
    if (FMath::IsNearlyEqual(Value, Broadcast * 1000.0 / 1001.0, 0.005)) {
      OutRate = FFrameRate(Broadcast * 1000, 1001);
      return true;
    }
  }
  const int32 Common = FMath::GreatestCommonDivisor(Numerator, DecimalDenominator);
  OutRate = FFrameRate(Numerator / Common, DecimalDenominator / Common);
  return true;
}

bool ParseText(FString Text, FFrameRate &OutRate) {
  Text = Text.TrimStartAndEnd();
  if (Text.EndsWith(TEXT("fps"), ESearchCase::IgnoreCase)) {
    Text.LeftChopInline(3);
    Text = Text.TrimStartAndEnd();
  }
  FString NumeratorText;
  FString DenominatorText;
  if (Text.Split(TEXT("/"), &NumeratorText, &DenominatorText)) {
    if (DenominatorText.Contains(TEXT("/")))
      return false;
    int32 Numerator = 0;
    int32 Denominator = 0;
    if (!LexTryParseString(Numerator, *NumeratorText.TrimStartAndEnd()) ||
        !LexTryParseString(Denominator, *DenominatorText.TrimStartAndEnd()) ||
        Numerator <= 0 || Denominator <= 0 ||
        static_cast<double>(Numerator) / Denominator > MaxFrameRate) {
      return false;
    }
    OutRate = FFrameRate(Numerator, Denominator);
    return true;
  }
  double Decimal = 0.0;
  return LexTryParseString(Decimal, *Text) &&
         BuildDecimalRate(Decimal, OutRate);
}
}

bool TryParse(const TSharedPtr<FJsonObject> &Payload, const TCHAR *FieldName,
              FFrameRate &OutRate, FString &OutError) {
  if (!Payload.IsValid() || !Payload->HasField(FieldName)) {
    OutError = FString::Printf(TEXT("%s is required"), FieldName);
    return false;
  }
  double Numeric = 0.0;
  FString Text;
  const bool bValid =
      Payload->TryGetNumberField(FieldName, Numeric)
          ? BuildDecimalRate(Numeric, OutRate)
          : Payload->TryGetStringField(FieldName, Text) &&
                ParseText(Text, OutRate);
  if (!bValid) {
    OutError = FString::Printf(
        TEXT("%s must be a positive number or a rate such as 24fps or 24000/1001"),
        FieldName);
  }
  return bValid;
}

}
