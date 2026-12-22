#include "Foundation/BridgeHelpers/Security/McpSecretMask.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"

// An Authorization header's whole credential is masked whatever its scheme, not only a Bearer token's.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMcpSecretMaskHeaderTest,
    "EngineWire.Foundation.SecretMask.AuthorizationHeader",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpSecretMaskHeaderTest::RunTest(const FString &Parameters) {
  (void)Parameters;
  TestEqual(TEXT("Basic"), McpMaskSecrets(TEXT("Authorization: Basic c2VjcmV0\nnext")),
            FString(TEXT("Authorization: Basic [REDACTED]\nnext")));
  TestEqual(TEXT("Bearer"), McpMaskSecrets(TEXT("Authorization: Bearer abc.def")),
            FString(TEXT("Authorization: Bearer [REDACTED]")));
  TestEqual(TEXT("a credential with blanks, to the end of the line"),
            McpMaskSecrets(TEXT("authorization: Negotiate YII abc\r\nHost: x")),
            FString(TEXT("authorization: Negotiate [REDACTED]\r\nHost: x")));
  TestEqual(TEXT("a first word that is no scheme is masked with the rest"),
            McpMaskSecrets(TEXT("authorization: abc123 accepted")), FString(TEXT("authorization: [REDACTED]")));
  TestEqual(TEXT("JSON keeps its closing quote"), McpMaskSecrets(TEXT("{\"Authorization\": \"Basic dXNlcg==\"}")),
            FString(TEXT("{\"Authorization\": \"Basic [REDACTED]\"}")));
  TestEqual(TEXT("other names still stop at a blank"), McpMaskSecrets(TEXT("password: hunter2 is weak")),
            FString(TEXT("password: [REDACTED] is weak")));
  TestEqual(TEXT("Digest's quoted values are all masked"),
            McpMaskSecrets(TEXT("Authorization: Digest username=\"ops\", realm=\"builds\", response=\"6629fae4\"\nHost: x")),
            FString(TEXT("Authorization: Digest [REDACTED]\nHost: x")));
  TestEqual(TEXT("Digest with blanks around each ="),
            McpMaskSecrets(TEXT("Authorization: Digest username = \"qa\", response = \"6629fae4\"\nHost: x")),
            FString(TEXT("Authorization: Digest [REDACTED]\nHost: x")));
  TestEqual(TEXT("base64 padding before the closing quote"), McpMaskSecrets(TEXT("{\"Authorization\": \"Basic dXNlcg=\"}")),
            FString(TEXT("{\"Authorization\": \"Basic [REDACTED]\"}")));
  // A file of JSON holding a script or JSON as a string: the quotes and line ends in it are escaped.
  TestEqual(TEXT("a header in a string inside JSON keeps the escaped quote and line end"),
            McpMaskSecrets(TEXT("{\"script\": \"(let board \\\"Authorization: Basic YWJjZA=\\\")\\n(spawn)\"}")),
            FString(TEXT("{\"script\": \"(let board \\\"Authorization: Basic [REDACTED]\\\")\\n(spawn)\"}")));
  TestEqual(TEXT("Digest in a script saved as JSON: its values are escaped twice"),
            McpMaskSecrets(TEXT("{\"script\": \"(let qa \\\"Authorization: Digest username=\\\\\\\"qa\\\\\\\", response=\\\\\\\"6629\\\\\\\"\\\")\\n(x)\"}")),
            FString(TEXT("{\"script\": \"(let qa \\\"Authorization: Digest [REDACTED]\\\")\\n(x)\"}")));
  TestEqual(TEXT("a quoted string earlier on the line is closed: the header is in none"),
            McpMaskSecrets(TEXT("\"GET /x\" Authorization: Digest username=\"qa\", response=\"abc\"\nnext")),
            FString(TEXT("\"GET /x\" Authorization: Digest [REDACTED]\nnext")));
  TestEqual(TEXT("single quotes"), McpMaskSecrets(TEXT("headers = {'Authorization': 'Basic abc', 'X': 1}")),
            FString(TEXT("headers = {'Authorization': 'Basic [REDACTED]', 'X': 1}")));
  TestEqual(TEXT("a name in escaped JSON is found and its value masked"),
            McpMaskSecrets(TEXT("{\"note\": \"{\\\"api_key\\\": \\\"k-123\\\"}\"}")),
            FString(TEXT("{\"note\": \"{\\\"api_key\\\": \\\"[REDACTED]\\\"}\"}")));
  return true;
}

// Masked text masked again is unchanged: the reply's own pass over a page must not grow it past the length its offsets
// count.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMcpSecretMaskStableTest,
    "EngineWire.Foundation.SecretMask.MaskedTextStaysAsItIs",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpSecretMaskStableTest::RunTest(const FString &Parameters) {
  (void)Parameters;
  const FString Samples[] = {TEXT("token=abc! api_key: 'k1' Authorization: Basic c2VjcmV0"),
                             TEXT("{\"password\":\"p\",\"secret\":\"s\"} Bearer xyz"),
                             TEXT("Authorization: Digest username=\"ops\", response=\"66\" \"tail\"\r\nx"),
                             TEXT("{\"note\": \"{\\\"token\\\": \\\"t\\\"}\"}")};
  for (const FString &Sample : Samples) {
    const FString Once = McpMaskSecrets(Sample);
    TestNotEqual(TEXT("the sample holds credentials"), Once, Sample);
    TestEqual(TEXT("masked twice is masked once"), McpMaskSecrets(Once), Once);
  }
  return true;
}

// A credential that is the start of the mask ("[RED") is no mask: only the whole "[REDACTED]" is left as it is.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMcpSecretMaskMarkerStartTest,
    "EngineWire.Foundation.SecretMask.StartOfTheMaskIsMasked",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpSecretMaskMarkerStartTest::RunTest(const FString &Parameters) {
  (void)Parameters;
  TestEqual(TEXT("password=[RED"), McpMaskSecrets(TEXT("password=[RED next")), FString(TEXT("password=[REDACTED] next")));
  TestEqual(TEXT("token=[R at the end"), McpMaskSecrets(TEXT("token=[R")), FString(TEXT("token=[REDACTED]")));
  TestEqual(TEXT("in JSON"), McpMaskSecrets(TEXT("{\"secret\": \"[REDACTE\"}")), FString(TEXT("{\"secret\": \"[REDACTED]\"}")));
  TestEqual(TEXT("an Authorization credential"), McpMaskSecrets(TEXT("Authorization: Basic [REDAC\nnext")),
            FString(TEXT("Authorization: Basic [REDACTED]\nnext")));
  TestEqual(TEXT("the whole mask stays"), McpMaskSecrets(TEXT("token=[REDACTED] next")), FString(TEXT("token=[REDACTED] next")));
  return true;
}

// A backslash is read as an escape only inside a double-quoted string (JSON, a .t3d's names): in plain text, as in an
// .ini file or a log line, it is part of the credential, so `\n` or `\t` in a password does not end its mask.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMcpSecretMaskBackslashTest,
    "EngineWire.Foundation.SecretMask.BackslashInPlainText",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpSecretMaskBackslashTest::RunTest(const FString &Parameters) {
  (void)Parameters;
  TestEqual(TEXT("an .ini password with a backslash and t"), McpMaskSecrets(TEXT("[Vault]\nPassword=k9\\tR4x\nHost=x")),
            FString(TEXT("[Vault]\nPassword=[REDACTED]\nHost=x")));
  TestEqual(TEXT("a log line's token with a backslash and n"), McpMaskSecrets(TEXT("login token=ab\\ncd ok")),
            FString(TEXT("login token=[REDACTED] ok")));
  TestEqual(TEXT("an Authorization credential in plain text"), McpMaskSecrets(TEXT("Authorization: Basic ab\\ncd\nnext")),
            FString(TEXT("Authorization: Basic [REDACTED]\nnext")));
  TestEqual(TEXT("in a JSON string an escaped line end still ends the value"),
            McpMaskSecrets(TEXT("{\"script\": \"(x token=abc\\n(y))\"}")), FString(TEXT("{\"script\": \"(x token=[REDACTED]\\n(y))\"}")));
  TestEqual(TEXT("a .t3d name keeps its escaped backslash in the mask"),
            McpMaskSecrets(TEXT("Tags(0)=\"vault password=k9\\\\tR4\"")), FString(TEXT("Tags(0)=\"vault password=[REDACTED]\"")));
  return true;
}

// A value that opens with a quote runs to its closing quote: blanks and escaped quotes are part of it. A quote in an
// Authorization header is read with its backslashes (a quoted-pair), and the string a header sits in is the one still
// open there, so a quoted word earlier in that string does not hide it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMcpSecretMaskQuotedTest,
    "EngineWire.Foundation.SecretMask.QuotedValues",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpSecretMaskQuotedTest::RunTest(const FString &Parameters) {
  (void)Parameters;
  TestEqual(TEXT("a quoted .ini value with blanks"), McpMaskSecrets(TEXT("ApiPassword=\"Mx7 rT9 pQ2w\"\nServer=x")),
            FString(TEXT("ApiPassword=\"[REDACTED]\"\nServer=x")));
  TestEqual(TEXT("a JSON value with an escaped quote"), McpMaskSecrets(TEXT("{\"password\": \"Hv4\\\"Lq8z\", \"n\": 3}")),
            FString(TEXT("{\"password\": \"[REDACTED]\", \"n\": 3}")));
  TestEqual(TEXT("a JSON value ending in an escaped backslash"), McpMaskSecrets(TEXT("{\"password\": \"ab\\\\\", \"n\": 3}")),
            FString(TEXT("{\"password\": \"[REDACTED]\", \"n\": 3}")));
  TestEqual(TEXT("a single-quoted value with a blank"), McpMaskSecrets(TEXT("{'password': 'p q', 'n': 1}")),
            FString(TEXT("{'password': '[REDACTED]', 'n': 1}")));
  TestEqual(TEXT("a quoted value in escaped JSON ends at the inner line end"),
            McpMaskSecrets(TEXT("{\"s\": \"(x \\\"token=abc\\n(y \\\"z\\\")\"}")),
            FString(TEXT("{\"s\": \"(x \\\"token=[REDACTED]\\n(y \\\"z\\\")\"}")));
  TestEqual(TEXT("a comparison"), McpMaskSecrets(TEXT("Door.ApiKey == k-123 failed")),
            FString(TEXT("Door.ApiKey == [REDACTED] failed")));
  TestEqual(TEXT("an arrow pair"), McpMaskSecrets(TEXT("'password' => 'p q', 'n' => 1")),
            FString(TEXT("'password' => '[REDACTED]', 'n' => 1")));
  TestEqual(TEXT("an assignment of two characters"), McpMaskSecrets(TEXT("token := abc ok")),
            FString(TEXT("token := [REDACTED] ok")));
  TestEqual(TEXT("an unquoted value still stops at a blank"), McpMaskSecrets(TEXT("password: hunter2 is weak")),
            FString(TEXT("password: [REDACTED] is weak")));
  TestEqual(TEXT("a Digest username with an escaped quote"),
            McpMaskSecrets(TEXT("Authorization: Digest username=\"a\\\"b\", response=\"6629\"\nHost: x")),
            FString(TEXT("Authorization: Digest [REDACTED]\nHost: x")));
  TestEqual(TEXT("a log line whose quotes were escaped"),
            McpMaskSecrets(TEXT("sent Authorization: Digest username=\\\"qa\\\", response=\\\"6629\\\"\nnext")),
            FString(TEXT("sent Authorization: Digest [REDACTED]\nnext")));
  TestEqual(TEXT("the outer string after an inner one closes"),
            McpMaskSecrets(TEXT("{\"note\":\"Don't share \\\"x\\\". Authorization: Digest username=\\\"qa\\\", response=\\\"66\\\"\"}")),
            FString(TEXT("{\"note\":\"Don't share \\\"x\\\". Authorization: Digest [REDACTED]\"}")));
  return true;
}

// The read hands a masked file back a page at a time, and the reply masks each page once more: pages cut at every
// size must stay as they are under that pass and join into the whole masked text.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMcpSecretMaskPagesTest,
    "EngineWire.Foundation.SecretMask.PagesJoinAndStayMasked",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpSecretMaskPagesTest::RunTest(const FString &Parameters) {
  (void)Parameters;
  const FString Masked = McpMaskSecrets(TEXT(
      "recipe password=[RED and token=[R then secret: [REDACTE\nAuthorization: Basic [REDAC\nApiPassword=\"Mx7 rT9\"\n"
      "{\"script\": \"(let a \\\"Authorization: Basic dXBs\\\")\\n(x token=abc password: hunter2)\", \"password\": \"a\\\"b\"}\n"
      "Authorization: Digest username = \"q\\\"a\", response = \"6629\"\nBearer xyz token=ab\\ncd ok\n"));
  int32 Changed = 0, Joined = 0, Stuck = 0;
  for (int32 MaxChars = 1; MaxChars <= 40; ++MaxChars) {
    FString Pages;
    for (int32 Offset = 0; Offset < Masked.Len();) {
      const int32 Count = McpMaskedPageLength(Masked, Offset, MaxChars);
      const FString Page = Masked.Mid(Offset, Count);
      Changed += McpMaskSecrets(Page) != Page ? 1 : 0;
      if (Count <= 0) {
        ++Stuck;
        break;
      }
      Pages += Page;
      Offset += Count;
    }
    Joined += Pages == Masked ? 1 : 0;
  }
  TestEqual(TEXT("no page is changed by the reply's pass"), Changed, 0);
  TestEqual(TEXT("every page size joins into the whole"), Joined, 40);
  TestEqual(TEXT("every page holds at least one character"), Stuck, 0);
  TestFalse(TEXT("no credential is left"), Masked.Contains(TEXT("hunter2")) || Masked.Contains(TEXT("6629")) || Masked.Contains(TEXT("rT9")));
  return true;
}

// A file of many short values is masked in one pass per name: it used to copy the whole text for every value, so a
// megabyte of `token=ab` held the editor for minutes however small the page asked for.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMcpSecretMaskManyValuesTest,
    "EngineWire.Foundation.SecretMask.ManyValuesInOnePass",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpSecretMaskManyValuesTest::RunTest(const FString &Parameters) {
  (void)Parameters;
  constexpr int32 Values = 116508; // 1 MiB of "token=ab "
  FString Text;
  Text.Reserve(Values * 9);
  for (int32 Index = 0; Index < Values; ++Index) {
    Text += TEXT("token=ab ");
  }
  const double Start = FPlatformTime::Seconds();
  const FString Masked = McpMaskSecrets(Text);
  const double Seconds = FPlatformTime::Seconds() - Start;
  TestEqual(TEXT("every value masked"), Masked.Len(), Values * 17);
  TestTrue(TEXT("no value left"), !Masked.Contains(TEXT("=ab")));
  TestTrue(FString::Printf(TEXT("masked in %.3f s, under 2 s"), Seconds), Seconds < 2.0);
  return true;
}
#endif
