// McpRemoteClientRulesTests.cpp — rules an app's registration and key are held to: a redirect URI has an authority a
// browser can open (a loopback callback on any numeric port included), and a signed assertion's alg and kid are matched
// exactly, case included (RFC 7515), checked against the RS256 and ES256 examples of RFC 7515 Appendix A; and a client_id
// anyone may send learns nothing of what the editor's fetch of it ran into.

#include "MCP/RemoteAccess/Net/McpRemoteCrypto.h"
#include "MCP/RemoteAccess/Net/McpRemoteHttp.h"
#include "MCP/RemoteAccess/OAuth/McpRemoteClients.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"

namespace McpRemoteClientRulesTest
{
// RFC 7515 A.2 (RS256) and A.3 (ES256): the keys and the signed examples, neither with a kid.
const TCHAR* const RsaN = TEXT("ofgWCuLjybRlzo0tZWJjNiuSfb4p4fAkd_wWJcyQoTbji9k0l8W26mPddxHmfHQp-Vaw-4qPCJrcS2mJPMEzP1Pt0Bm4d4QlL")
	TEXT("-yRT-SFd2lZS-pCgNMsD1W_YpRPEwOWvG6b32690r2jZ47soMZo9wGzjb_7OMg0LOL-bSf63kpaSHSXndS5z5rexMdbBYUsLA9e-KXBdQOS-UTo7WTBEMa2R2")
	TEXT("CapHg665xsmtdVMTBQY4uDZlxvb3qCo5ZwKh9kG4LT6_I5IhlJH7aGhyxXFvUK-DWNmoudF8NAco9_h9iaGNj8q2ethFkMLs91kzk2PAcDTW9gb54h4FRWyuXpoQ");
const TCHAR* const Payload = TEXT("eyJpc3MiOiJqb2UiLA0KICJleHAiOjEzMDA4MTkzODAsDQogImh0dHA6Ly9leGFtcGxlLmNvbS9pc19yb290Ijp0cnVlfQ");
const TCHAR* const RsaSignature = TEXT("cC4hiUPoj9Eetdgtv3hF80EGrhuB__dzERat0XF9g2VtQgr9PJbu3XOiZj5RZmh7AAuHIm4Bh-0Qc_lF5YKt_O8W2Fp5ju")
	TEXT("jGbds9uJdbF9CUAr7t1dnZcAcQjbKBYNX4BAynRFdiuB--f_nZLgrnbyTyWzO75vRK5h6xBArLIARNPvkSjtQBMHlb1L07Qe7K0GarZRmB_eSN9383LcOLn6_d")
	TEXT("O--xi12jzDwusC-eOkHWEsqtFZESc6BfI7noOPqvhJ1phCnvWh6IeYI2w9QOYEUipUTI8np6LbgGY9Fs98rqVt5AXLIhWkWywlVmtVrBp0igcN_IoypGlUPQGe77Rw");
const TCHAR* const EcKey = TEXT("{\"kty\":\"EC\",\"crv\":\"P-256\",\"x\":\"f83OJ3D2xF1Bg8vub9tLe1gHMzV76e8Tus9uPHvRVEU\",")
	TEXT("\"y\":\"x_FEzRu9m36HLN_tue659LNpXW6pCyStikYjKIWI5a0\"}");
const TCHAR* const EcSignature = TEXT("DtEhU3ljbEg8L38VWAfUAqOyKAM6-Xx-F4GawxaepmXFCgfTjDxw5djxLa8ISlSApmWQxfKTUJqPP3-Kg6NU1Q");
// base64url of {"alg":"RS256"}, {"alg":"ES256"}, and the same with the wrong case.
const TCHAR* const Rs256 = TEXT("eyJhbGciOiJSUzI1NiJ9");
const TCHAR* const Es256 = TEXT("eyJhbGciOiJFUzI1NiJ9");
const TCHAR* const LowerRs256 = TEXT("eyJhbGciOiJyczI1NiJ9");
const TCHAR* const MixedEs256 = TEXT("eyJhbGciOiJFczI1NiJ9");
// The A.2 payload signed with the A.2 private key under {"alg":"RS256","kid":"Key-1"}.
const TCHAR* const KidJws = TEXT("eyJhbGciOiJSUzI1NiIsImtpZCI6IktleS0xIn0.eyJpc3MiOiJqb2UiLA0KICJleHAiOjEzMDA4MTkzODAsDQogImh0dHA6Ly9leGFt")
	TEXT("cGxlLmNvbS9pc19yb290Ijp0cnVlfQ.cBd1tDyQXO5A_JXRHkhdOkzAOEGYG8cR1H58V21uoYQn6T4swtBcmJiUniTlzvdADAXOPt0F1UGqAnA99798L8pj-EMe")
	TEXT("EGGFV_0aSoqUmvQgmHqTFeWBdDjefmJIBuP-Q9jD7ceBWDMeNezfjm0jnBztM7Bf5xeNm0J0IrsUuub4KtpqpiH-frQcUJuuO2rVUFKcMN99KP0Rgp2X8E9a4wq")
	TEXT("diJ2cLn1SQGCqvUWDucq006CMoTowLwBBjO4MdKswEaDzssRaaoAaU0elD2_Qd7h47wX8OFVXEgg1OUUlOkUF9zWVZ-8b8kOmWErV4J_L49R-teG9x_j9zHtkPwhpSQ");

FString RsaKey(const TCHAR* Extra = TEXT(""))
{
	return FString::Printf(TEXT("{\"kty\":\"RSA\",\"n\":\"%s\",\"e\":\"AQAB\"%s}"), RsaN, Extra);
}

// Header.Payload.Signature over the A.2/A.3 payload.
FString Jws(const TCHAR* Header, const TCHAR* Signature)
{
	return FString::Printf(TEXT("%s.%s.%s"), Header, Payload, Signature);
}

// Whether Compact verifies with the key set {"keys":[Keys]}; OutError says why not.
bool Verifies(const FString& Compact, const FString& Keys, FString& OutError)
{
	const TSharedPtr<FJsonObject> Set = McpRemoteHttp::ParseJsonObject(FString::Printf(TEXT("{\"keys\":[%s]}"), *Keys));
	TSharedPtr<FJsonObject> Header, Claims;
	OutError.Reset();
	return Set.IsValid() && McpRemoteCrypto::VerifyJws(Compact, *Set, Header, Claims, OutError);
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpRemoteRedirectUriTest,
	"EngineWire.RemoteAccess.Clients.RedirectUris",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpRemoteRedirectUriTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const TCHAR* const Acceptable[] = {
		TEXT("https://app.example.test/callback"), TEXT("https://App.Example.Test:8443/callback?x=1"),
		TEXT("https://[2001:db8::1]/callback"), TEXT("http://localhost/callback"), TEXT("http://localhost:51234/callback"),
		TEXT("http://127.0.0.1:1/cb"), TEXT("http://127.0.0.1:65535/cb"), TEXT("http://[::1]:3000/cb") };
	for (const TCHAR* Uri : Acceptable)
	{
		TestTrue(*FString::Printf(TEXT("'%s' may be registered"), Uri), McpRemoteHttp::IsAcceptableRedirect(Uri));
	}
	const TCHAR* const Refused[] = {
		TEXT("http://localhost:abc/callback"), TEXT("http://localhost:/callback"), TEXT("http://localhost:0/callback"),
		TEXT("http://localhost:65536/callback"), TEXT("http://localhost:123456/callback"), TEXT("https://app.example.test:-1/cb"),
		TEXT("https://app.example.test:80:80/cb"), TEXT("https://user@app.example.test/cb"), TEXT("https://[::1/cb"),
		TEXT("http://[::1]x/cb"), TEXT("https://[gggg::1]/cb"), TEXT("https://[]/cb"), TEXT("https://-app.example.test/cb"),
		TEXT("https://app.example.test/cb#part"), TEXT("http://app.example.test/cb"), TEXT("https:///cb") };
	for (const TCHAR* Uri : Refused)
	{
		TestFalse(*FString::Printf(TEXT("'%s' is refused"), Uri), McpRemoteHttp::IsAcceptableRedirect(Uri));
	}

	// A loopback callback matches on any numeric port; anything else matches exactly, and only an address a browser can
	// open matches at all.
	TestTrue(TEXT("a loopback callback on a chosen port"), McpRemoteHttp::RedirectMatches(TEXT("http://localhost/callback"),
		TEXT("http://localhost:51234/callback")));
	TestTrue(TEXT("on another port than registered"), McpRemoteHttp::RedirectMatches(TEXT("http://127.0.0.1:3000/cb"),
		TEXT("http://127.0.0.1:4000/cb")));
	TestFalse(TEXT("not on a port that is not a number"), McpRemoteHttp::RedirectMatches(TEXT("http://localhost/callback"),
		TEXT("http://localhost:abc/callback")));
	TestFalse(TEXT("not one registered with a bad port, even exactly"), McpRemoteHttp::RedirectMatches(
		TEXT("http://localhost:abc/callback"), TEXT("http://localhost:abc/callback")));
	TestFalse(TEXT("not another loopback host"), McpRemoteHttp::RedirectMatches(TEXT("http://localhost/callback"),
		TEXT("http://127.0.0.1:51234/callback")));
	TestTrue(TEXT("https exactly"), McpRemoteHttp::RedirectMatches(TEXT("https://app.example.test/cb"), TEXT("https://app.example.test/cb")));
	TestFalse(TEXT("https on another port"), McpRemoteHttp::RedirectMatches(TEXT("https://app.example.test/cb"),
		TEXT("https://app.example.test:8443/cb")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpRemoteJoseIdentifiersTest,
	"EngineWire.RemoteAccess.Clients.JoseIdentifiers",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpRemoteJoseIdentifiersTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpRemoteClientRulesTest;
	FString Error;
#if WITH_SSL
	TestTrue(TEXT("RS256 with no kid verifies"), Verifies(Jws(Rs256, RsaSignature), RsaKey(), Error));
	TestTrue(TEXT("ES256 with no kid verifies"), Verifies(Jws(Es256, EcSignature), EcKey, Error));
	TestTrue(TEXT("a kid selects its key"), Verifies(KidJws, RsaKey(TEXT(",\"kid\":\"Key-1\"")), Error));
	TestTrue(TEXT("the exact kid among keys differing in case"), Verifies(KidJws,
		RsaKey(TEXT(",\"kid\":\"key-1\"")) + TEXT(",") + RsaKey(TEXT(",\"kid\":\"Key-1\"")), Error));
	TestTrue(TEXT("a key's exact alg and use fit"), Verifies(Jws(Rs256, RsaSignature), RsaKey(TEXT(",\"alg\":\"RS256\",\"use\":\"sig\"")),
		Error));
#endif
	TestFalse(TEXT("alg rs256 is refused"), Verifies(Jws(LowerRs256, RsaSignature), RsaKey(), Error));
	TestTrue(TEXT("as an algorithm not accepted"), Error.Contains(TEXT("not accepted")));
	TestFalse(TEXT("alg Es256 is refused"), Verifies(Jws(MixedEs256, EcSignature), EcKey, Error));
	TestTrue(TEXT("as an algorithm not accepted"), Error.Contains(TEXT("not accepted")));
	// Keys that differ from the assertion only in the case of kid, alg, use or kty are not candidates.
	const TPair<FString, FString> Unfit[] = {
		{ KidJws, RsaKey(TEXT(",\"kid\":\"key-1\"")) }, { KidJws, RsaKey(TEXT(",\"kid\":\"KEY-1\"")) },
		{ Jws(Rs256, RsaSignature), RsaKey(TEXT(",\"alg\":\"rs256\"")) }, { Jws(Rs256, RsaSignature), RsaKey(TEXT(",\"use\":\"SIG\"")) },
		{ KidJws, RsaKey(TEXT(",\"kid\":\"Key-1\"")).Replace(TEXT("\"RSA\""), TEXT("\"rsa\"")) },
		{ Jws(Es256, EcSignature), FString(EcKey).Replace(TEXT("\"EC\""), TEXT("\"ec\"")) } };
	for (const TPair<FString, FString>& Case : Unfit)
	{
		TestFalse(*FString::Printf(TEXT("%s does not verify"), *Case.Value.Left(48)), Verifies(Case.Key, Case.Value, Error));
		TestTrue(*FString::Printf(TEXT("%s is not a candidate"), *Case.Value.Left(48)), Error.Contains(TEXT("no key")));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpRemoteClientFetchRefusalTest,
	"EngineWire.RemoteAccess.Clients.FetchRefusals",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// What the editor's fetch of a client's document ran into is not told back: a caller could otherwise learn which names
// resolve, and to what kind of address, from where the editor stands. A URL that could split a log line or the request
// is not fetched at all, and text the log writes stays one line.
bool FMcpRemoteClientFetchRefusalTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FMcpRemoteClient Client;
	FString NamedError, AddressError, Error;
	bool bNamedTemporary = false, bAddressTemporary = false, bTemporary = true;
	// Both are refused before any connection is made (a loopback name and a loopback address): nothing leaves this machine.
	TestFalse(TEXT("a client_id on a loopback name is refused"),
		McpRemoteClients::Resolve(TEXT("https://localhost/mcp-test-client.json"), Client, NamedError, &bNamedTemporary));
	TestFalse(TEXT("so is one on a loopback address"),
		McpRemoteClients::Resolve(TEXT("https://127.0.0.1/mcp-test-client.json"), Client, AddressError, &bAddressTemporary));
	TestEqual(TEXT("both are answered alike"), NamedError, AddressError);
	TestFalse(FString::Printf(TEXT("without the fetch's own words (%s)"), *NamedError), NamedError.Contains(TEXT("localhost"))
		|| NamedError.Contains(TEXT("127.0.0.1")) || NamedError.Contains(TEXT("public")) || NamedError.Contains(TEXT("resolve")));
	TestTrue(TEXT("as the editor's own failure, which the app tries again after"), bNamedTemporary && bAddressTemporary);
	TestFalse(TEXT("a client_id with a line break is refused"),
		McpRemoteClients::Resolve(TEXT("https://[\r\nRemote access: a forged line/x.json"), Client, Error, &bTemporary));
	TestTrue(TEXT("as a URL the editor does not fetch, not as a fetch that failed"),
		Error.StartsWith(TEXT("a client_id URL must be")) && !bTemporary);
	TestEqual(TEXT("text the log writes stays one line"),
		McpRemoteClients::PrintableText(TEXT("evil\r\nRemote access: forged\u2028x"), 300), FString(TEXT("evil  Remote access: forged x")));
	TestEqual(TEXT("and is cut to its length"), McpRemoteClients::PrintableText(TEXT("abcdef"), 3), FString(TEXT("abc")));
	TestEqual(TEXT("a URL in the log keeps no query, fragment or user info"), McpRemoteClients::PrintableUrl(
		TEXT("https://app:pass@app.example.test:8443/keys/a@b?sig=secret#part")), FString(TEXT("https://app.example.test:8443/keys/a@b")));
	TestEqual(TEXT("and one with neither path nor query is whole"), McpRemoteClients::PrintableUrl(TEXT("https://app.example.test")),
		FString(TEXT("https://app.example.test")));
	// Nor do the fetch's own words, which name the host: a query with no path before it is no part of that. Refused before
	// any connection too, and at an address of its own each run, as a failed fetch is not tried again at once.
	AddExpectedError(TEXT("fetched from https://127.0.0.1: 127.0.0.1 resolves to a non-public address"),
		EAutomationExpectedErrorFlags::Contains, 1);
	Client = FMcpRemoteClient();
	Client.ClientId = TEXT("https://app.example.test/client.json");
	Client.AuthMethod = TEXT("private_key_jwt");
	Client.JwksUri = TEXT("https://127.0.0.1?sig=") + FGuid::NewGuid().ToString();
	TestFalse(TEXT("an app whose keys the editor does not fetch is refused"), McpRemoteClients::Authenticate(Client,
		{ { TEXT("client_id"), Client.ClientId },
			{ TEXT("client_assertion_type"), TEXT("urn:ietf:params:oauth:client-assertion-type:jwt-bearer") },
			{ TEXT("client_assertion"), TEXT("eyJhbGciOiJSUzI1NiJ9.e30.c2ln") } }, FString(), Error, &bTemporary));
	TestTrue(FString::Printf(TEXT("and told nothing of the address (%s)"), *Error), bTemporary
		&& !Error.Contains(TEXT("127.0.0.1")) && !Error.Contains(TEXT("sig=")));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
