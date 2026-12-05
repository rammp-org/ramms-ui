// Tests for the Settings > Connections "UI stream" row: reading the UI streamer's /status
// (rammpui-stream.sh) and the row it makes, for each thing asking the streamer can find.

#include "CoreMinimal.h"
#include "Misc/AutomationTest.h"
#include "RammsConnectionStatus.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace RammsConnectionStatusTests
{
	using namespace RammsConnectionStatus;

	// What rammpui-stream.sh's /status says with two viewers, one of them still connecting.
	const TCHAR* TwoViewers = TEXT(R"({"version": 1, "port": 8080, "encoder": "nvv4l2h264enc", "hardware_encoder": true,
		"width": 1080, "height": 1920, "fps": 30, "streaming": true, "control_allowed": true, "key_required": false,
		"max_viewers": 4, "viewers": [
			{"id": "65f06371", "address": "172.16.204.12", "connected": true, "controlling": true, "seconds": 185},
			{"id": "6ee1e3ea", "address": "::ffff:172.16.204.40", "connected": false, "controlling": false, "seconds": 3}]})");
} // namespace RammsConnectionStatusTests

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRammsUIStreamStatusParse, "Ramms.UI.Connections.UIStream.Parse",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRammsUIStreamStatusParse::RunTest(const FString& Parameters)
{
	using namespace RammsConnectionStatusTests;

	FUIStreamStatus Status;
	TestTrue(TEXT("a streamer's /status is read"), ParseUIStreamStatus(TwoViewers, Status));
	TestEqual(TEXT("port"), Status.Port, 8080);
	TestEqual(TEXT("encoder"), Status.Encoder, FString(TEXT("nvv4l2h264enc")));
	TestTrue(TEXT("hardware encoder"), Status.bHardwareEncoder);
	TestTrue(TEXT("size"), Status.Width == 1080 && Status.Height == 1920);
	TestEqual(TEXT("fps"), Status.Fps, 30);
	TestTrue(TEXT("control allowed"), Status.bControlAllowed);
	TestFalse(TEXT("no key"), Status.bKeyRequired);
	if (TestEqual(TEXT("two viewers"), Status.Viewers.Num(), 2))
	{
		TestEqual(TEXT("first viewer's address"), Status.Viewers[0].Address, FString(TEXT("172.16.204.12")));
		TestTrue(TEXT("first viewer connected"), Status.Viewers[0].bConnected);
		TestTrue(TEXT("first viewer has control"), Status.Viewers[0].bControlling);
		TestEqual(TEXT("first viewer's time"), Status.Viewers[0].Seconds, 185);
		TestEqual(TEXT("an IPv4-mapped address is shown as IPv4"), Status.Viewers[1].Address, FString(TEXT("172.16.204.40")));
		TestFalse(TEXT("second viewer still connecting"), Status.Viewers[1].bConnected);
	}

	FUIStreamStatus Empty;
	TestTrue(TEXT("no viewers is a status too"), ParseUIStreamStatus(TEXT(R"({"version": 1, "viewers": []})"), Empty));
	TestEqual(TEXT("and has none"), Empty.Viewers.Num(), 0);

	FUIStreamStatus Bad;
	TestFalse(TEXT("an HTML page is not a status"), ParseUIStreamStatus(TEXT("<!doctype html><title>x</title>"), Bad));
	TestFalse(TEXT("JSON without a version is not one"), ParseUIStreamStatus(TEXT(R"({"viewers": []})"), Bad));
	TestFalse(TEXT("nor is JSON without viewers"), ParseUIStreamStatus(TEXT(R"({"version": 1})"), Bad));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRammsUIStreamRow, "Ramms.UI.Connections.UIStream.Row",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRammsUIStreamRow::RunTest(const FString& Parameters)
{
	using namespace RammsConnectionStatusTests;
	const TArray<FString> Device = { FString(TEXT("172.16.204.30")) };

	// Watched: active, with the address to open, each viewer and what it is doing, and the video.
	FUIStreamStatus Status;
	ParseUIStreamStatus(TwoViewers, Status);
	FRow		  Row = DescribeUIStream(EUIStreamProbe::Running, Status, 8080, Device);
	const FString Detail = Row.Detail.ToString();
	TestTrue(TEXT("watched: active"), Row.State == EState::Active);
	TestEqual(TEXT("watched: says so"), Row.StateText.ToString(), FString(TEXT("Streaming")));
	TestTrue(TEXT("the address to open"), Detail.Contains(TEXT("Open http://172.16.204.30:8080/")));
	TestTrue(TEXT("how many"), Detail.Contains(TEXT("2 viewers")));
	TestTrue(TEXT("who has control, for how long"), Detail.Contains(TEXT("172.16.204.12: has control, 3 min")));
	TestTrue(TEXT("who is still connecting"), Detail.Contains(TEXT("172.16.204.40: connecting, 3 s")));
	TestTrue(TEXT("the video"), Detail.Contains(TEXT("1080x1920, 30 fps, nvv4l2h264enc (hardware)")));
	TestTrue(TEXT("one viewer a line"), Detail.Contains(TEXT("\n172.16.204.12")) && Detail.Contains(TEXT("\n172.16.204.40")));

	// Nobody watching: idle, ready, with the address.
	FUIStreamStatus Idle = Status;
	Idle.Viewers.Reset();
	Idle.bKeyRequired = true;
	Idle.bControlAllowed = false;
	Idle.bHardwareEncoder = false;
	Idle.Encoder = TEXT("x264enc");
	Row = DescribeUIStream(EUIStreamProbe::Running, Idle, 8080, Device);
	TestTrue(TEXT("unwatched: idle"), Row.State == EState::Idle);
	TestEqual(TEXT("unwatched: ready"), Row.StateText.ToString(), FString(TEXT("Ready")));
	TestTrue(TEXT("with a key: the address says one is needed, not what it is"), Row.Detail.ToString().Contains(TEXT("Open http://172.16.204.30:8080/?key=<its key>")));
	TestTrue(TEXT("no viewers"), Row.Detail.ToString().Contains(TEXT("No viewers")));
	TestTrue(TEXT("view only, software encoder"), Row.Detail.ToString().Contains(TEXT("x264enc, view only")));

	// Only connecting: not active yet.
	FUIStreamStatus Joining = Status;
	Joining.Viewers.RemoveAt(0);
	Row = DescribeUIStream(EUIStreamProbe::Running, Joining, 8080, Device);
	TestTrue(TEXT("only connecting: idle"), Row.State == EState::Idle);
	TestEqual(TEXT("only connecting: says so"), Row.StateText.ToString(), FString(TEXT("Connecting")));
	TestTrue(TEXT("one viewer"), Row.Detail.ToString().Contains(TEXT("1 viewer")) && !Row.Detail.ToString().Contains(TEXT("1 viewers")));

	// Not running, not asked yet, an older streamer, something else on the port.
	const FUIStreamStatus None;
	Row = DescribeUIStream(EUIStreamProbe::NotRunning, None, 8080, Device);
	TestTrue(TEXT("not running: off"), Row.State == EState::Off);
	TestTrue(TEXT("not running: names the port and the script"), Row.Detail.ToString().Contains(TEXT("port 8080")) && Row.Detail.ToString().Contains(TEXT("rammpui-stream.sh")));
	Row = DescribeUIStream(EUIStreamProbe::Unknown, None, 8080, Device);
	TestEqual(TEXT("not asked yet: checking"), Row.StateText.ToString(), FString(TEXT("Checking")));
	Row = DescribeUIStream(EUIStreamProbe::NoStatus, None, 8080, Device);
	TestTrue(TEXT("older streamer: running, idle"), Row.State == EState::Idle);
	Row = DescribeUIStream(EUIStreamProbe::BadAnswer, None, 8080, Device);
	TestTrue(TEXT("something else on the port: an error"), Row.State == EState::Error);

	// Several addresses (a Docker bridge's before the LAN's): every one is offered.
	Row = DescribeUIStream(EUIStreamProbe::Running, Idle, 8080, TArray<FString>{ FString(TEXT("172.17.0.1")), FString(TEXT("172.16.204.30")) });
	TestTrue(TEXT("several addresses: each offered"), Row.Detail.ToString().Contains(
		TEXT("Open http://172.17.0.1:8080/?key=<its key> or http://172.16.204.30:8080/?key=<its key>")));

	// No network address: still says where (this device), not an empty host.
	Row = DescribeUIStream(EUIStreamProbe::Running, Idle, 8080, TArray<FString>());
	TestTrue(TEXT("no address"), Row.Detail.ToString().Contains(TEXT("http://<this device>:8080/")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRammsUIStreamClassify, "Ramms.UI.Connections.UIStream.Classify",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRammsUIStreamClassify::RunTest(const FString& Parameters)
{
	using namespace RammsConnectionStatusTests;
	const FString	Policy = TEXT("frame-ancestors 'none'");
	FUIStreamStatus Status;

	TestTrue(TEXT("a streamer's status: running"), ClassifyUIStreamAnswer(200, TwoViewers, Policy, Status) == EUIStreamProbe::Running);
	TestEqual(TEXT("and read"), Status.Viewers.Num(), 2);
	TestTrue(TEXT("an older streamer's 404: no status"), ClassifyUIStreamAnswer(404, TEXT("not found\n"), Policy, Status) == EUIStreamProbe::NoStatus);
	TestTrue(TEXT("an older streamer's 403 asking for its key: no status"),
		ClassifyUIStreamAnswer(403, TEXT("This stream needs its key: open the address with ?key=...\n"), Policy, Status) == EUIStreamProbe::NoStatus);
	TestTrue(TEXT("another server's 404: something else"), ClassifyUIStreamAnswer(404, TEXT("<html>Not Found</html>"), FString(), Status) == EUIStreamProbe::BadAnswer);
	TestTrue(TEXT("another server's 403: something else"), ClassifyUIStreamAnswer(403, TEXT("Forbidden"), FString(), Status) == EUIStreamProbe::BadAnswer);
	TestTrue(TEXT("the streamer's text without its policy: something else"), ClassifyUIStreamAnswer(404, TEXT("not found\n"), FString(), Status) == EUIStreamProbe::BadAnswer);
	TestTrue(TEXT("a 200 that is not a status: something else"), ClassifyUIStreamAnswer(200, TEXT("<!doctype html>"), Policy, Status) == EUIStreamProbe::BadAnswer);
	TestTrue(TEXT("a 500: something else"), ClassifyUIStreamAnswer(500, FString(), Policy, Status) == EUIStreamProbe::BadAnswer);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
