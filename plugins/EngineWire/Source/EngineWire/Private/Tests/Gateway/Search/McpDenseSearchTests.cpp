// McpDenseSearchTests.cpp — the dense half of search (Search/Dense): the WordPiece tokenizer gives the ids Hugging
// Face's BertTokenizer gives, the C++ forward pass gives the vector the Python reference of the same int8 model gives,
// and every record of the catalog is encoded and ranks under the hybrid weights.

#include "MCP/Gateway/McpNativeGatewayCapabilityStore.h"
#include "MCP/Gateway/McpNativeGatewaySearch.h"
#include "MCP/Gateway/Search/Dense/McpDenseSearch.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

namespace
{
struct FTokenCase
{
	const TCHAR* Text;
	TArray<int32> Ids;
};

// Reference ids from Hugging Face BertTokenizer (bge-small-en-v1.5) for these texts.
const FTokenCase TokenCases[] = {
	{TEXT("Represent this sentence for searching relevant passages: make the lights brighter in the level"), {101, 5050, 2023, 6251, 2005, 6575, 7882, 13768, 1024, 2191, 1996, 4597, 16176, 1999, 1996, 2504, 102}},
	{TEXT("spawn actor. spawn blueprint; spawn batch. place actor; add actor to level. Place actors in the level."), {101, 25645, 3364, 1012, 25645, 2630, 16550, 1025, 25645, 14108, 1012, 2173, 3364, 1025, 5587, 3364, 2000, 2504, 1012, 2173, 5889, 1999, 1996, 2504, 1012, 102}},
	{TEXT("H\u00e9llo, WORLD! It's a test-case: 3.5m \u00d7 2 (\u00fcber) \u2014 done."), {101, 7592, 1010, 2088, 999, 2009, 1005, 1055, 1037, 3231, 1011, 2553, 1024, 1017, 1012, 1019, 2213, 1095, 1016, 1006, 19169, 1007, 1517, 2589, 1012, 102}},
	{TEXT("configure_anim_graph_node"), {101, 9530, 8873, 27390, 2063, 1035, 2019, 5714, 1035, 10629, 1035, 13045, 102}},
};
// The int8 model's normalised [CLS] vector of query text, from the Python reference forward pass.
const float QueryReference[] = {0.02038f, 0.01396f, 0.02390f, 0.04966f, 0.02005f, -0.01838f, -0.04208f, 0.01505f, 0.00140f, -0.01234f, 0.02734f, 0.03802f, -0.00364f, 0.01920f, 0.02800f, -0.03544f, 0.00704f, 0.02303f, -0.10828f, -0.00379f, -0.01260f, -0.03345f, 0.01061f, 0.01528f, 0.06493f, -0.05902f, -0.02723f, -0.00090f, 0.01437f, -0.08041f, -0.01949f, 0.01261f, 0.08236f, 0.00024f, -0.08002f, -0.00702f, -0.02138f, -0.09287f, -0.01486f, -0.06425f, 0.11466f, -0.12198f, 0.02111f, -0.01731f, -0.07205f, 0.01323f, -0.01483f, 0.01153f, -0.04495f, -0.06938f, 0.02694f, -0.09242f, -0.06395f, -0.02020f, -0.02839f, -0.00735f, -0.00753f, 0.07734f, 0.10174f, -0.05217f, -0.00984f, 0.07669f, -0.03874f, -0.03244f, -0.01901f, -0.05123f, -0.04716f, -0.01247f, 0.02380f, 0.00203f, 0.02755f, -0.06552f, 0.07774f, -0.07666f, -0.04068f, -0.00675f, -0.05091f, -0.05557f, 0.06518f, -0.02929f, 0.03872f, -0.04475f, -0.02386f, 0.00630f, 0.07272f, -0.00293f, -0.03992f, -0.00709f, -0.03468f, 0.03658f, -0.01999f, -0.09213f, -0.10301f, -0.04698f, 0.02456f, -0.02717f, -0.01873f, -0.00374f, 0.02640f, 0.09171f, 0.03459f, -0.04497f, 0.05123f, -0.03843f, 0.02085f, -0.01317f, 0.05959f, 0.04421f, -0.05565f, 0.05229f, 0.01405f, -0.04708f, -0.04633f, 0.11911f, -0.03978f, -0.00010f, 0.00700f, -0.01428f, -0.10518f, -0.01732f, 0.06175f, 0.01114f, -0.01832f, -0.02965f, 0.03591f, 0.05881f, -0.00496f, -0.02814f, 0.01310f, 0.07203f, -0.09256f, -0.01742f, 0.06592f, 0.01285f, -0.06010f, 0.02362f, -0.01014f, -0.06529f, 0.01402f, 0.00931f, 0.06923f, 0.03123f, 0.04200f, 0.03354f, 0.04839f, -0.03440f, -0.05411f, 0.02930f, -0.02933f, -0.00042f, -0.03035f, -0.00475f, 0.02701f, 0.00559f, 0.03150f, 0.01374f, -0.04632f, 0.01136f, 0.07314f, 0.03448f, 0.02456f, 0.12062f, 0.02367f, -0.04487f, 0.02065f, 0.10852f, -0.01670f, -0.04217f, -0.06809f, -0.01683f, -0.01929f, 0.11303f, 0.01344f, -0.01484f, 0.05846f, -0.00997f, 0.01237f, 0.02450f, 0.00950f, -0.01230f, 0.06181f, 0.01401f, 0.03815f, -0.02315f, 0.06424f, 0.01420f, 0.03559f, 0.12136f, -0.03711f, 0.03514f, -0.05713f, 0.02645f, -0.07149f, 0.01535f, 0.04148f, 0.02720f, -0.02502f, 0.02048f, 0.02016f, 0.00635f, 0.02292f, -0.01570f, -0.04252f, -0.03231f, 0.05633f, 0.01157f, 0.03828f, -0.03032f, 0.04191f, -0.03172f, -0.05948f, -0.05610f, 0.15046f, 0.00168f, -0.10411f, 0.06193f, -0.01563f, 0.01923f, -0.02248f, -0.04163f, 0.09973f, -0.01508f, -0.10992f, -0.10218f, 0.05955f, 0.01674f, -0.12827f, 0.01505f, 0.00589f, -0.03181f, -0.01411f, -0.02381f, 0.06626f, 0.00168f, -0.00091f, 0.12081f, -0.07921f, 0.06185f, 0.00046f, -0.06128f, -0.03655f, 0.08894f, -0.05613f, -0.04331f, 0.09162f, 0.09623f, 0.00025f, -0.01801f, -0.01143f, 0.00690f, -0.04685f, -0.03819f, 0.04073f, 0.01060f, -0.05103f, 0.01396f, 0.03771f, 0.01003f, 0.00831f, 0.01580f, 0.06594f, -0.00671f, -0.02199f, 0.08207f, 0.06652f, -0.05274f, -0.00239f, -0.00963f, -0.05564f, 0.04991f, 0.06992f, 0.00306f, -0.09665f, -0.04529f, 0.01961f, -0.00364f, 0.00394f, -0.00448f, -0.05003f, -0.03920f, 0.06190f, 0.04634f, 0.02607f, 0.02339f, -0.03228f, 0.01315f, -0.04269f, 0.03416f, 0.08729f, -0.03873f, -0.09727f, 0.05615f, 0.08438f, -0.06161f, -0.05169f, -0.12846f, 0.00821f, 0.02432f, 0.00912f, -0.03205f, 0.04845f, 0.03840f, 0.08019f, -0.02094f, 0.02211f, -0.00320f, 0.04817f, 0.01077f, -0.08570f, -0.09444f, 0.03186f, -0.02378f, 0.06505f, -0.00827f, 0.01481f, 0.06017f, 0.07599f, -0.01809f, 0.02611f, -0.02363f, -0.03966f, -0.00864f, -0.14684f, -0.01832f, 0.04168f, -0.02055f, -0.01776f, 0.08610f, -0.01098f, -0.01863f, -0.00875f, -0.09043f, 0.08252f, 0.05292f, 0.00970f, -0.00441f, 0.02174f, -0.02128f, 0.06248f, -0.03819f, 0.03359f, 0.07625f, -0.02027f, -0.04740f, 0.06997f, 0.03150f, -0.03320f, 0.02517f, 0.02479f, 0.01216f, 0.15453f, 0.03680f, 0.11264f, 0.04144f, 0.03205f, 0.04288f, -0.13173f, -0.03370f, 0.02775f, 0.05728f, 0.04577f, -0.11725f, 0.01067f, 0.00832f, -0.03122f, 0.00079f, 0.02066f, -0.00601f, -0.07553f, -0.04721f, -0.01344f, -0.00446f, 0.08158f, -0.07200f, 0.02428f, -0.09635f, 0.00766f, 0.05715f, -0.08045f, 0.03741f, -0.05294f, -0.00175f, -0.05672f, -0.00789f};
// The int8 model's normalised [CLS] vector of doc text, from the Python reference forward pass.
const float DocReference[] = {-0.04200f, -0.01588f, -0.04653f, -0.05240f, -0.10395f, 0.01243f, -0.05018f, 0.00398f, -0.01073f, -0.00202f, 0.04753f, -0.10851f, 0.00610f, 0.05737f, 0.03743f, 0.00696f, -0.08165f, 0.05446f, -0.01340f, -0.08919f, 0.00442f, -0.02879f, -0.01564f, -0.01128f, -0.04983f, -0.03252f, -0.01969f, 0.01612f, -0.03129f, -0.02944f, 0.05235f, -0.02638f, 0.03409f, 0.02339f, -0.02414f, 0.06046f, 0.03185f, 0.04697f, 0.00985f, -0.04426f, 0.11964f, 0.02500f, -0.07076f, -0.04503f, -0.04618f, -0.00289f, 0.01764f, 0.00200f, 0.00519f, 0.02479f, -0.00599f, -0.06435f, -0.02429f, -0.03224f, -0.11151f, -0.01185f, 0.08348f, 0.04238f, -0.00086f, 0.01034f, 0.05066f, -0.01475f, -0.02570f, -0.02062f, 0.03380f, 0.04787f, -0.05567f, -0.05235f, 0.01574f, 0.04215f, 0.01210f, 0.02645f, 0.12444f, 0.05827f, 0.05949f, -0.05426f, -0.04390f, 0.00584f, 0.10447f, -0.01942f, -0.06125f, -0.04551f, 0.01485f, 0.09741f, -0.09567f, 0.01438f, -0.02866f, -0.01641f, 0.00378f, 0.08644f, 0.05865f, 0.06817f, -0.01861f, 0.01082f, -0.00748f, -0.02634f, -0.04541f, -0.01947f, -0.03023f, 0.10767f, -0.00098f, -0.08091f, -0.00597f, 0.02070f, -0.08965f, 0.02701f, -0.09842f, 0.04102f, 0.01746f, -0.02085f, -0.01458f, 0.00286f, -0.02494f, -0.04980f, -0.07099f, 0.02573f, 0.01221f, 0.03333f, -0.07097f, -0.07089f, 0.07772f, -0.01999f, -0.00049f, -0.01809f, -0.02159f, 0.00632f, 0.03818f, 0.03757f, -0.00858f, -0.00453f, -0.00525f, 0.00014f, 0.01257f, 0.02315f, -0.04130f, -0.05469f, -0.05323f, -0.02763f, -0.00810f, -0.13689f, 0.06747f, 0.08671f, -0.03180f, -0.02903f, 0.11643f, -0.05152f, -0.00021f, -0.00058f, -0.00498f, -0.06734f, -0.03168f, 0.02757f, 0.01340f, 0.02298f, 0.06643f, -0.03246f, 0.00503f, 0.03369f, 0.01252f, 0.07604f, -0.07328f, 0.02946f, 0.03878f, -0.02072f, 0.03462f, -0.00592f, -0.06133f, -0.04730f, 0.00001f, 0.05759f, -0.01700f, 0.02635f, 0.03158f, 0.03134f, -0.03936f, -0.03417f, -0.01652f, 0.05518f, -0.00105f, -0.01934f, 0.02704f, -0.03798f, 0.01255f, -0.08467f, -0.05350f, -0.01731f, -0.01442f, 0.01292f, -0.04172f, -0.03920f, -0.02582f, 0.20058f, 0.03613f, -0.02902f, 0.03266f, -0.02508f, 0.07418f, -0.01545f, 0.06624f, 0.03048f, 0.00835f, 0.03025f, -0.08498f, 0.06897f, -0.04248f, -0.00225f, -0.00312f, 0.03154f, 0.04267f, -0.03641f, 0.01350f, -0.01676f, 0.05854f, 0.04277f, -0.10419f, 0.06218f, -0.03257f, -0.02527f, 0.12490f, -0.05726f, -0.01014f, 0.04627f, 0.07389f, -0.12924f, 0.00588f, 0.02008f, -0.01999f, -0.09527f, 0.02805f, -0.05338f, 0.04113f, -0.03004f, 0.00028f, 0.06340f, -0.14646f, 0.09624f, 0.05460f, -0.00981f, 0.01409f, -0.02166f, -0.00863f, 0.10051f, 0.05077f, -0.02628f, -0.00322f, 0.00922f, -0.04119f, 0.03602f, -0.06372f, 0.11791f, 0.07841f, 0.02319f, 0.05180f, 0.02402f, -0.00109f, -0.07151f, -0.00541f, -0.03868f, 0.00389f, 0.01648f, 0.05468f, 0.11896f, 0.00110f, -0.02321f, 0.07100f, 0.04226f, -0.06321f, 0.05876f, -0.01896f, -0.07998f, 0.02809f, 0.00688f, -0.01995f, -0.02917f, -0.00761f, 0.01926f, -0.08163f, -0.01468f, -0.07379f, 0.03926f, -0.03053f, 0.00203f, 0.06590f, 0.01568f, -0.05892f, -0.02506f, 0.07502f, 0.01425f, -0.03268f, 0.04852f, -0.01701f, -0.00444f, -0.04577f, 0.03371f, -0.04315f, 0.02973f, -0.00598f, 0.01419f, -0.00987f, -0.07793f, -0.03171f, -0.01465f, -0.03050f, -0.06471f, -0.10606f, -0.03062f, 0.03026f, 0.03919f, 0.04761f, -0.03083f, 0.09171f, -0.02783f, 0.07117f, 0.01564f, 0.00692f, -0.06995f, 0.14160f, -0.02913f, -0.00283f, -0.09662f, 0.06939f, -0.05171f, -0.00222f, 0.03473f, 0.00630f, -0.09327f, -0.01501f, 0.08871f, -0.02941f, 0.10866f, 0.02457f, 0.02446f, 0.14119f, -0.00060f, 0.07863f, -0.09622f, -0.03808f, -0.05427f, -0.05378f, 0.01670f, 0.00458f, 0.08576f, -0.02608f, 0.04375f, 0.01136f, 0.00504f, -0.00642f, 0.02256f, -0.01337f, 0.04295f, 0.01777f, 0.09451f, -0.07699f, 0.04751f, -0.00962f, 0.05441f, -0.05344f, 0.01535f, -0.02683f, -0.06162f, -0.03367f, 0.00400f, 0.03518f, -0.03675f, 0.06695f, -0.00384f, -0.02910f, 0.03907f, 0.08479f, -0.02252f, 0.02025f, -0.03535f, 0.05012f, -0.03950f, -0.01630f, 0.06530f, -0.01997f, -0.00274f, 0.03450f, -0.00855f, -0.03943f, 0.07797f, 0.01885f, -0.08839f};

double DenseTestCosine(const TArray<float>& A, const float* B, int32 N)
{
	double Dot = 0.0, La = 0.0, Lb = 0.0;
	for (int32 I = 0; I < N && I < A.Num(); ++I) { Dot += A[I] * B[I]; La += A[I] * A[I]; Lb += B[I] * B[I]; }
	return La > 0.0 && Lb > 0.0 ? Dot / FMath::Sqrt(La * Lb) : 0.0;
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpDenseSearchTest,
	"EngineWire.Gateway.DenseSearch",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpDenseSearchTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FMcpCapabilityStore& Store = FMcpCapabilityStore::Get();
	if (!TestTrue(TEXT("capability store is ready"), Store.IsReady())) return false;
	McpDenseSearch::Warm(Store);
	// The warm-up encodes the catalog on a worker; wait for it between frames, so the editor keeps ticking (a test that
	// blocks the game thread for the minutes a cold cache takes stalls the automation run it is part of).
	const double Until = FPlatformTime::Seconds() + 600.0;
	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Until, &Store]()
	{
		if (McpDenseSearch::GetState() == McpDenseSearch::EState::Warming && FPlatformTime::Seconds() < Until) return false;
		FString Detail;
		if (!TestTrue(TEXT("the encoder loads and encodes every record within 10 minutes"), McpDenseSearch::GetState(&Detail) == McpDenseSearch::EState::Ready))
		{
			AddError(Detail);
			return true;
		}

		for (const FTokenCase& Case : TokenCases)
		{
			TArray<int32> Ids;
			McpDenseSearch::EncodeText(Case.Text, &Ids);
			auto Join = [](const TArray<int32>& L) { FString O; for (const int32 V : L) O += FString::Printf(TEXT("%d "), V); return O; };
			TestTrue(*FString::Printf(TEXT("WordPiece ids of '%s': %s, expected %s"), Case.Text, *Join(Ids), *Join(Case.Ids)), Ids == Case.Ids);
		}
		const int32 Dims = UE_ARRAY_COUNT(QueryReference);
		const TArray<float> Query = McpDenseSearch::EncodeText(TokenCases[0].Text);
		const TArray<float> Doc = McpDenseSearch::EncodeText(TokenCases[1].Text);
		TestEqual(TEXT("384 dimensions"), Query.Num(), Dims);
		const double QueryCos = DenseTestCosine(Query, QueryReference, Dims);
		const double DocCos = DenseTestCosine(Doc, DocReference, Dims);
		TestTrue(*FString::Printf(TEXT("the forward pass matches the reference (query cosine %.6f)"), QueryCos), QueryCos > 0.9995);
		TestTrue(*FString::Printf(TEXT("the forward pass matches the reference (record cosine %.6f)"), DocCos), DocCos > 0.9995);

		// A request in words no record uses still finds its capability through the encoder.
		TArray<float> Cosines;
		TestTrue(TEXT("similarities are served"), McpDenseSearch::Similarities(TEXT("make the scene brighter at night"), Store.GetRecords(), Cosines));
		int32 Encoded = 0;
		for (const float Cosine : Cosines) Encoded += Cosine != 0.f ? 1 : 0;
		TestEqual(TEXT("every record is encoded"), Encoded, Store.GetRecords().Num());
		return true;
	}));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
