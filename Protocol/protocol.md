# Zorro-cTrader Bridge Protocol

## Communication
- **Transport**: TCP Socket
- **Port**: 5555 (configurable)
- **Format**: JSON messages, newline-delimited

## Message Structure

### Request (Zorro → cBot)
```json
{
  "id": "unique-request-id",
  "cmd": "COMMAND_NAME",
  "params": { ... }
}
```

### Response (cBot → Zorro)
```json
{
  "id": "matching-request-id",
  "success": true/false,
  "data": { ... },
  "error": "error message if failed"
}
```

## Commands

### Account Operations

#### GET_ACCOUNT
Get account information.
```json
{"id": "1", "cmd": "GET_ACCOUNT", "params": {}}
```
Response:
```json
{
  "id": "1",
  "success": true,
  "data": {
    "balance": 10000.00,
    "equity": 10500.00,
    "margin": 500.00,
    "freeMargin": 10000.00,
    "currency": "USD",
    "leverage": 100
  }
}
```

### Market Data

#### GET_PRICE
Get current bid/ask for a symbol.
```json
{"id": "2", "cmd": "GET_PRICE", "params": {"symbol": "EURUSD"}}
```
Response:
```json
{
  "id": "2",
  "success": true,
  "data": {
    "symbol": "EURUSD",
    "bid": 1.08550,
    "ask": 1.08560,
    "time": "2024-01-15T10:30:00Z"
  }
}
```

#### SUBSCRIBE
Subscribe to price updates.
```json
{"id": "3", "cmd": "SUBSCRIBE", "params": {"symbol": "EURUSD"}}
```

#### GET_HISTORY
Get historical bars.
```json
{
  "id": "4",
  "cmd": "GET_HISTORY",
  "params": {
    "symbol": "EURUSD",
    "timeframe": "H1",
    "count": 100
  }
}
```

### Trading Operations

#### BUY
Open a buy position.
```json
{
  "id": "5",
  "cmd": "BUY",
  "params": {
    "symbol": "EURUSD",
    "volume": 0.1,
    "stopLoss": 1.0800,
    "takeProfit": 1.0900,
    "comment": "Zorro"
  }
}
```
Response:
```json
{
  "id": "5",
  "success": true,
  "data": {
    "positionId": 12345,
    "openPrice": 1.08560,
    "openTime": "2024-01-15T10:30:00Z"
  }
}
```

#### SELL
Open a sell position.
```json
{
  "id": "6",
  "cmd": "SELL",
  "params": {
    "symbol": "EURUSD",
    "volume": 0.1,
    "stopLoss": 1.0900,
    "takeProfit": 1.0800,
    "comment": "Zorro"
  }
}
```

#### CLOSE
Close a position.
```json
{"id": "7", "cmd": "CLOSE", "params": {"positionId": 12345}}
```

#### CLOSE_ALL
Close all positions (optionally filtered by symbol).
```json
{"id": "8", "cmd": "CLOSE_ALL", "params": {"symbol": "EURUSD"}}
```

#### MODIFY
Modify SL/TP of a position.
```json
{
  "id": "9",
  "cmd": "MODIFY",
  "params": {
    "positionId": 12345,
    "stopLoss": 1.0810,
    "takeProfit": 1.0910
  }
}
```

### Pending Orders

#### PLACE_ORDER
Place a pending order.
```json
{
  "id": "10",
  "cmd": "PLACE_ORDER",
  "params": {
    "symbol": "EURUSD",
    "type": "BUY_LIMIT",
    "price": 1.0800,
    "volume": 0.1,
    "stopLoss": 1.0750,
    "takeProfit": 1.0900
  }
}
```
Types: BUY_LIMIT, SELL_LIMIT, BUY_STOP, SELL_STOP

#### CANCEL_ORDER
Cancel a pending order.
```json
{"id": "11", "cmd": "CANCEL_ORDER", "params": {"orderId": 54321}}
```

### Position/Order Queries

#### GET_POSITIONS
Get all open positions.
```json
{"id": "12", "cmd": "GET_POSITIONS", "params": {}}
```
Response:
```json
{
  "id": "12",
  "success": true,
  "data": {
    "positions": [
      {
        "id": 12345,
        "symbol": "EURUSD",
        "type": "BUY",
        "volume": 0.1,
        "openPrice": 1.08560,
        "currentPrice": 1.08600,
        "profit": 40.00,
        "stopLoss": 1.0800,
        "takeProfit": 1.0900,
        "openTime": "2024-01-15T10:30:00Z",
        "comment": "Zorro"
      }
    ]
  }
}
```

#### GET_ORDERS
Get all pending orders.
```json
{"id": "13", "cmd": "GET_ORDERS", "params": {}}
```

#### GET_HISTORY_TRADES
Get closed trades history.
```json
{
  "id": "14",
  "cmd": "GET_HISTORY_TRADES",
  "params": {
    "from": "2024-01-01T00:00:00Z",
    "to": "2024-01-15T23:59:59Z"
  }
}
```

### System

#### PING
Connection test.
```json
{"id": "15", "cmd": "PING", "params": {}}
```
Response:
```json
{"id": "15", "success": true, "data": {"pong": true, "serverTime": "2024-01-15T10:30:00Z"}}
```

## Real-time Updates (cBot → Zorro)

The cBot can push updates without request:

### TICK
```json
{"type": "TICK", "data": {"symbol": "EURUSD", "bid": 1.08555, "ask": 1.08565, "time": "..."}}
```

### POSITION_UPDATE
```json
{"type": "POSITION_UPDATE", "data": {"positionId": 12345, "profit": 45.00, ...}}
```

### POSITION_CLOSED
```json
{"type": "POSITION_CLOSED", "data": {"positionId": 12345, "closePrice": 1.0870, "profit": 100.00}}
```
