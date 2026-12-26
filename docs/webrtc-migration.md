# HTTP / LiveKit integration

The client default is `transport=webrtc`; explicit `transport=tcp` preserves the old transport.
The selected mode is loaded before any control connection is opened.

## Runtime configuration

```ini
[Net]
transport=webrtc
gateway=https://video.onnotify.top
livekit=wss://video.onnotify.top
```

The complete `room-xxxxxxxx` ID is shown in the title and can be selected/copied. The numeric
`m_roomid` is only an active-room marker in WebRTC mode; it is never sent to the HTTP API.
The gateway and media adapter retain the actual room string.

`GatewayClient` implements account registration/login, JWT authorization, profile updates,
JPEG avatars, room creation/join/leave, and authorized WebSocket room chat. Requests have
bounded deadlines (8 seconds per login attempt, 4 seconds for health checks, 15 seconds
for other requests), reject redirects, and cancel stale authentication requests. A transient
login failure is retried once within the existing 20-second UI deadline. Tokens
and passwords are not persisted. A session-expiration response returns the user to login.
JWTs are never truncated into the old 33-byte TCP token field.

`RtcSession` uses the official native C++ SDK 1.13.0. The installer verifies the SDK archive.
Room and video publication run on a worker thread. An independent audio thread submits
PCM even during a blocking video publication. The session validates the WebSocket
endpoint and token before the UI enters the room.

The existing H.264 encoder feeds EncodedVideoSource. Repeated keyframe feedback is
coalesced into an IDR request. A resolution, frame rate or source change triggers
republication. Encoder rate changes keep the published desktop track's original ceiling.
The default quality mode maintains the configured rate. Smooth mode responds to sustained
congestion after about one second. Adaptive mode waits about 3.5 seconds and steps down
at most 50% at a time. Both recover gradually after about six seconds of improvement.

Outgoing video keeps one pending capture. Each incoming subscription can queue one
GUI delivery, replacing the image if a newer frame arrives. The stage receives full-size
frames. Visible thumbnails are downsampled from the borrowed BGRA buffer to at most
384 × 216 at roughly 15 fps. Hidden thumbnails skip that work. This saves application-side
copies while the SDK remains subscribed. Disconnecting the selected monitor stops both
desktop and system audio capture until the user selects a screen and resumes sharing.

Startup audio publication timeouts retry once with a fresh room connection. Video
publication timeouts allow three attempts with a 1.5-second backoff measured from the
end of the failed attempt. Frames enter the source only after successful publication.
Generation checks cancel stale startup retries after leaving or changing rooms.
Diagnostic events separate connection, audio publication and video publication phases.
The desktop status labels SDK-accepted frames as queued; actual network bytes/frames
remain separate in diagnostic statistics. The desktop watchdog waits for media readiness.

The microphone uses LiveKit audio processing on 10 ms blocks with echo cancellation,
noise suppression, automatic gain and a high-pass filter. The speaker reference comes
from the post-volume playback mix. The estimated delay is the requested 40 ms output
buffer. If processing fails, the original PCM is restored and filters are bypassed
until the audio source is replaced. WASAPI loopback is mixed in after voice processing.
The 48 kHz mono source feeds Opus. Playback uses a single output device and a bounded
100 ms queue per participant. Right-click a participant to change local playback gain.

LiveKit handles transient connection recovery and refreshes its room token; a final
unrecoverable media disconnect returns to the lobby instead of leaving a false connected UI.

## Server dependency

The gateway's HTTP logger must preserve `http.Hijacker` for WebSocket upgrades. The server
change in Audio-Video_Server-go fixes this and rechecks membership when sending/receiving
chat, omits sender echoes, and subscribes before returning the WebSocket handshake.
A normal API health check alone does not verify WebSocket or media support.

The existing HTTP gateway stores membership in Redis. A graceful leave removes it; a
client crash can leave membership until the configured room TTL. Native LiveKit presence
is used for the visible participant roster. Immediate Redis cleanup after process crashes
would require server-side LiveKit lifecycle reconciliation/webhooks.

## Validation

Native Linux build of the shared HTTP/RTC modules, C++ syntax checking of all changed UI,
control and audio sources, and two real SDK sessions against the deployed HTTPS/WSS domain.
The smoke test covers registration/login, profile, JPEG upload/fetch, bidirectional Unicode
chat, and a late subscriber decoding H.264 video and receiving Opus audio. It uses a small
synthetic IDR fixture, not real Windows desktop capture or a 4K performance benchmark.

Windows/MSVC release packaging and local network-recovery regression tests pass for 2.0.2.
The Windows H.264 smoke test verifies forced keyframes and late-join decoding with NVENC
at 2560×1440/60 fps. Real two-machine network interruption, server publication-timeout
fault injection, and 4K/60 fps/72 Mbps still require live validation.

Build on Windows with `packaging/build-release-msvc.ps1` using the version from `VERSION.txt`.
Run `tests/run-network-recovery.ps1` and `tests/run-h264-smoke.ps1 -RequireNvenc`
for local recovery/queue-counting and hardware keyframe regressions.
Run `tests/run-webrtc-integration.ps1` for native integration. It generates temporary users;
use its JSON report to clean only those accounts and their avatar metadata/files.

A previous deployed-domain run passed with 41 decoded 64×64 H.264 fixture frames and 164 decoded audio frames, including non-silent PCM. Temporary users/avatars/room data were removed afterwards.
