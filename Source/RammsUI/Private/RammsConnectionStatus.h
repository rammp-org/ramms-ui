// RammsConnectionStatus.h -- private
//
// The live state of the servers the UI is reached through, for debugging a link that does not work:
//   - Remote Control's HTTP server (the API the web remote and tools call) and its WebSocket server,
//     read from the WebRemoteControl module: whether each listens, on which port, the WebSocket
//     clients connected, and the HTTP requests seen (how many, the last one's age, verb, path and
//     sender, from a request preprocessor that lets every request through);
//   - the RMSS stream server (URammsStreamingSubsystem): whether it listens, its port, its clients,
//     the frames arriving (a rate, and how long since the last) and why it last failed to start;
//   - the UI streamer (rammpui-stream.sh, run beside the app on the Jetson), asked over HTTP on this
//     device for its /status: whether it runs, the address to open, and the browsers watching --
//     where each is, whether it is connected or has control, and for how long.
// The settings panel's Connections section shows these rows, refreshed while it is open, and the
// console command ramms.Connections writes them to the log (for a device reached over SSH).
//
// Remote Control is read through its module interface, found at run time (an include path, nothing
// linked): if WebRemoteControl is not loaded, its rows say so rather than anything failing.

#pragma once

#include "CoreMinimal.h"

namespace RammsConnectionStatus
{
	/** What a row's dot says at a glance; the row's words always say it too. */
	enum class EState : uint8
	{
		Active, // listening, with traffic or a client
		Idle,	// listening, nothing connected or arriving
		Off,	// not running by design (disabled in this run, not in this build)
		Error,	// should be listening and is not
	};

	struct FRow
	{
		FText  Title;
		EState State = EState::Off;
		/** One or two words: Listening, Receiving, Stopped, Off, ... */
		FText StateText;
		/** The port and what is known about it, in a line or two. */
		FText Detail;
	};

	/**
	 * Start counting Remote Control traffic, and sampling the RMSS server's frame count every half
	 * second (for a frame rate and the time since the last frame, whether or not anyone is looking):
	 * called by the RammsUI module at startup.
	 */
	void Startup();
	void Shutdown();

	/**
	 * Remote Control HTTP, Remote Control WebSocket, RMSS and the UI stream, now. Detail may hold
	 * line breaks. The UI stream row is the last answer from the streamer (asked again at most once
	 * a second while something keeps calling this), "Checking" before the first.
	 */
	TArray<FRow> Describe(const UObject* WorldContextObject);

	/** One browser watching the UI stream, as the streamer's /status reports it. */
	struct FUIStreamViewer
	{
		FString Address;
		bool	bConnected = false;
		bool	bControlling = false;
		int32	Seconds = 0;
	};

	/** The UI streamer's /status (rammpui-stream.sh, Scripts/UIStream in rammp-ui). */
	struct FUIStreamStatus
	{
		int32					Port = 0;
		FString					Encoder;
		bool					bHardwareEncoder = false;
		int32					Width = 0;
		int32					Height = 0;
		int32					Fps = 0;
		bool					bStreaming = false;
		bool					bControlAllowed = false;
		bool					bKeyRequired = false;
		int32					MaxViewers = 0;
		TArray<FUIStreamViewer> Viewers;
	};

	/** What asking the streamer found. */
	enum class EUIStreamProbe : uint8
	{
		Unknown,	// not asked yet, or the last answer is too old to show
		NotRunning, // nothing answered on the port
		Running,	// it answered with its status
		NoStatus,	// something answered, but has no /status (a streamer from before it had one)
		BadAnswer,	// something answered /status with what is not a streamer's status
	};

	/** Read a /status body; false if it is not one. */
	bool ParseUIStreamStatus(const FString& Json, FUIStreamStatus& Out);

	/**
	 * What an HTTP answer to GET /status was. Running (OutStatus filled) for a streamer's status.
	 * NoStatus only when the answer is a streamer's own, from before /status: its 404 ("not found") or,
	 * started with --key, its 403 asking for the key, sent with its "frame-ancestors 'none'" policy.
	 * Anything else (another program on the port) is BadAnswer.
	 */
	EUIStreamProbe ClassifyUIStreamAnswer(int32 Code, const FString& Body, const FString& ContentSecurityPolicy, FUIStreamStatus& OutStatus);

	/**
	 * The UI stream row for what the probe found. DeviceAddresses: this device's network addresses, for
	 * the address to open -- every one of them, since which a phone can reach (the LAN's, not a Docker
	 * bridge's, say) is not known here.
	 */
	FRow DescribeUIStream(EUIStreamProbe Probe, const FUIStreamStatus& Status, int32 Port, const TArray<FString>& DeviceAddresses);
} // namespace RammsConnectionStatus
