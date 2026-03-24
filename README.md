# AKSYN – Real-Time Low-Latency Audio Streaming

A C++17 system that streams microphone audio over a LAN in real time,  
targeting end-to-end latency **under 100 ms** — airport-PA-style.

---

## Architecture

```
Node A (Sender)                     Node B (Receiver)
┌─────────────────┐    UDP/9000     ┌──────────────────────┐
│ Microphone      │ ─────────────→  │ UDP Receiver thread  │
│ PortAudio       │  PCM packets    │ Jitter Buffer        │
│ AudioCapture    │                 │ AudioPlayback        │
│ FrameQueue      │                 │ WAV Writer           │
│ UdpSender       │                 │ HTTP server :8080    │
└─────────────────┘                 └──────────────────────┘
                                              │
                                     http://localhost:8080
                                              │
                                    ┌─────────────────────┐
                                    │   Browser Dashboard  │
                                    │  (HTML + JS + CSS)   │
                                    └─────────────────────┘
```

---

## Packet Format (17-byte header + PCM payload)

| Field           | Type     | Size | Description                  |
|-----------------|----------|------|------------------------------|
| sequence_number | uint16   | 2 B  | Monotonic counter            |
| timestamp       | uint64   | 8 B  | Capture time (µs)            |
| sample_rate     | uint32   | 4 B  | e.g. 44100                   |
| channels        | uint8    | 1 B  | 1 = mono                     |
| payload_size    | uint16   | 2 B  | Byte count of PCM data       |
| audio_data      | int16[]  | N B  | Raw PCM samples              |

---

## Delay Model

| Stage           | Estimated Delay |
|-----------------|-----------------|
| Capture         | ~5 ms           |
| Processing      | ~2 ms           |
| Network (LAN)   | ~10–20 ms       |
| Jitter buffer   | ~20–40 ms       |
| Playback        | ~10 ms          |
| **Total**       | **~50–80 ms**   |

---

## Prerequisites

| Tool            | Version   | Notes                                     |
|-----------------|-----------|-------------------------------------------|
| Visual Studio   | 2022      | **Use MSVC, not MinGW** (Device Guard)    |
| CMake           | ≥ 3.20    | https://cmake.org/download/               |
| vcpkg           | latest    | https://github.com/microsoft/vcpkg        |
| PortAudio       | stable    | `vcpkg install portaudio:x64-windows`     |

> **Device Guard note:** If your machine has Windows Defender Application  
> Control (WDAC) / Device Guard enabled, executables built with **MinGW**  
> (GCC on Windows) are typically blocked because they are unsigned.  
> Building with **MSVC via Visual Studio** produces binaries signed with  
> your local developer certificate and is trusted on the build machine.  
> If you still see a block, run the executable from an **Administrator**  
> command prompt, or place it in `C:\Program Files\AKSYN\` and add an  
> exception in your WDAC policy.

---

## Build Instructions (Windows – MSVC)

### Step 1 — Install vcpkg and PortAudio

```powershell
# Clone vcpkg (once)
git clone https://github.com/microsoft/vcpkg.git C:\vcpkg
C:\vcpkg\bootstrap-vcpkg.bat

# Install PortAudio for 64-bit Windows
C:\vcpkg\vcpkg.exe install portaudio:x64-windows
```

### Step 2 — Configure with CMake (MSVC)

```powershell
cd d:\aksyn2\audio_stream
mkdir build
cd build

cmake .. `
  -G "Visual Studio 17 2022" `
  -A x64 `
  -DCMAKE_TOOLCHAIN_FILE=C:/vcpkg/scripts/buildsystems/vcpkg.cmake `
  -DCMAKE_BUILD_TYPE=Release
```

### Step 3 — Build

```powershell
cmake --build . --config Release
```

Binaries are placed in `build\bin\Release\`:
- `sender.exe`
- `receiver.exe`
- `frontend\` (auto-copied)

---

## Running the System

### Node B — Start the Receiver first

```powershell
cd build\bin\Release
.\receiver.exe 9000
```

Open **http://localhost:8080** in a browser — the dashboard appears.

### Node A — Start the Sender

```powershell
# Replace 192.168.1.x with the IP of Node B
.\sender.exe 192.168.1.x 9000
```

For a **same-machine loopback test**:

```powershell
.\sender.exe 127.0.0.1 9000
```

---

## Output Files (written to the receiver's CWD)

| File                | Description                              |
|---------------------|------------------------------------------|
| `received_audio.wav`| All received PCM saved as WAV            |
| `packet_log.csv`    | Per-packet: seq, timestamps, delay, drop |

### CSV columns

```
seq_num, send_time_us, recv_time_us, delay_ms, dropped
```

---

## Audio Configuration

| Parameter    | Value              |
|--------------|--------------------|
| Sample rate  | 44 100 Hz          |
| Channels     | 1 (mono)           |
| Bit depth    | 16-bit PCM         |
| Frame size   | 220 samples (~5 ms)|
| Max delay    | 100 ms (hard drop) |

---

## Jitter Buffer

- Default depth: **3 frames** (~15 ms)
- Range: 2 – 10 frames (adaptive)
- Enlarges when `EMA_jitter > 5 ms` per step
- Shrinks back as jitter stabilises
- Missing frames → **silence insertion** (no crash/glitch)

---

## Project Structure

```
audio_stream/
├── common/
│   ├── Packet.h / .cpp      ← Packet struct + serialisation
│   └── Logger.h / .cpp      ← Thread-safe CSV logger
├── utils/
│   ├── time_utils.h / .cpp  ← High-resolution timestamps
│   └── resampler.h / .cpp   ← Linear-interpolation resampler
├── sender/
│   ├── audio_capture.h/.cpp ← PortAudio mic capture
│   ├── udp_sender.h/.cpp    ← Winsock2 UDP send
│   └── sender.cpp           ← Sender main
├── receiver/
│   ├── jitter_buffer.h/.cpp ← Adaptive jitter buffer
│   ├── audio_playback.h/.cpp← PortAudio output
│   ├── udp_receiver.h/.cpp  ← Winsock2 UDP receive
│   └── receiver.cpp         ← Receiver main + HTTP server
├── frontend/
│   ├── index.html           ← Dashboard UI
│   ├── app.js               ← Stats polling + sparkline
│   └── style.css            ← Dark theme
└── CMakeLists.txt
```

---

## Troubleshooting

| Symptom | Solution |
|---------|----------|
| `portaudio.h not found` | Run `vcpkg install portaudio:x64-windows` and pass `-DCMAKE_TOOLCHAIN_FILE` |
| Executable blocked by Device Guard | Build with MSVC (not MinGW); run as Administrator if needed |
| No audio input device | Check Windows Sound settings → Recording devices |
| High delay / packet loss | Reduce WiFi interference; use wired Ethernet |
| Dashboard shows "Receiver not detected" | Start `receiver.exe` before opening the browser |
| Loopback echo | Disable Windows "Listen to this device" in microphone properties |
