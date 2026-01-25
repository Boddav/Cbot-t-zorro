# Zorro-cTrader Bridge

TCP socket-based bridge connecting **Zorro Trading Platform** with **cTrader** via cBot.

```
┌─────────────┐     TCP/JSON      ┌─────────────┐
│   Zorro     │◄──────────────────►│  cTrader    │
│   (DLL)     │    Port 5555      │   (cBot)    │
└─────────────┘                    └─────────────┘
```

## Features

- **Full trading support**: Market orders, pending orders, SL/TP modification
- **Account info**: Balance, equity, margin, leverage
- **Position management**: Open, close, modify, query positions
- **Historical data**: OHLCV bars for all timeframes
- **Real-time ticks**: Price subscriptions with live updates
- **Trade history**: Query closed trades

## Installation

### 1. cTrader cBot Setup

1. Open cTrader
2. Go to **Automate** tab
3. Click **New cBot**
4. Copy contents of `cTrader/ZorroBridge/ZorroBridge.cs`
5. Build the cBot (F5)
6. Add cBot to any chart (e.g., EURUSD H1)
7. Set parameters:
   - **TCP Port**: 5555 (default)
   - **Debug Mode**: true (for logging)
8. Start the cBot

### 2. Zorro DLL Setup

#### Prerequisites
- Visual Studio 2019 or later
- Download [nlohmann/json](https://github.com/nlohmann/json/releases) header (`json.hpp`)

#### Build Steps

1. Open Visual Studio
2. Create new **DLL** project
3. Add source files from `ZorroDLL/`:
   - `ZorrocTrader.cpp`
   - `ZorrocTrader.h`
   - `ZorrocTrader.def`
4. Download `json.hpp` and place in `ZorroDLL/` folder
5. Set Configuration: **Release x64**
6. Project Properties:
   - C/C++ → General → Additional Include Directories: `.`
   - Linker → Input → Module Definition File: `ZorrocTrader.def`
7. Build solution
8. Copy `ZorrocTrader.dll` to Zorro's `Plugin` folder

## Usage in Zorro

```c
// In your Zorro script
#include <default.c>

function run()
{
    set(PARAMETERS);

    // Connect to cTrader bridge
    brokerCommand(SET_DIAGNOSTICS, 1);  // Enable logging

    // Login: host:port (or leave empty for localhost:5555)
    if(!brokerLogin("127.0.0.1:5555", "", "", ""))
        return quit("Login failed!");

    // Select asset
    assetSelect("EURUSD");

    // Your trading logic here...
    if(crossOver(series(price()), series(SMA(price(), 20))))
        enterLong();
}
```

### Connection Settings

In Zorro, the **User** field in broker login specifies the connection:

| User Field | Connection |
|------------|------------|
| *(empty)* | `localhost:5555` |
| `192.168.1.100:5555` | Remote host |
| `127.0.0.1:6666` | Custom port |

## Protocol

See [Protocol/protocol.md](Protocol/protocol.md) for full JSON message specification.

### Quick Reference

| Command | Description |
|---------|-------------|
| `PING` | Test connection |
| `GET_ACCOUNT` | Account info |
| `GET_PRICE` | Current bid/ask |
| `GET_HISTORY` | Historical bars |
| `BUY` / `SELL` | Market order |
| `CLOSE` | Close position |
| `MODIFY` | Change SL/TP |
| `PLACE_ORDER` | Pending order |
| `GET_POSITIONS` | Open positions |
| `GET_ORDERS` | Pending orders |

## Architecture

### cBot (Server)
- Runs inside cTrader
- TCP server on configurable port
- Receives JSON commands
- Executes via cTrader API
- Returns JSON responses

### DLL (Client)
- Loaded by Zorro
- TCP client connection
- Implements Zorro Broker API
- Translates calls to JSON commands

## Troubleshooting

### Connection Issues
1. Ensure cBot is running and started
2. Check firewall settings for TCP port
3. Verify IP/port in Zorro login
4. Enable Debug Mode in cBot for logs

### Trade Errors
1. Check cTrader log (Print statements)
2. Enable diagnostics: `brokerCommand(SET_DIAGNOSTICS, 1)`
3. Verify symbol names match exactly

### Build Errors
1. Ensure `json.hpp` is in include path
2. Link `ws2_32.lib` (Winsock)
3. Use x64 configuration for 64-bit Zorro

## File Structure

```
Cbot-t-zorro/
├── cTrader/
│   └── ZorroBridge/
│       └── ZorroBridge.cs      # cBot source code
├── ZorroDLL/
│   ├── ZorrocTrader.cpp        # DLL source code
│   ├── ZorrocTrader.h          # Header file
│   └── ZorrocTrader.def        # Export definitions
├── Protocol/
│   └── protocol.md             # JSON protocol spec
└── README.md
```

## License

MIT License - Free for personal and commercial use.
