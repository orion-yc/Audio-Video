Audio-Video for Windows x64
===========================

Installation
------------
On Windows 10 or 11, run the Setup executable and follow the prompts.
Installation is per user. Upgrading preserves an existing config.ini.
Windows may display an unknown-publisher warning for unsigned builds.

For the portable edition, extract the complete ZIP into a new folder, then
run Audio-Video.exe. Copy your previous config.ini if you customized it.
Keep the DLLs, plugins, cascade files and license files with the application.

Updates
-------
Open Settings to see your version or check for updates. By default, the app
checks this project's stable GitHub Releases once a day after sign-in.
Clear the daily check box to use manual checks only. Downloading requires a
click. The client checks file size and SHA-256 before offering to launch an
installer or opening the download folder for a portable ZIP. Joining a room
cancels an active download.

Connection
----------
The client reads config.ini next to Audio-Video.exe. The defaults are:

[Net]
transport=webrtc
gateway=https://video.onnotify.top
livekit=wss://video.onnotify.top

Sign in to create a room, browse current rooms or paste the complete room ID
(such as room-xxxxxxxx). On gateways supporting GET /v1/rooms, all signed-in
users can see room IDs, occupancy and capacity. Select Join to enter. The
directory refreshes every 15 seconds while open and shows up to 50 rooms per page.
Allow desktop apps to access the camera and microphone in Windows privacy
settings. Headphones help avoid echo when sharing system audio.

For a legacy TCP server, set transport=tcp and supply host and port in [Net].
The default WebRTC mode uses HTTPS, WSS and LiveKit.

Meeting controls
----------------
In WebRTC rooms, right-click a participant to adjust local playback volume.
Click the latency badge for send rate, packet loss, jitter and sharing modes.
Quality is the default. Smooth and Adaptive lower bitrate when congestion
persists. Disconnecting the selected display stops sharing and system audio.
Select a display and start sharing again to resume.

Video and support
-----------------
The client tries NVIDIA NVENC and Windows hardware encoding before falling
back to OpenH264 software encoding. See THIRD_PARTY_NOTICES.txt and the
THIRD_PARTY_LICENSES directory for dependency details.

Include your package version and Windows version in any problem report.
Diagnostics are stored in %APPDATA%\Audio-Video\diagnostics.
