# Selene Game Streaming for webOS

Selene for webOS is a native LG webOS client for streaming games and desktops from Sunshine and other GameStream-compatible hosts. It shares the Moonlight GameStream protocol lineage of the Android client, with a webOS-native C, SDL2, and LVGL interface designed for TV remotes and controllers.

The webOS client is based on [Moonlight TV](https://github.com/mariotaku/moonlight-tv) (upstream revision `358227275e8aa6cc9dc31b309f329451ef2ebbf3`), whose C client and Moonlight common core are a closer fit for webOS than Selene's Android UI and Android-specific decoder integrations.

## Features

- Discover hosts on the local network or add one by address, pair with a PIN, browse available apps, and start or quit a stream.
- Stream using the host/TV-compatible video and audio codecs, with adjustable resolution, frame rate, bitrate, and stream options.
- Inspect network RTT, dropped frames, RTP arrival jitter, video receive bitrate, host latency, and decoder latency in the performance overlay.
- Navigate with the TV remote and connect up to four game controllers.
- Use a separate webOS application ID and settings file; Android pairings and preferences are not shared.

## Not yet ported from Android Selene

The webOS port does not include Selene's PyroWave Vulkan decoder: the Android implementation is a custom Vulkan renderer, while this client uses the SS4S/webOS decoder path and has no compatible PyroWave module or codec negotiation. Android touch controls and external/portrait display options also do not map directly to a TV remote/controller and webOS's single TV display.

Helios virtual-display creation, server commands, the synthetic test session used by automatic setup, and clipboard synchronization are also absent. They are Helios-specific extensions rather than standard GameStream behavior; clipboard sync additionally depends on Android's `ClipboardManager`, for which this native SDL/LVGL app has no integrated webOS service. Supporting these features needs the corresponding Helios API contract and a webOS clipboard integration.

## Build

Build on Linux with the webOS TV SDK and its Buildroot toolchain installed. The default toolchain path is `/opt/arm-webos-linux-gnueabi_sdk-buildroot/share/buildroot/toolchainfile.cmake`; override it with `TOOLCHAIN_FILE` when needed:

```sh
TOOLCHAIN_FILE=/path/to/toolchainfile.cmake bash scripts/webos/easy_build.sh
```

The script configures, builds, and packages an IPK under `dist/`. CMake, CPack, the SDK toolchain, and the webOS packaging tools are required. The third-party source dependencies used by the app are included in this checkout.

Install and launch the generated package with `ares-install` and `ares-launch`, or use webOS Dev Manager.

## Licensing and credits

This port retains the upstream GPLv3 license and third-party notices. See [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md) for source provenance and attribution.
