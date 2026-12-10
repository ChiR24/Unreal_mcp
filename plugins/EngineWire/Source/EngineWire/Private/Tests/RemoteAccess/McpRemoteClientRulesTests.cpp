// McpRemoteClientRulesTests.cpp — rules an app's key is held to: a signed assertion's alg and kid are matched exactly,
// case included (RFC 7515), checked against the RS256 and ES256 examples of RFC 7515 Appendix A.

#include "MCP/RemoteAccess/Net/McpRemoteCrypto.h"
#include "MCP/RemoteAccess/Net/McpRemoteHttp.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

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

#endif // WITH_DEV_AUTOMATION_TESTS
