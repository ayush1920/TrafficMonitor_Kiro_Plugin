# TrafficMonitor Kiro Plugin

A native C++ plugin for **[TrafficMonitor](https://github.com/zhongyang219/TrafficMonitor)** that displays your **Kiro** credit usage directly in the Windows taskbar.

## What it shows

**Taskbar (single line).** The Kiro icon replaces the text label when the icon option is on:
```
Kiro: 93.2%
```
When you have overage usage:
```
Kiro: 0.0% OV:5%
```

**Hover tooltip (full details):**
```
Kiro Usage (KIRO PRO+)
Account: you@example.com
Credits: 135.1 / 2,000.0 (6.8% used)
Overages: ON (0.0 / 5,000.0 cap)
Rate: USD 0.0400 per credit
Resets: 2027-01-01 UTC
```

## How it works

- **Zero config**: Auto-detects the Kiro IDE token from `%USERPROFILE%\.aws\sso\cache\kiro-auth-token.json`
- **Background polling**: Fetches usage every 60 seconds (configurable, minimum 15s) via WinHTTP
- **Profile discovery**: Finds your profile ARN via `List-Available-Profiles` across `us-east-1` and `eu-central-1`
- **Usage API**: Calls `GET https://management.<region>.kiro.dev/Get-Usage-Limits`
- **Auth support**: Handles `external_idp` (Entra ID), `IdC` (Builder ID, Identity Center), and `social` (Google, GitHub) tokens

## Installation

1. Download `KiroUsage-x64.zip` (or `x86`) from [Releases](../../releases)
2. Extract `KiroUsage.dll` into your `TrafficMonitor/plugins/` folder:
   ```
   TrafficMonitor/
   â”œâ”€â”€ plugins/
   â”‚   â””â”€â”€ KiroUsage.dll
   â””â”€â”€ TrafficMonitor.exe
   ```
3. Restart TrafficMonitor
4. Right-click TrafficMonitor â†’ **Display Settings** and enable **Kiro Credits Remaining**

## Configuration

The plugin works out of the box. Open **Plugin Management → Kiro Usage → Options** in TrafficMonitor to change the settings below. They are saved to `KiroUsage.ini` in the plugin directory:

```ini
[KiroUsage]
proxy_mode=direct
proxy_server=
refresh_interval=60
show_icon=1
```

| Setting | Values | Default |
|---------|--------|---------|
| `proxy_mode` | `direct`, `system`, `manual` | `direct` |
| `proxy_server` | e.g. `127.0.0.1:7890` | (empty) |
| `refresh_interval` | seconds (min 15) | `60` |
| `show_icon` | `1` draws the Kiro icon in front of the value, `0` uses the text label from TrafficMonitor's Display Text settings | `1` |

## Building from Source

Requires **Visual Studio 2022** (MSVC C++20) and **CMake 3.21+**:

```cmd
cmake -S . -B build/x64 -A x64 -DCMAKE_BUILD_TYPE=Release
cmake --build build/x64 --config Release
ctest --test-dir build/x64 -C Release --output-on-failure
```

The output `KiroUsage.dll` will be in `build/x64/Release/`.

## Architecture

```
KiroUsagePlugin.cpp    Main plugin: ITMPlugin, single IPluginItem, background fetch thread
KiroUsageFetcher.cpp   Token discovery, profile ARN resolution, HTTP calls via WinHTTP
KiroUsageCore.cpp      JSON parsing, value formatting, tooltip builder
KiroUsageConfig.cpp    INI config read/write, proxy validation
JsonLite.cpp           Lightweight JSON parser
```

## Credits

- Plugin structure follows [TrafficMonitor_Antigravity_Plugin](https://github.com/ayush1920/TrafficMonitor_Antigravity_Plugin) and [TrafficMonitor_Codex_Plugin](https://github.com/HCLonely/TrafficMonitor_Codex_Plugin)
- Kiro icon from [LobeHub Icons](https://github.com/lobehub/lobe-icons) (MIT), via [Dashboard Icons](https://dashboardicons.com/icons/external/lobehub/kiro)
- Kiro API endpoint discovery from [magpie](https://github.com/yetone/magpie) and its [Kiro plugin](https://github.com/magpie-community/plugins)
- [TrafficMonitor](https://github.com/zhongyang219/TrafficMonitor) by zhongyang219

## License

[MIT](LICENSE)
