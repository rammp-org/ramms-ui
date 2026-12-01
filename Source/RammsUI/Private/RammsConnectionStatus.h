// RammsConnectionStatus.h -- private
//
// The live state of the servers the UI is reached through, for debugging a link that does not work:
//   - Remote Control's HTTP server (the API the web remote and tools call) and its WebSocket server,
//     read from the WebRemoteControl module: whether each listens, on which port, the WebSocket
//     clients connected, and the HTTP requests seen (how many, the last one's age, verb, path and
//     sender, from a request preprocessor that lets every request through);
//   - the RMSS stream server (URammsStreamingSubsystem): whether it listens, its port, its clients,
//     the frames arriving (a rate, and how long since the last) and why it last failed to start.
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

	/** Remote Control HTTP, Remote Control WebSocket and RMSS, now. Detail may hold a line break. */
	TArray<FRow> Describe(const UObject* WorldContextObject);
} // namespace RammsConnectionStatus
