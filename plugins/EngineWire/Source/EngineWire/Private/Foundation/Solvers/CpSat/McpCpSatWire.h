// Copyright (c) 2025 EngineWire Contributors
// Protobuf wire format, the little of it CP-SAT's messages need: varints (an int64 as its two's complement, ten bytes
// when negative, as protobuf writes int64), doubles, length-delimited fields, packed repeated varints, and a reader
// that walks a message field by field and skips what it does not know.
#pragma once

#include "CoreMinimal.h"

namespace McpCpSatWire {
struct FWriter {
  TArray<uint8> Bytes;
  void Varint(uint64 V) {
    while (V >= 0x80) {
      Bytes.Add(static_cast<uint8>(V | 0x80));
      V >>= 7;
    }
    Bytes.Add(static_cast<uint8>(V));
  }
  void Tag(uint32 Field, uint32 Wire) { Varint((static_cast<uint64>(Field) << 3) | Wire); }
  void Int(uint32 Field, int64 V) {
    if (V != 0) {
      Tag(Field, 0);
      Varint(static_cast<uint64>(V));
    }
  }
  void Double(uint32 Field, double V) {
    Tag(Field, 1);
    uint64 Bits;
    FMemory::Memcpy(&Bits, &V, 8);
    for (int32 I = 0; I < 8; ++I) {
      Bytes.Add(static_cast<uint8>(Bits >> (8 * I)));
    }
  }
  void Message(uint32 Field, const TArray<uint8> &Body) {
    Tag(Field, 2);
    Varint(Body.Num());
    Bytes.Append(Body);
  }
  void String(uint32 Field, const FString &S) {
    if (!S.IsEmpty()) {
      const FTCHARToUTF8 Utf8(*S);
      Message(Field, TArray<uint8>(reinterpret_cast<const uint8 *>(Utf8.Get()), Utf8.Length()));
    }
  }
  template <typename T> void Packed(uint32 Field, const TArray<T> &Values) {
    if (Values.Num() == 0) {
      return;
    }
    FWriter Body;
    for (const T V : Values) {
      Body.Varint(static_cast<uint64>(static_cast<int64>(V)));
    }
    Message(Field, Body.Bytes);
  }
};

struct FReader {
  const uint8 *At;
  const uint8 *End;
  bool bBad = false;
  FReader(const uint8 *Data, int32 Num) : At(Data), End(Data + Num) {}
  bool Done() const { return bBad || At >= End; }
  uint64 Varint() {
    uint64 V = 0;
    for (int32 Shift = 0; Shift < 64; Shift += 7) {
      if (At >= End) {
        bBad = true;
        return 0;
      }
      const uint8 B = *At++;
      V |= static_cast<uint64>(B & 0x7F) << Shift;
      if (!(B & 0x80)) {
        return V;
      }
    }
    bBad = true;
    return V;
  }
  double Double() {
    if (End - At < 8) {
      bBad = true;
      return 0;
    }
    uint64 Bits = 0;
    for (int32 I = 0; I < 8; ++I) {
      Bits |= static_cast<uint64>(At[I]) << (8 * I);
    }
    At += 8;
    double V;
    FMemory::Memcpy(&V, &Bits, 8);
    return V;
  }
  // A length-delimited field's bytes.
  FReader Sub() {
    const uint64 N = Varint();
    if (bBad || N > static_cast<uint64>(End - At)) {
      bBad = true;
      return FReader(At, 0);
    }
    FReader Out(At, static_cast<int32>(N));
    At += N;
    return Out;
  }
  void Skip(uint32 Wire) {
    switch (Wire) {
    case 0: Varint(); break;
    case 1: Fixed(8); break;
    case 2: Sub(); break;
    case 5: Fixed(4); break;
    default: bBad = true;
    }
  }
  // A fixed-width field's bytes, checked against the end before the reader moves past them.
  void Fixed(int64 N) {
    if (End - At < N) {
      bBad = true;
      return;
    }
    At += N;
  }
};
} // namespace McpCpSatWire
