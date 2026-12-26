# Nino

An English voice assistant for Linux Mint and other modern x86-64 Linux desktops. Click **Talk**, say “Set the volume to thirty-five percent,” then pause. Nino changes the output, reads it back and speaks the result. You can also type a command or ask a question.

[Download the latest release](https://github.com/The-Specter-X/nino-assistant/releases/latest) · [Model and runtime licenses](THIRD_PARTY.md)

## Try it on Linux Mint

Choose one package. Both run the same C17 application with a GTK 3 window and a native Wayland backend. Use your normal desktop account.

**Debian package** — open a terminal in the download folder and run

```sh
sudo apt install ./nino-assistant_0.1.0_amd64.deb
nino-assistant
```

**AppImage** — for a portable trial, open a terminal in the download folder and run

```sh
chmod +x Nino-0.1.0-x86_64.AppImage
./Nino-0.1.0-x86_64.AppImage
```

If FUSE is unavailable, launch with `APPIMAGE_EXTRACT_AND_RUN=1 ./Nino-0.1.0-x86_64.AppImage`. The AppImage bundles the inference libraries. It uses the host's recent glibc (2.38+), libstdc++, OpenMP, GTK 3, libcurl, PulseAudio client libraries, CA certificates, tar, bzip2 and Vulkan loader/driver. On a minimal desktop, install `pulseaudio-utils` for `pactl`. PipeWire with its PulseAudio compatibility service works. External display control also needs `ddcutil`.

### First launch

1. Select **Download models**. Nino fetches about 981 MB from GitHub and Hugging Face, checks each SHA-256 digest and unpacks only the required files. Allow about 1.3 GB of free user storage. Retry a failed download to reuse completed components. Typed desktop commands work before setup.
2. Click **Talk** or press **Ctrl+Space** while the window has focus. Wait for **Listening**, speak, then pause or click **Finish**. The microphone closes before recognition and playback. Each recording lasts at most 20 seconds. **Esc** stops the current operation. An action already applied stays applied.
3. Use the speaker button to toggle spoken replies. Open **Preferences** for permissions. **New conversation** clears the transcript, recent chat context and pending file selection.

### Local models

| Task | Model | Runs on |
| --- | --- | --- |
| Speech recognition | Whisper Tiny.en INT8 | CPU via sherpa-onnx |
| Speech synthesis | Kokoro 82M v1.0 INT8, Heart (`af_heart`, US English) | CPU via sherpa-onnx |
| Chat | LiquidAI LFM2.5-1.2B-Instruct Q4_K_M | One discrete Vulkan GPU via llama.cpp |

The first chat request starts a private worker connected by pipes. It keeps LFM loaded until exit, model removal or a worker reset. It requests all layers, including input embeddings and output weights, on one GPU. It checks the layer count and device buffer sizes, disables the Vulkan system-memory fallback and fails if full placement cannot be verified. The CPU still handles tokenization, sampling, application logic and speech. Leave headroom for the 4,096-token context and GPU workspace beyond the roughly 695 MiB of weights.

On an NVIDIA laptop, use the distribution's NVIDIA driver with Vulkan support. No separate CUDA toolkit or model server is required. Integrated and software Vulkan devices are excluded. If chat cannot start, the desktop commands and speech still work.

## Things to say

| Example | Behavior |
| --- | --- |
| “What's using the most memory?” | Available system memory and the largest group by resident size |
| “CPU usage for firefox” | Samples processes with that Linux process name. 100% is one logical core. |
| “Set volume to thirty percent” · “Lower volume by 10%” | Absolute setting or change in percentage points, limited to 0–100% |
| “Mute” · “Unmute” | Changes the default audio sink |
| “Set screen brightness to 60%” | Uses the system backlight through logind or brightnessctl. The minimum target is 5%. |
| “Monitor brightness” · “Set monitor brightness to 70%” | Reads or sets DDC/CI display 1, subject to I²C permissions and monitor support |
| “Open notes dot txt from Documents” · “Close file” | Opens or closes a read-only Nino preview |
| “Copy report.pdf to Downloads” | Copies without overwriting |
| “Cut notes.txt from Documents” then “Paste into Desktop” | Holds a file selection in Nino until you confirm the move |
| “Delete draft.txt” | Requests confirmation to send it to the desktop Trash |
| “What time is it?” · “Help” | Local clock or examples |
| “What is a Linux cgroup?” | Local LFM chat |

### Limits and privacy

* A fixed C parser handles desktop actions. Other questions go to chat. Model output never becomes a shell command or a file operation. Chat has three recent turns of context and can make mistakes. It cannot see live desktop state. Use the commands above for measurements.
* Preferences can allow, ask or deny reports, sound, brightness and document access. File changes support ask or deny. Confirmation uses a dialog with the exact path. Only direct, non-hidden regular files in the XDG Documents, Downloads and Desktop directories are considered. No recursive search or symbolic links. Ambiguous names need a folder or extension. Copy and cut use Nino's own selection. Moves work within a filesystem. If Trash is unavailable, deletion stops.
* The preview supports UTF-8 text up to 1 MiB. PDF, PNG, JPEG and WebP files open in the registered desktop viewer. Close those in the viewer. Nino never kills another application to close a document.
* CPU and memory figures group visible Linux process names. Different subprocess names may appear separately. Summed resident memory can double-count shared pages. Brightness control requires a supported, accessible device.
* Inference is offline. Nino has no vision, screen capture, browser automation, input injection, global hotkey service or wake word. The desktop APIs do not need a screen-sharing portal. Nino does not save audio or chat history. External document viewers have their own behavior.

## Diagnostics and removal

```sh
nino-assistant --doctor
nino-assistant --check-speech
nino-assistant --check-gpu
nino-assistant --ask "What is using the most memory?"
```

Use the AppImage path in place of `nino-assistant` if you chose that format. The speech test passes a synthesized sentence into Whisper without a microphone. The GPU check loads the model and generates an answer. Look for **17/17 layers** and a Vulkan model buffer. Use `nvidia-smi` while the desktop app is chatting to inspect consumption on NVIDIA hardware. CLI requests are limited to questions and allowed read-only reports.

**Remove downloaded models** in Preferences before uninstalling, or run `nino-assistant --remove-models`. Both formats share these files. Close other instances first. Remove the Debian package with `sudo apt remove nino-assistant` or delete the AppImage. If you saved preferences and want to discard them too, delete only `~/.config/nino-assistant/settings.ini`. Nino creates no startup service.

| Data | Default path |
| --- | --- |
| Shared models | `~/.local/share/nino-assistant/models/` |
| Saved preferences | `~/.config/nino-assistant/settings.ini` |

Custom XDG data and config locations are respected.

## Build from source

On a current Debian or Ubuntu-based desktop with an x86-64 CPU, run

```sh
sudo apt install build-essential pkg-config libgtk-3-dev libpulse-dev libcurl4-openssl-dev curl ca-certificates bzip2 squashfs-tools
make -j2
make check
make package
make check-packages
```

The build downloads and verifies pinned upstream native headers and libraries. It writes the binary to `build/nino-assistant` and both packages plus SHA-256 checksums to `dist/`. Use `build/nino-assistant --setup` to install the model data without the GUI. There is no Python runtime dependency.

The release workflow builds on version changes, tests the packages, runs the speech round trip and publishes the files to GitHub Releases. Physical GPU, microphone and display support depend on the target machine.
