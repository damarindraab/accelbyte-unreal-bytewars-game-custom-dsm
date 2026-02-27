# Byte Wars - Custom DS Provider Demonstration

This repository now includes a dedicated-server provider demonstration that shows how to switch between:

1. `AMS` mode (OSS-driven)
2. `Custom` mode (custom DS provider flow example)

The old project README is preserved at `README_BW.md`.

## Purpose

This change is meant to help developers understand how to integrate a DS provider other than AMS, while still using AMS endpoints as the concrete example implementation.

## Main Classes

- `UMultiplayerDSEssentialsSubsystemAMS`
- `UMultiplayerDSEssentialsSubsystemCustom`
- `UMultiplayerDSEssentialsSubsystemBase`

Key source path:

- `Source/AccelByteWars/TutorialModules/Play/MultiplayerDSEssentials/`

## Mode Selection

The DS subsystem mode can be selected in two ways.

### 1. Explicit mode (recommended)

Use command line:

```bash
-ServerSubsystemMode=AMS
```

or

```bash
-ServerSubsystemMode=Custom
```

This is the highest-priority selector and forces one mode to be active.

### 2. Legacy boolean selector

If `-ServerSubsystemMode` is not provided, fallback uses `bServerUseAMS` from command line or config:

- `-bServerUseAMS=true` -> AMS mode
- `-bServerUseAMS=false` -> Custom mode

Config section:

```ini
[/ByteWars/TutorialModule.DSEssentials]
bServerUseAMS=true
```

## Running the Dedicated Server

### Custom mode (DS provider example)

```bash
AccelByteWarsServer.exe -server -log -ServerSubsystemMode=Custom -dsid=<YOUR_DSID> -watchdog_url=ws://<WATCHDOG_HOST>:<PORT>/watchdog
```

### AMS mode (OSS wrapper)

```bash
AccelByteWarsServer.exe -server -log -ServerSubsystemMode=AMS -dsid=<YOUR_DSID> -watchdog_url=ws://<WATCHDOG_HOST>:<PORT>/watchdog
```

## What Custom Mode Demonstrates

Custom mode separates AMS and DSHub operations (see pragma regions in `MultiplayerDSEssentialsSubsystemCustom`).

AMS-side example responsibilities:

- connect to watchdog websocket
- send ready message
- keep watchdog ping alive
- handle drain signal timer

DSHub/session-side example responsibilities:

- connect/disconnect DSHub
- receive server claimed/session ended notifications
- retrieve claimed session details
- send DS session ready through Session API
- bootstrap claimed session into OSS session flow for compatibility with existing server/session auth modules

## Extension Points for Other Providers

For a non-AMS provider, developers typically replace logic in:

- `SendServerReady`
- `StartWatchdogPing` / `TickWatchdogPing`
- `ConnectToDSHub` and notification handlers
- `OnServerClaimedNotification` and claimed-session follow-up

## Notes

- This README is only for the DS provider demonstration changes.
- For full project setup/build/run guidance, refer to `README_BW.md`.
