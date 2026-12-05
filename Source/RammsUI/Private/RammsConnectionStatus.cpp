// RammsConnectionStatus.cpp

#include "RammsConnectionStatus.h"

#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "HttpModule.h"
#include "HttpServerRequest.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "IPAddress.h"
#include "IWebRemoteControlModule.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/CoreDelegates.h"
#include "Misc/ScopeLock.h"
#include "Modules/ModuleManager.h"
#include "RammsStreamingSubsystem.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "SocketSubsystem.h"

#define LOCTEXT_NAMESPACE "RammsConnectionStatus"

DEFINE_LOG_CATEGORY_STATIC(LogRammsConnections, Log, All);

namespace RammsConnectionStatus
{
	namespace
	{
		/** What Remote Control's own delegates and the preprocessor have seen since startup. */
		struct FRemoteControlCounts
		{
			FCriticalSection Lock;
			int64			 HttpRequests = 0;
			double			 LastRequestTime = 0.0;
			FString			 LastRequestVerb;
			FString			 LastRequestPath;
			FString			 LastRequestPeer;
			int32			 WebSocketClients = 0;
			int64			 WebSocketConnections = 0;
			uint32			 HttpPortStarted = 0;
			uint32			 WebSocketPortStarted = 0;

			bool			bBound = false;
			FDelegateHandle Preprocessor;
			FDelegateHandle SocketOpened;
			FDelegateHandle SocketClosed;
			FDelegateHandle HttpStarted;
			FDelegateHandle WebSocketStarted;
			FDelegateHandle PostEngineInit;
		};

		FRemoteControlCounts& Counts()
		{
			static FRemoteControlCounts Instance;
			return Instance;
		}

		/**
		 * The RMSS server's frame count, sampled every half second: the server keeps counts, not
		 * times, so a rate and "the last frame was N s ago" come from watching the count move. One
		 * server is watched, the running game's (the first game or PIE world's, or the one a
		 * Describe last asked about).
		 */
		struct FStreamSampler
		{
			TWeakObjectPtr<URammsStreamingSubsystem> Subsystem;
			int64									 Frames = -1;
			double									 SampleTime = 0.0;
			double									 LastNewFrame = 0.0; // 0: none since sampling began
			double									 Since = 0.0;		 // when sampling of this server began
			double									 Rate = 0.0;
			FTSTicker::FDelegateHandle				 Ticker;

			void Sample(URammsStreamingSubsystem* Streaming, double Now)
			{
				if (Streaming != Subsystem.Get())
				{
					Subsystem = Streaming;
					Frames = -1;
				}
				if (!Streaming || !Streaming->IsServerRunning())
				{
					Frames = -1;
					return;
				}
				const int64 Count = Streaming->GetStreamStats().FramesReceived;
				if (Frames < 0 || Count < Frames) // first look, or a restarted server counting again
				{
					Frames = Count;
					SampleTime = Now;
					Since = Now;
					LastNewFrame = 0.0;
					Rate = 0.0;
					return;
				}
				const double Interval = Now - SampleTime;
				if (Interval < 0.25)
				{
					return;
				}
				const int64	 NewFrames = Count - Frames;
				const double Latest = NewFrames / Interval;
				Rate = (Rate > 0.0 && NewFrames > 0) ? 0.5 * Rate + 0.5 * Latest : Latest;
				if (NewFrames > 0)
				{
					LastNewFrame = Now;
				}
				Frames = Count;
				SampleTime = Now;
			}
		};

		FStreamSampler& Sampler()
		{
			static FStreamSampler Instance;
			return Instance;
		}

		URammsStreamingSubsystem* FindGameStreaming()
		{
			if (!GEngine)
			{
				return nullptr;
			}
			for (const FWorldContext& Context : GEngine->GetWorldContexts())
			{
				if ((Context.WorldType == EWorldType::Game || Context.WorldType == EWorldType::PIE) && Context.OwningGameInstance)
				{
					if (URammsStreamingSubsystem* Streaming = Context.OwningGameInstance->GetSubsystem<URammsStreamingSubsystem>())
					{
						return Streaming;
					}
				}
			}
			return nullptr;
		}

		bool TickSampler(float)
		{
			FStreamSampler&			  S = Sampler();
			URammsStreamingSubsystem* Streaming = S.Subsystem.Get();
			if (!Streaming || !Streaming->IsServerRunning())
			{
				Streaming = FindGameStreaming();
			}
			S.Sample(Streaming, FPlatformTime::Seconds());
			return true;
		}

		IWebRemoteControlModule* RemoteControl()
		{
			return FModuleManager::GetModulePtr<IWebRemoteControlModule>(TEXT("WebRemoteControl"));
		}

		/**
		 * Whether WebRemoteControl set itself up in this run. Outside the editor it stays loaded but
		 * inert without -RCWebControlEnable, and -RCWebControlDisable turns it off anywhere; it
		 * registers its WebControl.* console commands only once set up, so they tell which happened
		 * without repeating its test (an editor binary run with -game, for one, sets it up).
		 */
		bool RemoteControlEnabledThisRun()
		{
			return IConsoleManager::Get().FindConsoleObject(TEXT("WebControl.StartServer")) != nullptr;
		}

		/** The ports Remote Control reads at startup (its config, else the engine defaults), unless it said which it bound. */
		void RemoteControlPorts(int32& OutHttp, int32& OutWebSocket)
		{
			OutHttp = 30010;
			OutWebSocket = 30020;
			const TCHAR*  Section = TEXT("/Script/RemoteControlCommon.RemoteControlSettings");
			const FString File = GConfig ? GConfig->GetConfigFilename(TEXT("RemoteControl")) : FString();
			if (GConfig && !File.IsEmpty())
			{
				GConfig->GetInt(Section, TEXT("RemoteControlHttpServerPort"), OutHttp, File);
				GConfig->GetInt(Section, TEXT("RemoteControlWebSocketServerPort"), OutWebSocket, File);
			}
			FRemoteControlCounts& C = Counts();
			FScopeLock			  Guard(&C.Lock);
			if (C.HttpPortStarted)
			{
				OutHttp = static_cast<int32>(C.HttpPortStarted);
			}
			if (C.WebSocketPortStarted)
			{
				OutWebSocket = static_cast<int32>(C.WebSocketPortStarted);
			}
		}

		/**
		 * The address Remote Control's HTTP server listens on, as the engine's HTTP server picks it:
		 * [HTTPServer.Listeners] in the engine config, a ListenerOverrides entry for the port over
		 * DefaultBindAddress, and with neither "localhost" -- so by default only this device reaches it.
		 */
		FString HttpBindAddress(int32 Port)
		{
			FString Address = TEXT("localhost");
			if (!GConfig)
			{
				return Address;
			}
			const TCHAR* Section = TEXT("HTTPServer.Listeners");
			GConfig->GetString(Section, TEXT("DefaultBindAddress"), Address, GEngineIni);
			TArray<FString> Overrides;
			GConfig->GetArray(Section, TEXT("ListenerOverrides"), Overrides, GEngineIni);
			for (FString Override : Overrides)
			{
				Override.ReplaceInline(TEXT("("), TEXT(""));
				Override.ReplaceInline(TEXT(")"), TEXT(""));
				uint32 OverridePort = 0;
				if (FParse::Value(*Override, TEXT("Port="), OverridePort) && OverridePort == static_cast<uint32>(Port))
				{
					FParse::Value(*Override, TEXT("BindAddress="), Address);
					break;
				}
			}
			return Address;
		}

		/** The address the WebSocket server listens on: URemoteControlSettings', 0.0.0.0 by default. */
		FString WebSocketBindAddress()
		{
			FString Address = TEXT("0.0.0.0");
			const FString File = GConfig ? GConfig->GetConfigFilename(TEXT("RemoteControl")) : FString();
			if (GConfig && !File.IsEmpty())
			{
				GConfig->GetString(TEXT("/Script/RemoteControlCommon.RemoteControlSettings"), TEXT("RemoteControlWebsocketServerBindAddress"), Address, File);
			}
			return Address;
		}

		/** "30010 (this device only)": who can reach a server listening on Address. */
		FText PortAndReach(int32 Port, const FString& Address)
		{
			const FText PortText = FText::AsNumber(Port, &FNumberFormattingOptions::DefaultNoGrouping());
			const FString A = Address.TrimStartAndEnd();
			if (A.IsEmpty() || A.Equals(TEXT("any"), ESearchCase::IgnoreCase) || A == TEXT("0.0.0.0") || A == TEXT("::"))
			{
				return FText::Format(LOCTEXT("ReachAll", "Port {0} (all networks)"), PortText);
			}
			if (A.Equals(TEXT("localhost"), ESearchCase::IgnoreCase) || A.StartsWith(TEXT("127.")) || A == TEXT("::1"))
			{
				return FText::Format(LOCTEXT("ReachLocal", "Port {0} (this device only)"), PortText);
			}
			return FText::Format(LOCTEXT("ReachAddress", "Port {0} (on {1})"), PortText, FText::FromString(A));
		}

		const TCHAR* VerbText(EHttpServerRequestVerbs Verb)
		{
			switch (Verb)
			{
				case EHttpServerRequestVerbs::VERB_GET:
					return TEXT("GET");
				case EHttpServerRequestVerbs::VERB_POST:
					return TEXT("POST");
				case EHttpServerRequestVerbs::VERB_PUT:
					return TEXT("PUT");
				case EHttpServerRequestVerbs::VERB_PATCH:
					return TEXT("PATCH");
				case EHttpServerRequestVerbs::VERB_DELETE:
					return TEXT("DELETE");
				case EHttpServerRequestVerbs::VERB_OPTIONS:
					return TEXT("OPTIONS");
				case EHttpServerRequestVerbs::VERB_HEAD:
					return TEXT("HEAD");
				default:
					return TEXT("?");
			}
		}

		/** Count a request and let it through: false is "not handled here". */
		bool CountRequest(const FHttpServerRequest& Request, const FHttpResultCallback& OnComplete)
		{
			FRemoteControlCounts& C = Counts();
			FScopeLock			  Guard(&C.Lock);
			++C.HttpRequests;
			C.LastRequestTime = FPlatformTime::Seconds();
			C.LastRequestVerb = VerbText(Request.Verb);
			C.LastRequestPath = Request.RelativePath.GetPath();
			C.LastRequestPeer = Request.PeerAddress.IsValid() ? Request.PeerAddress->ToString(false) : FString();
			return false;
		}

		/**
		 * Hook into Remote Control. Its servers start in its own StartupModule, which may run before or
		 * after this module's, so this runs once the engine is up: the started-port events of servers
		 * already running are missed (the configured ports stand in), and so is a WebSocket client that
		 * connected before then, which in practice none has. The request counter goes on the running
		 * HTTP server now, and again on every later start: a restarted server (WebControl.StopServer and
		 * StartServer, or a port changed in the editor) has a new router, and Remote Control does not
		 * carry other modules' preprocessors over to it.
		 */
		void Bind()
		{
			FRemoteControlCounts& C = Counts();
			if (C.bBound)
			{
				return;
			}
			IWebRemoteControlModule* RC = RemoteControl();
			if (!RC)
			{
				return;
			}
			C.bBound = true;
			C.Preprocessor = RC->RegisterRequestPreprocessor(FHttpRequestHandler::CreateStatic(&CountRequest));
			C.SocketOpened = RC->OnWebSocketConnectionOpened().AddLambda([](FGuid) {
				FRemoteControlCounts& Counts_ = Counts();
				FScopeLock			  Guard(&Counts_.Lock);
				++Counts_.WebSocketClients;
				++Counts_.WebSocketConnections;
			});
			C.SocketClosed = RC->OnWebSocketConnectionClosed().AddLambda([](FGuid) {
				FRemoteControlCounts& Counts_ = Counts();
				FScopeLock			  Guard(&Counts_.Lock);
				Counts_.WebSocketClients = FMath::Max(0, Counts_.WebSocketClients - 1);
			});
			C.HttpStarted = RC->OnHttpServerStarted().AddLambda([](uint32 Port) {
				FRemoteControlCounts& Counts_ = Counts();
				if (IWebRemoteControlModule* Module = RemoteControl())
				{
					Module->UnregisterRequestPreprocessor(Counts_.Preprocessor);
					Counts_.Preprocessor = Module->RegisterRequestPreprocessor(FHttpRequestHandler::CreateStatic(&CountRequest));
				}
				FScopeLock Guard(&Counts_.Lock);
				Counts_.HttpPortStarted = Port;
			});
			C.WebSocketStarted = RC->OnWebSocketServerStarted().AddLambda([](uint32 Port) {
				FRemoteControlCounts& Counts_ = Counts();
				FScopeLock			  Guard(&Counts_.Lock);
				Counts_.WebSocketPortStarted = Port;
				Counts_.WebSocketClients = 0; // a restarted server starts with no one
			});
		}

		FText Age(double Seconds)
		{
			if (Seconds < 60.0)
			{
				return FText::Format(LOCTEXT("AgeSeconds", "{0} s"), FText::AsNumber(FMath::FloorToInt(Seconds)));
			}
			if (Seconds < 3600.0)
			{
				return FText::Format(LOCTEXT("AgeMinutes", "{0} min"), FText::AsNumber(FMath::FloorToInt(Seconds / 60.0)));
			}
			return FText::Format(LOCTEXT("AgeHours", "{0} h"), FText::AsNumber(FMath::FloorToInt(Seconds / 3600.0)));
		}

		FText Clients(int32 Count)
		{
			return FText::Format(LOCTEXT("Clients", "{0} {0}|plural(one=client,other=clients)"), Count);
		}

		void DescribeRemoteControl(TArray<FRow>& Rows, double Now)
		{
			IWebRemoteControlModule* RC = RemoteControl();
			const bool				 bEnabled = RC && RemoteControlEnabledThisRun();
			int32					 HttpPort = 0;
			int32					 WebSocketPort = 0;
			RemoteControlPorts(HttpPort, WebSocketPort);

			FRemoteControlCounts Seen;
			{
				FRemoteControlCounts& C = Counts();
				FScopeLock			  Guard(&C.Lock);
				Seen.HttpRequests = C.HttpRequests;
				Seen.LastRequestTime = C.LastRequestTime;
				Seen.LastRequestVerb = C.LastRequestVerb;
				Seen.LastRequestPath = C.LastRequestPath;
				Seen.LastRequestPeer = C.LastRequestPeer;
				Seen.WebSocketClients = C.WebSocketClients;
				Seen.WebSocketConnections = C.WebSocketConnections;
			}

			// Both added before either is referenced: a second add could move the first.
			const int32 First = Rows.AddDefaulted(2);
			FRow&		Http = Rows[First];
			FRow&		Socket = Rows[First + 1];
			Http.Title = LOCTEXT("HttpTitle", "Remote Control HTTP");
			Socket.Title = LOCTEXT("WebSocketTitle", "Remote Control WebSocket");

			if (!RC)
			{
				for (FRow* Row : { &Http, &Socket })
				{
					Row->State = EState::Off;
					Row->StateText = LOCTEXT("NotAvailable", "Not available");
					Row->Detail = LOCTEXT("NoRemoteControl", "The Remote Control plugin is not loaded in this build.");
				}
				return;
			}
			if (!bEnabled)
			{
				for (FRow* Row : { &Http, &Socket })
				{
					Row->State = EState::Off;
					Row->StateText = LOCTEXT("Off", "Off");
				}
				Http.Detail = LOCTEXT("RemoteControlOff", "Remote Control is off in this run. Start the app with -RCWebControlEnable to turn it on.");
				Socket.Detail = LOCTEXT("RemoteControlOffToo", "Off with Remote Control, as above.");
				return;
			}

			// HTTP
			if (!RC->IsHttpServerRunning())
			{
				Http.State = EState::Error;
				Http.StateText = LOCTEXT("NotListening", "Not listening");
				Http.Detail = FText::Format(LOCTEXT("HttpDown", "Port {0} is not served. Another program may hold it: LogRemoteControl in the log says why."),
					FText::AsNumber(HttpPort, &FNumberFormattingOptions::DefaultNoGrouping()));
			}
			else
			{
				Http.StateText = LOCTEXT("Listening", "Listening");
				const FText Port = PortAndReach(HttpPort, HttpBindAddress(HttpPort));
				if (Seen.HttpRequests == 0)
				{
					Http.State = EState::Idle;
					Http.Detail = FText::Format(LOCTEXT("HttpNoRequests", "{0}  ·  no requests yet"), Port);
				}
				else
				{
					const double Since = Now - Seen.LastRequestTime;
					Http.State = Since < 10.0 ? EState::Active : EState::Idle;
					const FText From = Seen.LastRequestPeer.IsEmpty()
						? FText::GetEmpty()
						: FText::Format(LOCTEXT("HttpFrom", " from {0}"), FText::FromString(Seen.LastRequestPeer));
					Http.Detail = FText::Format(
						LOCTEXT("HttpRequests", "{0}  ·  {1} {1}|plural(one=request,other=requests)\nLast {2} ago: {3} {4}{5}"),
						Port, Seen.HttpRequests, Age(Since), FText::FromString(Seen.LastRequestVerb),
						FText::FromString(Seen.LastRequestPath), From);
				}
			}

			// WebSocket
			const FText SocketPort = FText::AsNumber(WebSocketPort, &FNumberFormattingOptions::DefaultNoGrouping());
			if (!RC->IsWebSocketServerRunning())
			{
				Socket.State = EState::Error;
				Socket.StateText = LOCTEXT("NotListening", "Not listening");
				Socket.Detail = FText::Format(LOCTEXT("SocketDown", "Port {0} is not served. Another program may hold it: LogRemoteControl in the log says why."), SocketPort);
			}
			else
			{
				Socket.StateText = LOCTEXT("Listening", "Listening");
				const FText Reach = PortAndReach(WebSocketPort, WebSocketBindAddress());
				Socket.State = Seen.WebSocketClients > 0 ? EState::Active : EState::Idle;
				const FText Connected = Seen.WebSocketClients > 0
					? FText::Format(LOCTEXT("SocketConnected", "{0} connected"), Clients(Seen.WebSocketClients))
					: LOCTEXT("SocketNone", "no client connected");
				Socket.Detail = Seen.WebSocketConnections > Seen.WebSocketClients
					? FText::Format(LOCTEXT("SocketDetailEver", "{0}  ·  {1} ({2} since start)"), Reach, Connected, FText::AsNumber(Seen.WebSocketConnections))
					: FText::Format(LOCTEXT("SocketDetail", "{0}  ·  {1}"), Reach, Connected);
			}
		}

		void DescribeStream(TArray<FRow>& Rows, const UObject* WorldContextObject, double Now)
		{
			FRow& Row = Rows.AddDefaulted_GetRef();
			Row.Title = LOCTEXT("StreamTitle", "Streaming (RMSS)");

			const UWorld*			  World = GEngine ? GEngine->GetWorldFromContextObject(WorldContextObject, EGetWorldErrorMode::ReturnNull) : nullptr;
			const UGameInstance*	  GameInstance = World ? World->GetGameInstance() : nullptr;
			URammsStreamingSubsystem* Streaming = GameInstance ? GameInstance->GetSubsystem<URammsStreamingSubsystem>() : nullptr;
			if (!Streaming)
			{
				Row.State = EState::Off;
				Row.StateText = LOCTEXT("NotAvailable", "Not available");
				Row.Detail = LOCTEXT("NoStreaming", "No game is running, so there is no stream server to look at.");
				return;
			}

			if (!Streaming->IsServerRunning())
			{
				const FString Error = Streaming->GetLastServerError();
				if (!Error.IsEmpty())
				{
					Row.State = EState::Error;
					Row.StateText = LOCTEXT("Failed", "Failed");
					// The server's own words ("could not listen on port 30030 (is another program using it?)"), as a sentence.
					FString Sentence = Error;
					Sentence[0] = FChar::ToUpper(Sentence[0]);
					Row.Detail = FText::FromString(Sentence);
				}
				else
				{
					Row.State = EState::Off;
					Row.StateText = LOCTEXT("NotRunning", "Not running");
					Row.Detail = LOCTEXT("StreamNotStarted", "The stream server has not been started in this level (an RammsStreamReceiver with Start Server starts it).");
				}
				return;
			}

			FStreamSampler& S = Sampler();
			if (S.Subsystem.Get() != Streaming || S.Frames < 0)
			{
				S.Sample(Streaming, Now); // this world's server, from now on
			}
			const FRammsStreamStats Stats = Streaming->GetStreamStats();
			const int32				Connected = Streaming->GetConnectionCount();
			const FText				Port = FText::AsNumber(Streaming->GetServerPort(), &FNumberFormattingOptions::DefaultNoGrouping());
			const FText				Total = FText::AsNumber(Stats.FramesReceived);
			// Half-second samples: a stream of at least a frame every two seconds or so reads as arriving.
			const bool bReceiving = S.LastNewFrame > 0.0 && Now - S.LastNewFrame < 2.5;

			FText Frames;
			if (bReceiving)
			{
				FNumberFormattingOptions OneDecimal;
				OneDecimal.SetMinimumFractionalDigits(1).SetMaximumFractionalDigits(1);
				Frames = FText::Format(LOCTEXT("StreamRate", "{0} frames/s, {1} in all"), FText::AsNumber(S.Rate, &OneDecimal), Total);
			}
			else if (S.LastNewFrame > 0.0)
			{
				Frames = FText::Format(LOCTEXT("StreamQuiet", "no new frames for {0} ({1} in all)"), Age(Now - S.LastNewFrame), Total);
			}
			else if (Stats.FramesReceived == 0)
			{
				Frames = LOCTEXT("StreamNoFrames", "no frames received yet");
			}
			else
			{
				Frames = FText::Format(LOCTEXT("StreamQuietSince", "no new frames in {0} ({1} in all)"), Age(Now - S.Since), Total);
			}

			if (Connected == 0)
			{
				Row.State = EState::Idle;
				Row.StateText = LOCTEXT("Listening", "Listening");
				Row.Detail = Stats.FramesReceived > 0
					? FText::Format(LOCTEXT("StreamNoClientBefore", "Port {0}  ·  no client connected\n{1}"), Port, Frames)
					: FText::Format(LOCTEXT("StreamNoClient", "Port {0}  ·  no client connected"), Port);
				return;
			}
			Row.State = bReceiving ? EState::Active : EState::Idle;
			Row.StateText = bReceiving ? LOCTEXT("Receiving", "Receiving") : LOCTEXT("Connected", "Connected");
			Row.Detail = FText::Format(LOCTEXT("StreamDetail", "Port {0}  ·  {1}\n{2}"), Port, Clients(Connected), Frames);
		}

		// ── The UI streamer (rammpui-stream.sh) ─────────────────────────────────────────────

		TAutoConsoleVariable<int32> CVarUIStreamPort(
			TEXT("ramms.UIStream.Port"),
			8080,
			TEXT("The port rammpui-stream.sh serves on (its --port): where Settings > Connections asks it for its viewers."));

		/**
		 * The last answer from the streamer's /status. Asked at most once a second, and only while
		 * something calls Describe (the settings panel while it is open, or ramms.Connections): the
		 * request and its answer are on the game thread.
		 */
		struct FUIStreamPoll
		{
			int32			Port = 0;
			bool			bAsking = false;
			double			AskedAt = -1.0e9;
			double			AnsweredAt = 0.0; // 0: no answer yet
			EUIStreamProbe	Probe = EUIStreamProbe::Unknown;
			FUIStreamStatus Status;
			/** The request in flight, so Shutdown can unbind and cancel it: its callback is this module's code. */
			TSharedPtr<IHttpRequest, ESPMode::ThreadSafe> Request;
		};

		FUIStreamPoll& UIStreamPoll()
		{
			static FUIStreamPoll Instance;
			return Instance;
		}

		void OnUIStreamAnswer(FHttpRequestPtr, FHttpResponsePtr Response, bool bConnected, int32 Port)
		{
			FUIStreamPoll& P = UIStreamPoll();
			P.bAsking = false;
			P.Request.Reset();
			if (Port != P.Port)
			{
				return; // asked of a port no longer looked at
			}
			P.AnsweredAt = FPlatformTime::Seconds();
			if (!bConnected || !Response.IsValid())
			{
				P.Probe = EUIStreamProbe::NotRunning;
				return;
			}
			FUIStreamStatus Status;
			P.Probe = ClassifyUIStreamAnswer(Response->GetResponseCode(), Response->GetContentAsString(),
				Response->GetHeader(TEXT("Content-Security-Policy")), Status);
			if (P.Probe == EUIStreamProbe::Running)
			{
				P.Status = MoveTemp(Status);
			}
		}

		void AskUIStream(double Now)
		{
			FUIStreamPoll& P = UIStreamPoll();
			const int32	   Port = FMath::Clamp(CVarUIStreamPort.GetValueOnGameThread(), 1, 65535);
			if (Port != P.Port)
			{
				P.Port = Port;
				P.Probe = EUIStreamProbe::Unknown;
				P.AnsweredAt = 0.0;
			}
			if (P.bAsking || Now - P.AskedAt < 1.0)
			{
				return;
			}
			const TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Request = FHttpModule::Get().CreateRequest();
			Request->SetURL(FString::Printf(TEXT("http://127.0.0.1:%d/status"), Port));
			Request->SetVerb(TEXT("GET"));
			Request->SetTimeout(2.0f);
			Request->OnProcessRequestComplete().BindStatic(&OnUIStreamAnswer, Port);
			P.bAsking = true;
			P.AskedAt = Now;
			P.Request = Request;
			if (!Request->ProcessRequest())
			{
				P.bAsking = false;
				P.Request.Reset();
				P.Probe = EUIStreamProbe::NotRunning;
				P.AnsweredAt = Now;
			}
		}

		/**
		 * This device's IPv4 addresses other than loopback and link-local, for the address to open: all
		 * of them, as the IP address row above shows them, since the one phones can reach is not
		 * necessarily the first (a Docker bridge's can come before the LAN's).
		 */
		TArray<FString> LanAddresses()
		{
			TArray<FString> Found;
			if (ISocketSubsystem* Sockets = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM))
			{
				TArray<TSharedPtr<FInternetAddr>> Addresses;
				if (Sockets->GetLocalAdapterAddresses(Addresses))
				{
					for (const TSharedPtr<FInternetAddr>& Address : Addresses)
					{
						if (!Address.IsValid() || Address->GetProtocolType() != FNetworkProtocolTypes::IPv4)
						{
							continue;
						}
						const FString Text = Address->ToString(false);
						if (!Text.StartsWith(TEXT("127.")) && !Text.StartsWith(TEXT("169.254.")) && !Text.Equals(TEXT("0.0.0.0")))
						{
							Found.AddUnique(Text);
						}
					}
				}
			}
			return Found;
		}

		void DescribeUIStreamNow(TArray<FRow>& Rows, double Now)
		{
			AskUIStream(Now);
			const FUIStreamPoll& P = UIStreamPoll();
			// An answer from before a long gap (the panel closed meanwhile) says nothing about now.
			const bool			 bFresh = P.AnsweredAt > 0.0 && Now - P.AnsweredAt <= 5.0;
			Rows.Add(DescribeUIStream(bFresh ? P.Probe : EUIStreamProbe::Unknown, P.Status, P.Port, LanAddresses()));
		}

		const TCHAR* StateWord(EState State)
		{
			switch (State)
			{
				case EState::Active:
					return TEXT("active");
				case EState::Idle:
					return TEXT("idle");
				case EState::Error:
					return TEXT("ERROR");
				default:
					return TEXT("off");
			}
		}

		/** For a device reached over SSH or a log: the same rows the settings panel shows. */
		FAutoConsoleCommandWithWorldAndArgs ConnectionsCommand(
			TEXT("ramms.Connections"),
			TEXT("Log the state of the Remote Control HTTP and WebSocket servers, the RMSS stream server and the UI streamer (run it twice: the UI streamer's row is its answer to the first)."),
			FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>&, UWorld* World) {
				for (const FRow& Row : Describe(World))
				{
					const FString Detail = Row.Detail.ToString().Replace(TEXT("\n"), TEXT("; "));
					UE_LOG(LogRammsConnections, Display, TEXT("%s: %s (%s). %s"), *Row.Title.ToString(), *Row.StateText.ToString(), StateWord(Row.State), *Detail);
				}
			}));
	} // namespace

	void Startup()
	{
		// After every module of the engine's Default phase has started, WebRemoteControl among them.
		// (A module loaded once the engine is already up binds at the first Describe instead.)
		FRemoteControlCounts& C = Counts();
		C.PostEngineInit = FCoreDelegates::GetOnPostEngineInit().AddStatic(&Bind);
		Sampler().Ticker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateStatic(&TickSampler), 0.5f);
	}

	void Shutdown()
	{
		FRemoteControlCounts& C = Counts();
		FCoreDelegates::GetOnPostEngineInit().Remove(C.PostEngineInit);
		FTSTicker::RemoveTicker(Sampler().Ticker);
		Sampler().Subsystem.Reset();
		// A /status request still in flight would call back into this module after it is gone.
		FUIStreamPoll& P = UIStreamPoll();
		if (P.Request.IsValid())
		{
			P.Request->OnProcessRequestComplete().Unbind();
			P.Request->CancelRequest();
			P.Request.Reset();
		}
		P.bAsking = false;
		if (!C.bBound)
		{
			return;
		}
		C.bBound = false;
		if (IWebRemoteControlModule* RC = RemoteControl())
		{
			RC->UnregisterRequestPreprocessor(C.Preprocessor);
			RC->OnWebSocketConnectionOpened().Remove(C.SocketOpened);
			RC->OnWebSocketConnectionClosed().Remove(C.SocketClosed);
			RC->OnHttpServerStarted().Remove(C.HttpStarted);
			RC->OnWebSocketServerStarted().Remove(C.WebSocketStarted);
		}
	}

	TArray<FRow> Describe(const UObject* WorldContextObject)
	{
		Bind(); // in case the engine was already up when this module started (a module loaded late)
		const double Now = FPlatformTime::Seconds();
		TArray<FRow> Rows;
		DescribeRemoteControl(Rows, Now);
		DescribeStream(Rows, WorldContextObject, Now);
		DescribeUIStreamNow(Rows, Now);
		return Rows;
	}

	bool ParseUIStreamStatus(const FString& Json, FUIStreamStatus& Out)
	{
		TSharedPtr<FJsonObject>		   Root;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Json);
		if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
		{
			return false;
		}
		int32								  Version = 0;
		const TArray<TSharedPtr<FJsonValue>>* Viewers = nullptr;
		if (!Root->TryGetNumberField(TEXT("version"), Version) || Version < 1 || !Root->TryGetArrayField(TEXT("viewers"), Viewers))
		{
			return false;
		}
		Out = FUIStreamStatus();
		Root->TryGetNumberField(TEXT("port"), Out.Port);
		Root->TryGetStringField(TEXT("encoder"), Out.Encoder);
		Root->TryGetBoolField(TEXT("hardware_encoder"), Out.bHardwareEncoder);
		Root->TryGetNumberField(TEXT("width"), Out.Width);
		Root->TryGetNumberField(TEXT("height"), Out.Height);
		Root->TryGetNumberField(TEXT("fps"), Out.Fps);
		Root->TryGetBoolField(TEXT("streaming"), Out.bStreaming);
		Root->TryGetBoolField(TEXT("control_allowed"), Out.bControlAllowed);
		Root->TryGetBoolField(TEXT("key_required"), Out.bKeyRequired);
		Root->TryGetNumberField(TEXT("max_viewers"), Out.MaxViewers);
		for (const TSharedPtr<FJsonValue>& Value : *Viewers)
		{
			const TSharedPtr<FJsonObject>* Object = nullptr;
			if (!Value.IsValid() || !Value->TryGetObject(Object) || !Object || !Object->IsValid())
			{
				continue;
			}
			FUIStreamViewer& Viewer = Out.Viewers.AddDefaulted_GetRef();
			(*Object)->TryGetStringField(TEXT("address"), Viewer.Address);
			(*Object)->TryGetBoolField(TEXT("connected"), Viewer.bConnected);
			(*Object)->TryGetBoolField(TEXT("controlling"), Viewer.bControlling);
			(*Object)->TryGetNumberField(TEXT("seconds"), Viewer.Seconds);
			Viewer.Address.RemoveFromStart(TEXT("::ffff:")); // an IPv4 viewer reaching an IPv6 socket
		}
		return true;
	}

	EUIStreamProbe ClassifyUIStreamAnswer(int32 Code, const FString& Body, const FString& ContentSecurityPolicy, FUIStreamStatus& OutStatus)
	{
		if (Code == 200 && ParseUIStreamStatus(Body, OutStatus))
		{
			return EUIStreamProbe::Running;
		}
		// rammpui-stream.sh sends every answer with this policy, and these exact texts before it had
		// /status; another program's 404 or 403 is not taken for one.
		const bool bStreamerPolicy = ContentSecurityPolicy.Contains(TEXT("frame-ancestors 'none'"));
		const bool bOldNotFound = Code == 404 && Body.TrimStartAndEnd() == TEXT("not found");
		const bool bOldNeedsKey = Code == 403 && Body.StartsWith(TEXT("This stream needs its key"));
		return bStreamerPolicy && (bOldNotFound || bOldNeedsKey) ? EUIStreamProbe::NoStatus : EUIStreamProbe::BadAnswer;
	}

	FRow DescribeUIStream(EUIStreamProbe Probe, const FUIStreamStatus& Status, int32 Port, const TArray<FString>& DeviceAddresses)
	{
		FRow Row;
		Row.Title = LOCTEXT("UIStreamTitle", "UI stream (browsers)");
		const FText PortText = FText::AsNumber(Port, &FNumberFormattingOptions::DefaultNoGrouping());
		switch (Probe)
		{
			case EUIStreamProbe::Unknown:
				Row.State = EState::Off;
				Row.StateText = LOCTEXT("UIStreamChecking", "Checking");
				Row.Detail = FText::Format(LOCTEXT("UIStreamAsking", "Asking rammpui-stream.sh on port {0}..."), PortText);
				return Row;
			case EUIStreamProbe::NotRunning:
				Row.State = EState::Off;
				Row.StateText = LOCTEXT("NotRunning", "Not running");
#if PLATFORM_LINUX
				Row.Detail = FText::Format(LOCTEXT("UIStreamStartIt",
					"Nothing on port {0}. Start rammpui-stream.sh (or rammpui-x.sh with RAMMP_STREAM=1) to watch and control this screen from a browser on the network."), PortText);
#else
				Row.Detail = FText::Format(LOCTEXT("UIStreamJetsonOnly",
					"Nothing on port {0}. The UI streamer, rammpui-stream.sh, runs beside the app on the Jetson."), PortText);
#endif
				return Row;
			case EUIStreamProbe::NoStatus:
				Row.State = EState::Idle;
				Row.StateText = LOCTEXT("UIStreamRunning", "Running");
				Row.Detail = FText::Format(LOCTEXT("UIStreamOld", "Port {0}  ·  this rammpui-stream.sh is older and does not report its viewers"), PortText);
				return Row;
			case EUIStreamProbe::BadAnswer:
				Row.State = EState::Error;
				Row.StateText = LOCTEXT("UIStreamUnexpected", "Unexpected answer");
				Row.Detail = FText::Format(LOCTEXT("UIStreamNotOurs", "Port {0} answered, but not as rammpui-stream.sh does. Is another program using it?"), PortText);
				return Row;
			default:
				break;
		}

		// Running: where to open it, what it sends, and who is watching.
		const int32	  ShownPort = Status.Port > 0 ? Status.Port : Port;
		// One address to open for each of the device's addresses ("or" between them): which one a phone
		// reaches depends on the network it is on.
		TArray<FString> Urls;
		for (const FString& Address : DeviceAddresses)
		{
			Urls.Add(FString::Printf(TEXT("http://%s:%d/%s"), *Address, ShownPort, Status.bKeyRequired ? TEXT("?key=<its key>") : TEXT("")));
		}
		if (Urls.IsEmpty())
		{
			Urls.Add(FString::Printf(TEXT("http://<this device>:%d/%s"), ShownPort, Status.bKeyRequired ? TEXT("?key=<its key>") : TEXT("")));
		}
		const FText Open = FText::Format(LOCTEXT("UIStreamOpen", "Open {0}"), FText::FromString(FString::Join(Urls, TEXT(" or "))));
		FText Video = FText::Format(LOCTEXT("UIStreamVideo", "{0}x{1}, {2} fps, {3}"), FText::AsNumber(Status.Width, &FNumberFormattingOptions::DefaultNoGrouping()),
			FText::AsNumber(Status.Height, &FNumberFormattingOptions::DefaultNoGrouping()), FText::AsNumber(Status.Fps), FText::FromString(Status.Encoder));
		if (Status.bHardwareEncoder)
		{
			Video = FText::Format(LOCTEXT("UIStreamHardware", "{0} (hardware)"), Video);
		}
		if (!Status.bControlAllowed)
		{
			Video = FText::Format(LOCTEXT("UIStreamViewOnly", "{0}, view only"), Video);
		}

		if (Status.Viewers.IsEmpty())
		{
			Row.State = EState::Idle;
			Row.StateText = LOCTEXT("UIStreamReady", "Ready");
			Row.Detail = FText::Format(LOCTEXT("UIStreamNoViewers", "{0} on a phone, tablet or laptop on this network\nNo viewers  ·  {1}"), Open, Video);
			return Row;
		}

		int32		  Connected = 0;
		TArray<FText> Lines;
		Lines.Add(FText::Format(LOCTEXT("UIStreamViewers", "{0}  ·  {1} {1}|plural(one=viewer,other=viewers)"), Open, Status.Viewers.Num()));
		for (const FUIStreamViewer& Viewer : Status.Viewers)
		{
			Connected += Viewer.bConnected ? 1 : 0;
			const FText What = !Viewer.bConnected ? LOCTEXT("UIStreamViewerConnecting", "connecting")
				: Viewer.bControlling			  ? LOCTEXT("UIStreamViewerControl", "has control")
												  : LOCTEXT("UIStreamViewerWatching", "watching");
			Lines.Add(FText::Format(LOCTEXT("UIStreamViewer", "{0}: {1}, {2}"),
				FText::FromString(Viewer.Address.IsEmpty() ? FString(TEXT("?")) : Viewer.Address), What, Age(Viewer.Seconds)));
		}
		Lines.Add(Video);
		Row.State = Connected > 0 ? EState::Active : EState::Idle;
		Row.StateText = Connected > 0 ? LOCTEXT("UIStreamStreaming", "Streaming") : LOCTEXT("UIStreamConnecting", "Connecting");
		Row.Detail = FText::Join(FText::FromString(TEXT("\n")), Lines);
		return Row;
	}
} // namespace RammsConnectionStatus

#undef LOCTEXT_NAMESPACE
