One Linux x86-64 build in two formats. Choose either the Debian package or the AppImage.

* On Linux Mint, install with `sudo apt install ./nino-assistant_0.1.0_amd64.deb` and launch **Nino**.
* For a portable trial, make the AppImage executable and launch it.
* Click **Download models** once (about 981 MB). Click **Talk** or use **Ctrl+Space** in the window. Try “Set the volume to thirty-five percent” or “What’s using the most memory?”

Whisper Tiny.en and Kokoro Heart run on the CPU. Chat loads LFM2.5 1.2B Instruct Q4_K_M onto a discrete Vulkan GPU. If full placement fails, chat stops. This first release has no vision or browser control.

See the [setup, permissions and removal guide](https://github.com/The-Specter-X/nino-assistant/blob/v0.1.0/README.md) and [model terms](https://github.com/The-Specter-X/nino-assistant/blob/v0.1.0/THIRD_PARTY.md).
