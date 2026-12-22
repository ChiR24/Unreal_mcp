// Copyright (c) 2025 EngineWire Contributors

#include "Foundation/Datalog/Regex/McpDatalogRegex.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpDatalogRegexTest, "EngineWire.Foundation.DatalogRegex",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace McpDatalogRegexTest
{
struct FCase
{
	const TCHAR* Pattern;
	const TCHAR* Text;
	bool bMatches;
};

// Whole-string matches, as Soufflé's match holds them.
const FCase Cases[] = {
	{TEXT("[A-Z][a-z]+"), TEXT("Hello"), true},
	{TEXT("[A-Z][a-z]+"), TEXT("hello"), false},
	{TEXT("[A-Z][a-z]+"), TEXT("Hello world"), false},
	{TEXT("a.c"), TEXT("abc"), true},
	{TEXT("a.c"), TEXT("a\nc"), false},
	{TEXT("\\d{3}-\\d{4}"), TEXT("555-1234"), true},
	{TEXT("\\d{3}-\\d{4}"), TEXT("555-123"), false},
	{TEXT("(?:ab)*"), TEXT("ababab"), true},
	{TEXT("(?:ab)*"), TEXT("aba"), false},
	{TEXT("colou?r"), TEXT("color"), true},
	{TEXT("x{2,3}"), TEXT("xxx"), true},
	{TEXT("x{2,3}"), TEXT("xxxx"), false},
	{TEXT("x{2,}"), TEXT("xxxxx"), true},
	{TEXT("x{2}"), TEXT("x"), false},
	{TEXT("[^0-9]+"), TEXT("abc"), true},
	{TEXT("[^0-9]+"), TEXT("a1"), false},
	{TEXT("[a\\-z]"), TEXT("-"), true},
	{TEXT("[\\w.]+@[\\w.]+"), TEXT("a.b@c.d"), true},
	{TEXT("\\."), TEXT("."), true},
	{TEXT("\\."), TEXT("a"), false},
	{TEXT("^abc$"), TEXT("abc"), true},
	{TEXT("cat|dog|bird"), TEXT("dog"), true},
	{TEXT("cat|dog|bird"), TEXT("cow"), false},
	{TEXT("\\bcat\\b"), TEXT("cat"), true},
	{TEXT("a*?"), TEXT("aaa"), true},
	{TEXT("\\x41\\u0042"), TEXT("AB"), true},
	{TEXT("\\s\\S\\W"), TEXT(" a-"), true},
	{TEXT(""), TEXT(""), true},
	{TEXT(""), TEXT("a"), false},
	{TEXT("(a|)*b"), TEXT("aab"), true},
	{TEXT("(a*)*"), TEXT("aaaa"), true},
	{TEXT("((((){1000}){1000}){1000}){1000}x"), TEXT("x"), true},
	{TEXT("(a{0}){1000}b"), TEXT("b"), true},
	{TEXT("(a{0})+b"), TEXT("ab"), false},
	{TEXT("Light.*"), TEXT("LightComponent"), true},
	{TEXT(".*Light"), TEXT("PointLight"), true},
};

// Patterns refused, with a word of why.
const TPair<const TCHAR*, const TCHAR*> Refused[] = {
	{TEXT("(a)\\1"), TEXT("backreference")},
	{TEXT("(?=a)a"), TEXT("lookaround")},
	{TEXT("(?i)abc"), TEXT("flags")},
	{TEXT("\\p{L}"), TEXT("not taken")},
	{TEXT("a{1001}"), TEXT("count")},
	{TEXT("a{3,2}"), TEXT("count")},
	{TEXT("a++"), TEXT("possessive")},
	{TEXT("*a"), TEXT("repeats nothing")},
	{TEXT("(ab"), TEXT("not closed")},
	{TEXT("ab)"), TEXT("has no (")},
	{TEXT("[ab"), TEXT("not closed")},
	{TEXT("[z-a]"), TEXT("backwards")},
	{TEXT("(a{1000}){20}"), TEXT("states")},
	{TEXT("a\\"), TEXT("lone backslash")},
};
} // namespace McpDatalogRegexTest

bool FMcpDatalogRegexTest::RunTest(const FString&)
{
	using namespace McpDatalog::Regex;
	using namespace McpDatalogRegexTest;
	for (const FCase& Case : Cases)
	{
		FString Why;
		const TSharedPtr<const FRegex> Regex = Compile(Case.Pattern, Why);
		int64 Work = 1000000;
		TestTrue(FString::Printf(TEXT("%s compiles (%s)"), Case.Pattern, *Why), Regex.IsValid());
		TestTrue(FString::Printf(TEXT("%s on \"%s\" %s"), Case.Pattern, Case.Text, Case.bMatches ? TEXT("matches") : TEXT("does not match")),
			(Regex.IsValid() && Matches(*Regex, Case.Text, Work)) == Case.bMatches);
	}
	for (const TPair<const TCHAR*, const TCHAR*>& Case : Refused)
	{
		FString Why;
		TestFalse(FString::Printf(TEXT("%s is refused"), Case.Key), Compile(Case.Key, Why).IsValid());
		TestTrue(FString::Printf(TEXT("%s: saying %s (%s)"), Case.Key, Case.Value, *Why), Why.Contains(Case.Value));
	}

	// (a+)+b on a long run of a's: one pass over the text, its work a few states per character, never 2^n.
	FString Why;
	const TSharedPtr<const FRegex> Nested = Compile(TEXT("(a+)+b"), Why);
	const FString Run = FString::ChrN(100000, TEXT('a')) + TEXT("c");
	int64 Work = 100000000;
	const double Began = FPlatformTime::Seconds();
	TestFalse(TEXT("(a+)+b does not match a run of a's ending in c"), Nested.IsValid() && Matches(*Nested, Run, Work));
	TestTrue(FString::Printf(TEXT("in a pass whose work is linear (%lld left)"), static_cast<int64>(Work)), Work > 100000000 - 2000000);
	TestTrue(TEXT("at once"), FPlatformTime::Seconds() - Began < 2.0);
	TestTrue(TEXT("while it matches the run ending in b"), Nested.IsValid() && Matches(*Nested, FString::ChrN(1000, TEXT('a')) + TEXT("b"), Work));
	int64 Little = 50;
	TestFalse(TEXT("with too little work left it answers false"), Nested.IsValid() && Matches(*Nested, Run, Little));
	TestTrue(TEXT("its work spent below 0"), Little < 0);

	// A class of many ranges spends by its length, not one for each character it is held against.
	const TSharedPtr<const FRegex> Wide = Compile(TEXT("[") + FString::ChrN(16000, TEXT('b')) + TEXT("a]*"), Why);
	int64 Wider = 1000000;
	TestTrue(TEXT("a class of 16,001 characters takes the last of them"), Wide.IsValid() && Matches(*Wide, FString::ChrN(100, TEXT('a')), Wider));
	TestTrue(FString::Printf(TEXT("its ranges spent at each character (%lld left)"), static_cast<int64>(Wider)), Wider < 1000000 - 100000);
	Wider = 5000;
	TestFalse(TEXT("and it stops when the work runs out"), Wide.IsValid() && Matches(*Wide, FString::ChrN(100, TEXT('a')), Wider));
	TestTrue(TEXT("below 0"), Wider < 0);
	FString Cut = TEXT("ab?(");
	Cut[2] = TCHAR(0);
	TestFalse(TEXT("a pattern is read past a null character, not cut there"), Compile(Cut, Why).IsValid());

	// A plain search, linear in both texts.
	int64 Search = 1000000;
	TestTrue(TEXT("abd is in abcabd"), Contains(TEXT("abcabd"), TEXT("abd"), Search));
	TestTrue(TEXT("aabaaa is in aabaabaaa (a partial match resumed)"), Contains(TEXT("aabaabaaa"), TEXT("aabaaa"), Search));
	TestTrue(TEXT("the empty text is in any"), Contains(TEXT("abc"), TEXT(""), Search));
	TestFalse(TEXT("a longer part is in no shorter text"), Contains(TEXT("ab"), TEXT("abc"), Search));
	TestFalse(TEXT("case for case"), Contains(TEXT("Light"), TEXT("light"), Search));
	const FString Long = FString::ChrN(200000, TEXT('a'));
	TestFalse(TEXT("a run of a's then b is not in a run of a's"), Contains(Long, FString::ChrN(100000, TEXT('a')) + TEXT("b"), Search));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
