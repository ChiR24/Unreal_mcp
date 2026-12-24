// McpImageContentTests.cpp — a tool result gains an image block only for a picture: a description whose examples quote
// the placeholder a reply's text copy says in an image's place (describe of screenshot) comes back as text alone, and a
// reply with a picture still gets its block, whatever else it quotes.

#include "MCP/Protocol/McpJsonRpc.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonValue.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpImageContentTest,
	"EngineWire.Protocol.ImageContent",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpImageContentTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FString Placeholder = TEXT("<omitted; see image content>");
	// A record's example of a screenshot reply, as describe gives it.
	const auto Described = [&Placeholder]()
	{
		TSharedPtr<FJsonObject> Output = MakeShared<FJsonObject>();
		Output->SetStringField(TEXT("imageBase64"), Placeholder);
		Output->SetStringField(TEXT("mimeType"), TEXT("image/png"));
		TSharedPtr<FJsonObject> Example = MakeShared<FJsonObject>();
		Example->SetObjectField(TEXT("output"), Output);
		TSharedPtr<FJsonObject> Record = MakeShared<FJsonObject>();
		Record->SetArrayField(TEXT("examples"), {MakeShared<FJsonValueObject>(Example)});
		TSharedPtr<FJsonObject> Reply = MakeShared<FJsonObject>();
		Reply->SetBoolField(TEXT("success"), true);
		Reply->SetObjectField(TEXT("record"), Record);
		return Reply;
	};
	const auto Blocks = [](const TSharedPtr<FJsonObject>& Result, const FString& Type)
	{
		TArray<TSharedPtr<FJsonObject>> Found;
		for (const TSharedPtr<FJsonValue>& Each : Result->GetArrayField(TEXT("content")))
		{
			if (Each->AsObject()->GetStringField(TEXT("type")) == Type)
			{
				Found.Add(Each->AsObject());
			}
		}
		return Found;
	};

	const TSharedPtr<FJsonObject> Description = FMcpJsonRpc::BuildToolResult(true, TEXT("described"), Described());
	TestEqual(TEXT("a description quoting the placeholder gets no image block"), Blocks(Description, TEXT("image")).Num(), 0);
	const TArray<TSharedPtr<FJsonObject>> Texts = Blocks(Description, TEXT("text"));
	TestTrue(TEXT("and its text keeps the example as it is"), Texts.Num() == 1 && Texts[0]->GetStringField(TEXT("text")).Contains(Placeholder));

	// The first bytes of a PNG, base64: a picture, beside the same example.
	const FString Picture = TEXT("iVBORw0KGgo=");
	TSharedPtr<FJsonObject> Shot = Described();
	TSharedPtr<FJsonObject> Data = MakeShared<FJsonObject>();
	Data->SetStringField(TEXT("imageBase64"), Picture);
	Data->SetStringField(TEXT("mimeType"), TEXT("image/png"));
	Shot->SetObjectField(TEXT("data"), Data);
	const TSharedPtr<FJsonObject> Captured = FMcpJsonRpc::BuildToolResult(true, TEXT("captured"), Shot);
	const TArray<TSharedPtr<FJsonObject>> Images = Blocks(Captured, TEXT("image"));
	TestTrue(TEXT("a reply with a picture gets its block"), Images.Num() == 1 && Images[0]->GetStringField(TEXT("data")) == Picture);
	TestFalse(TEXT("and its text does not carry the picture"), Blocks(Captured, TEXT("text"))[0]->GetStringField(TEXT("text")).Contains(Picture));

	// Two pictures in a list, one of them mirrored elsewhere: a block each, in their order.
	const FString Second = TEXT("iVBORw0KGgoAAAAA");
	const auto Holding = [](const FString& Base64)
	{
		TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
		Out->SetStringField(TEXT("imageBase64"), Base64);
		return Out;
	};
	TSharedPtr<FJsonObject> Both = MakeShared<FJsonObject>();
	Both->SetArrayField(TEXT("returned"), {MakeShared<FJsonValueObject>(Holding(Picture)), MakeShared<FJsonValueObject>(Holding(Second))});
	Both->SetObjectField(TEXT("mirror"), Holding(Second));
	const TSharedPtr<FJsonObject> Shown = FMcpJsonRpc::BuildToolResult(true, TEXT("two"), Both);
	const TArray<TSharedPtr<FJsonObject>> Two = Blocks(Shown, TEXT("image"));
	TestTrue(TEXT("each of two pictures gets a block, once"), Two.Num() == 2 && Two[0]->GetStringField(TEXT("data")) == Picture && Two[1]->GetStringField(TEXT("data")) == Second);

	// Cut short, or by a size limit, which ends it in a note.
	for (const TCHAR* Cut : {TEXT("iVBORw0KGgo"), TEXT("iVBORw0KGgo=... [29000 more characters cut]")})
	{
		TSharedPtr<FJsonObject> Broken = MakeShared<FJsonObject>();
		Broken->SetStringField(TEXT("imageBase64"), Cut);
		TestEqual(TEXT("base64 cut short is no picture"), Blocks(FMcpJsonRpc::BuildToolResult(true, TEXT("cut"), Broken), TEXT("image")).Num(), 0);
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
