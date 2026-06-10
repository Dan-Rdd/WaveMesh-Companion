# WaveMesh Companion

`WaveMesh Companion` turns the Waveshare `ESP32-S3-Touch-LCD-4.3` into a dedicated touchscreen client for a separate MeshCore radio node.

This project is intentionally a `BLE companion`, not a direct LoRa host (I tried removing the TF card and use the SPI pins for direct rfm95w but had issues so stuck with ble). Your existing MeshCore node keeps the radio, contacts, and mesh state, while the Waveshare board provides the local UI.

## Architecture

- `MeshCore node`: existing radio device with LoRa + MeshCore + BLE companion service
- `Waveshare ESP32-S3 Touch LCD 4.3`: touchscreen UI client
- `Transport`: BLE companion protocol compatible with the MeshCore app/node workflow

## Features

- `800x480` LVGL touch UI
- BLE scanning, pairing, reconnect, and companion sync
- Initial sync of:
  - self/device info
  - contacts
  - channels
  - battery/storage state
- Public and direct-message chat UI
- On-screen keyboard for message entry and settings edits
- Chat history persistence
- Contact search
- Radio region preset selection
- Self advert actions:
  - `Zero hop advert`
  - `Flood routed advert`

## Current UI Notes

- The board is meant to replace routine phone usage for MeshCore interaction.
- The contact picker is intentionally capped per render pass for stability on large datasets.
- Unsupported glyphs are currently sanitized instead of rendered as emoji. A dedicated LVGL font asset can be added later for broader symbol coverage.

## Project Layout

- `src/main.cpp` - app bootstrap and runtime wiring
- `src/ui.cpp` - LVGL screens, chat views, settings, and touch interactions
- `src/ui.h` - UI types and callbacks
- `src/mesh_service.cpp` - BLE companion transport and MeshCore protocol handling
- `src/mesh_service.h` - MeshCore data model and service interface
- `src/board_config.h` - board-specific defaults
- `boards/` - PlatformIO board definitions
- `MeshCore-main/` - bundled MeshCore reference tree used during development

## Build

This project uses `PlatformIO`.

```powershell
pio run
```

To flash:

```powershell
pio run -t upload
```

## Hardware

Target board:

- `Waveshare ESP32-S3 Touch LCD 4.3`

Expected runtime setup:

- MeshCore radio node powered separately
- BLE companion service enabled on that node
- Waveshare board connects to the node over BLE

## Known Limitations

- Some advanced MeshCore behaviors still depend on the companion protocol exposed by the node.
- Contact-heavy screens are deliberately conservative to avoid LVGL memory spikes.
- Emoji/symbol coverage is not complete yet.

## Status

This repo contains the working BLE companion firmware base that was validated on hardware during development. It is intended to be a practical starting point for continued UI polish and MeshCore feature work.
