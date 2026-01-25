// ======================================
// Zorro-cTrader Bridge cBot
// TCP Server for Zorro DLL communication
// ======================================

using System;
using System.Collections.Generic;
using System.Linq;
using System.Net;
using System.Net.Sockets;
using System.Text;
using System.Threading;
using cAlgo.API;
using cAlgo.API.Indicators;
using cAlgo.API.Internals;
using Newtonsoft.Json;
using Newtonsoft.Json.Linq;

namespace cAlgo.Robots
{
    [Robot(TimeZone = TimeZones.UTC, AccessRights = AccessRights.FullAccess)]
    public class ZorroBridge : Robot
    {
        [Parameter("TCP Port", DefaultValue = 5555)]
        public int TcpPort { get; set; }

        [Parameter("Debug Mode", DefaultValue = true)]
        public bool DebugMode { get; set; }

        private TcpListener _listener;
        private TcpClient _client;
        private NetworkStream _stream;
        private Thread _listenerThread;
        private volatile bool _isRunning;
        private readonly object _lock = new object();
        private Dictionary<string, Symbol> _subscribedSymbols = new Dictionary<string, Symbol>();
        private StringBuilder _receiveBuffer = new StringBuilder();

        protected override void OnStart()
        {
            _isRunning = true;
            _listenerThread = new Thread(ListenerLoop);
            _listenerThread.IsBackground = true;
            _listenerThread.Start();

            Log("ZorroBridge started on port " + TcpPort);
        }

        protected override void OnStop()
        {
            _isRunning = false;

            try
            {
                _stream?.Close();
                _client?.Close();
                _listener?.Stop();
            }
            catch { }

            Log("ZorroBridge stopped");
        }

        protected override void OnTick()
        {
            // Send tick updates for subscribed symbols
            foreach (var kvp in _subscribedSymbols)
            {
                var symbol = kvp.Value;
                SendTickUpdate(symbol);
            }
        }

        private void ListenerLoop()
        {
            try
            {
                _listener = new TcpListener(IPAddress.Any, TcpPort);
                _listener.Start();
                Log("Listening on port " + TcpPort);

                while (_isRunning)
                {
                    if (_listener.Pending())
                    {
                        // Accept new client (only one at a time)
                        if (_client != null && _client.Connected)
                        {
                            var tempClient = _listener.AcceptTcpClient();
                            tempClient.Close();
                            Log("Rejected additional client - only one connection allowed");
                            continue;
                        }

                        _client = _listener.AcceptTcpClient();
                        _client.NoDelay = true;
                        _stream = _client.GetStream();
                        Log("Client connected from " + ((IPEndPoint)_client.Client.RemoteEndPoint).Address);
                    }

                    // Read from connected client
                    if (_client != null && _client.Connected && _stream != null && _stream.DataAvailable)
                    {
                        try
                        {
                            byte[] buffer = new byte[4096];
                            int bytesRead = _stream.Read(buffer, 0, buffer.Length);
                            if (bytesRead > 0)
                            {
                                string data = Encoding.UTF8.GetString(buffer, 0, bytesRead);
                                _receiveBuffer.Append(data);
                                ProcessBuffer();
                            }
                        }
                        catch (Exception ex)
                        {
                            Log("Read error: " + ex.Message);
                            DisconnectClient();
                        }
                    }

                    Thread.Sleep(1);
                }
            }
            catch (Exception ex)
            {
                Log("Listener error: " + ex.Message);
            }
        }

        private void ProcessBuffer()
        {
            string content = _receiveBuffer.ToString();
            int newlineIndex;

            while ((newlineIndex = content.IndexOf('\n')) >= 0)
            {
                string message = content.Substring(0, newlineIndex).Trim();
                content = content.Substring(newlineIndex + 1);
                _receiveBuffer.Clear();
                _receiveBuffer.Append(content);

                if (!string.IsNullOrEmpty(message))
                {
                    // Process on main thread
                    BeginInvokeOnMainThread(() => ProcessMessage(message));
                }
            }
        }

        private void ProcessMessage(string json)
        {
            if (DebugMode) Log("Received: " + json);

            try
            {
                var request = JObject.Parse(json);
                string id = request["id"]?.ToString() ?? "0";
                string cmd = request["cmd"]?.ToString() ?? "";
                var parameters = request["params"] as JObject ?? new JObject();

                JObject response = ExecuteCommand(id, cmd, parameters);
                SendResponse(response);
            }
            catch (Exception ex)
            {
                Log("Process error: " + ex.Message);
                SendError("0", ex.Message);
            }
        }

        private JObject ExecuteCommand(string id, string cmd, JObject parameters)
        {
            try
            {
                switch (cmd.ToUpper())
                {
                    case "PING":
                        return Success(id, new JObject
                        {
                            ["pong"] = true,
                            ["serverTime"] = Server.Time.ToString("o")
                        });

                    case "GET_ACCOUNT":
                        return GetAccount(id);

                    case "GET_PRICE":
                        return GetPrice(id, parameters["symbol"]?.ToString());

                    case "SUBSCRIBE":
                        return Subscribe(id, parameters["symbol"]?.ToString());

                    case "UNSUBSCRIBE":
                        return Unsubscribe(id, parameters["symbol"]?.ToString());

                    case "GET_HISTORY":
                        return GetHistory(id, parameters);

                    case "BUY":
                        return ExecuteTrade(id, TradeType.Buy, parameters);

                    case "SELL":
                        return ExecuteTrade(id, TradeType.Sell, parameters);

                    case "CLOSE":
                        return ClosePosition(id, parameters["positionId"]?.ToObject<long>() ?? 0);

                    case "CLOSE_ALL":
                        return CloseAllPositions(id, parameters["symbol"]?.ToString());

                    case "MODIFY":
                        return ModifyPosition(id, parameters);

                    case "PLACE_ORDER":
                        return PlaceOrder(id, parameters);

                    case "CANCEL_ORDER":
                        return CancelOrder(id, parameters["orderId"]?.ToObject<long>() ?? 0);

                    case "GET_POSITIONS":
                        return GetPositions(id);

                    case "GET_ORDERS":
                        return GetOrders(id);

                    case "GET_HISTORY_TRADES":
                        return GetHistoryTrades(id, parameters);

                    case "GET_SYMBOL_INFO":
                        return GetSymbolInfo(id, parameters["symbol"]?.ToString());

                    default:
                        return Error(id, "Unknown command: " + cmd);
                }
            }
            catch (Exception ex)
            {
                return Error(id, ex.Message);
            }
        }

        #region Account Operations

        private JObject GetAccount(string id)
        {
            return Success(id, new JObject
            {
                ["balance"] = Account.Balance,
                ["equity"] = Account.Equity,
                ["margin"] = Account.Margin,
                ["freeMargin"] = Account.FreeMargin,
                ["marginLevel"] = Account.MarginLevel ?? 0,
                ["currency"] = Account.Asset.Name,
                ["leverage"] = Account.PreciseLeverage,
                ["unrealizedPnL"] = Account.UnrealizedNetProfit
            });
        }

        #endregion

        #region Market Data

        private JObject GetPrice(string id, string symbolName)
        {
            var symbol = Symbols.GetSymbol(symbolName);
            if (symbol == null)
                return Error(id, "Symbol not found: " + symbolName);

            return Success(id, new JObject
            {
                ["symbol"] = symbolName,
                ["bid"] = symbol.Bid,
                ["ask"] = symbol.Ask,
                ["spread"] = symbol.Spread,
                ["time"] = Server.Time.ToString("o")
            });
        }

        private JObject Subscribe(string id, string symbolName)
        {
            if (!_subscribedSymbols.ContainsKey(symbolName))
            {
                var symbol = Symbols.GetSymbol(symbolName);
                if (symbol == null)
                    return Error(id, "Symbol not found: " + symbolName);

                _subscribedSymbols[symbolName] = symbol;
            }
            return Success(id, new JObject { ["subscribed"] = symbolName });
        }

        private JObject Unsubscribe(string id, string symbolName)
        {
            _subscribedSymbols.Remove(symbolName);
            return Success(id, new JObject { ["unsubscribed"] = symbolName });
        }

        private JObject GetHistory(string id, JObject parameters)
        {
            string symbolName = parameters["symbol"]?.ToString();
            string timeframeStr = parameters["timeframe"]?.ToString() ?? "H1";
            int count = parameters["count"]?.ToObject<int>() ?? 100;

            var symbol = Symbols.GetSymbol(symbolName);
            if (symbol == null)
                return Error(id, "Symbol not found: " + symbolName);

            TimeFrame tf = ParseTimeFrame(timeframeStr);
            var bars = MarketData.GetBars(tf, symbolName);

            var barsArray = new JArray();
            int startIndex = Math.Max(0, bars.Count - count);

            for (int i = startIndex; i < bars.Count; i++)
            {
                barsArray.Add(new JObject
                {
                    ["time"] = bars.OpenTimes[i].ToString("o"),
                    ["open"] = bars.OpenPrices[i],
                    ["high"] = bars.HighPrices[i],
                    ["low"] = bars.LowPrices[i],
                    ["close"] = bars.ClosePrices[i],
                    ["volume"] = bars.TickVolumes[i]
                });
            }

            return Success(id, new JObject
            {
                ["symbol"] = symbolName,
                ["timeframe"] = timeframeStr,
                ["bars"] = barsArray
            });
        }

        private JObject GetSymbolInfo(string id, string symbolName)
        {
            var symbol = Symbols.GetSymbol(symbolName);
            if (symbol == null)
                return Error(id, "Symbol not found: " + symbolName);

            return Success(id, new JObject
            {
                ["symbol"] = symbolName,
                ["digits"] = symbol.Digits,
                ["pipSize"] = symbol.PipSize,
                ["pipValue"] = symbol.PipValue,
                ["lotSize"] = symbol.LotSize,
                ["minVolume"] = symbol.VolumeInUnitsMin,
                ["maxVolume"] = symbol.VolumeInUnitsMax,
                ["volumeStep"] = symbol.VolumeInUnitsStep,
                ["tickSize"] = symbol.TickSize,
                ["tickValue"] = symbol.TickValue
            });
        }

        #endregion

        #region Trading Operations

        private JObject ExecuteTrade(string id, TradeType tradeType, JObject parameters)
        {
            string symbolName = parameters["symbol"]?.ToString();
            double volume = parameters["volume"]?.ToObject<double>() ?? 0.01;
            double? stopLoss = parameters["stopLoss"]?.ToObject<double?>();
            double? takeProfit = parameters["takeProfit"]?.ToObject<double?>();
            string comment = parameters["comment"]?.ToString() ?? "ZorroBridge";
            string label = parameters["label"]?.ToString() ?? "Zorro";

            var symbol = Symbols.GetSymbol(symbolName);
            if (symbol == null)
                return Error(id, "Symbol not found: " + symbolName);

            // Convert lots to units
            double volumeInUnits = symbol.QuantityToVolumeInUnits(volume);

            var result = ExecuteMarketOrder(tradeType, symbolName, volumeInUnits, label, stopLoss, takeProfit, comment);

            if (result.IsSuccessful)
            {
                return Success(id, new JObject
                {
                    ["positionId"] = result.Position.Id,
                    ["openPrice"] = result.Position.EntryPrice,
                    ["openTime"] = result.Position.EntryTime.ToString("o"),
                    ["volume"] = result.Position.Quantity
                });
            }
            else
            {
                return Error(id, result.Error.ToString());
            }
        }

        private JObject ClosePosition(string id, long positionId)
        {
            var position = Positions.FirstOrDefault(p => p.Id == positionId);
            if (position == null)
                return Error(id, "Position not found: " + positionId);

            var result = ClosePosition(position);

            if (result.IsSuccessful)
            {
                return Success(id, new JObject
                {
                    ["positionId"] = positionId,
                    ["closed"] = true
                });
            }
            else
            {
                return Error(id, result.Error.ToString());
            }
        }

        private JObject CloseAllPositions(string id, string symbolFilter)
        {
            var positionsToClose = string.IsNullOrEmpty(symbolFilter)
                ? Positions.ToList()
                : Positions.Where(p => p.SymbolName == symbolFilter).ToList();

            int closed = 0;
            foreach (var position in positionsToClose)
            {
                var result = ClosePosition(position);
                if (result.IsSuccessful) closed++;
            }

            return Success(id, new JObject
            {
                ["closedCount"] = closed,
                ["totalCount"] = positionsToClose.Count
            });
        }

        private JObject ModifyPosition(string id, JObject parameters)
        {
            long positionId = parameters["positionId"]?.ToObject<long>() ?? 0;
            double? stopLoss = parameters["stopLoss"]?.ToObject<double?>();
            double? takeProfit = parameters["takeProfit"]?.ToObject<double?>();

            var position = Positions.FirstOrDefault(p => p.Id == positionId);
            if (position == null)
                return Error(id, "Position not found: " + positionId);

            var result = ModifyPosition(position, stopLoss, takeProfit);

            if (result.IsSuccessful)
            {
                return Success(id, new JObject
                {
                    ["positionId"] = positionId,
                    ["stopLoss"] = stopLoss,
                    ["takeProfit"] = takeProfit,
                    ["modified"] = true
                });
            }
            else
            {
                return Error(id, result.Error.ToString());
            }
        }

        #endregion

        #region Pending Orders

        private JObject PlaceOrder(string id, JObject parameters)
        {
            string symbolName = parameters["symbol"]?.ToString();
            string orderTypeStr = parameters["type"]?.ToString();
            double price = parameters["price"]?.ToObject<double>() ?? 0;
            double volume = parameters["volume"]?.ToObject<double>() ?? 0.01;
            double? stopLoss = parameters["stopLoss"]?.ToObject<double?>();
            double? takeProfit = parameters["takeProfit"]?.ToObject<double?>();
            string label = parameters["label"]?.ToString() ?? "Zorro";
            string comment = parameters["comment"]?.ToString() ?? "ZorroBridge";

            var symbol = Symbols.GetSymbol(symbolName);
            if (symbol == null)
                return Error(id, "Symbol not found: " + symbolName);

            double volumeInUnits = symbol.QuantityToVolumeInUnits(volume);
            TradeType tradeType;

            TradeResult result;
            switch (orderTypeStr.ToUpper())
            {
                case "BUY_LIMIT":
                    result = PlaceLimitOrder(TradeType.Buy, symbolName, volumeInUnits, price, label, stopLoss, takeProfit, null, comment);
                    break;
                case "SELL_LIMIT":
                    result = PlaceLimitOrder(TradeType.Sell, symbolName, volumeInUnits, price, label, stopLoss, takeProfit, null, comment);
                    break;
                case "BUY_STOP":
                    result = PlaceStopOrder(TradeType.Buy, symbolName, volumeInUnits, price, label, stopLoss, takeProfit, null, comment);
                    break;
                case "SELL_STOP":
                    result = PlaceStopOrder(TradeType.Sell, symbolName, volumeInUnits, price, label, stopLoss, takeProfit, null, comment);
                    break;
                default:
                    return Error(id, "Invalid order type: " + orderTypeStr);
            }

            if (result.IsSuccessful)
            {
                return Success(id, new JObject
                {
                    ["orderId"] = result.PendingOrder.Id,
                    ["type"] = orderTypeStr,
                    ["price"] = price
                });
            }
            else
            {
                return Error(id, result.Error.ToString());
            }
        }

        private JObject CancelOrder(string id, long orderId)
        {
            var order = PendingOrders.FirstOrDefault(o => o.Id == orderId);
            if (order == null)
                return Error(id, "Order not found: " + orderId);

            var result = CancelPendingOrder(order);

            if (result.IsSuccessful)
            {
                return Success(id, new JObject
                {
                    ["orderId"] = orderId,
                    ["cancelled"] = true
                });
            }
            else
            {
                return Error(id, result.Error.ToString());
            }
        }

        #endregion

        #region Queries

        private JObject GetPositions(string id)
        {
            var positionsArray = new JArray();

            foreach (var pos in Positions)
            {
                positionsArray.Add(new JObject
                {
                    ["id"] = pos.Id,
                    ["symbol"] = pos.SymbolName,
                    ["type"] = pos.TradeType.ToString().ToUpper(),
                    ["volume"] = pos.Quantity,
                    ["openPrice"] = pos.EntryPrice,
                    ["currentPrice"] = pos.CurrentPrice,
                    ["profit"] = pos.NetProfit,
                    ["pips"] = pos.Pips,
                    ["stopLoss"] = pos.StopLoss,
                    ["takeProfit"] = pos.TakeProfit,
                    ["openTime"] = pos.EntryTime.ToString("o"),
                    ["comment"] = pos.Comment,
                    ["label"] = pos.Label,
                    ["swap"] = pos.Swap,
                    ["commission"] = pos.Commissions
                });
            }

            return Success(id, new JObject { ["positions"] = positionsArray });
        }

        private JObject GetOrders(string id)
        {
            var ordersArray = new JArray();

            foreach (var order in PendingOrders)
            {
                ordersArray.Add(new JObject
                {
                    ["id"] = order.Id,
                    ["symbol"] = order.SymbolName,
                    ["type"] = GetOrderTypeString(order),
                    ["volume"] = order.Quantity,
                    ["targetPrice"] = order.TargetPrice,
                    ["stopLoss"] = order.StopLoss,
                    ["takeProfit"] = order.TakeProfit,
                    ["comment"] = order.Comment,
                    ["label"] = order.Label
                });
            }

            return Success(id, new JObject { ["orders"] = ordersArray });
        }

        private JObject GetHistoryTrades(string id, JObject parameters)
        {
            DateTime from = parameters["from"]?.ToObject<DateTime>() ?? DateTime.UtcNow.AddDays(-30);
            DateTime to = parameters["to"]?.ToObject<DateTime>() ?? DateTime.UtcNow;

            var tradesArray = new JArray();

            foreach (var deal in History.Where(h => h.EntryTime >= from && h.EntryTime <= to))
            {
                tradesArray.Add(new JObject
                {
                    ["id"] = deal.PositionId,
                    ["symbol"] = deal.SymbolName,
                    ["type"] = deal.TradeType.ToString().ToUpper(),
                    ["volume"] = deal.Quantity,
                    ["openPrice"] = deal.EntryPrice,
                    ["closePrice"] = deal.ClosingPrice,
                    ["profit"] = deal.NetProfit,
                    ["pips"] = deal.Pips,
                    ["openTime"] = deal.EntryTime.ToString("o"),
                    ["closeTime"] = deal.ClosingTime.ToString("o"),
                    ["comment"] = deal.Comment,
                    ["swap"] = deal.Swap,
                    ["commission"] = deal.Commissions
                });
            }

            return Success(id, new JObject { ["trades"] = tradesArray });
        }

        #endregion

        #region Helpers

        private void SendResponse(JObject response)
        {
            if (_stream == null || !_client.Connected) return;

            string json = response.ToString(Formatting.None) + "\n";
            if (DebugMode) Log("Sending: " + json.Trim());

            byte[] data = Encoding.UTF8.GetBytes(json);

            lock (_lock)
            {
                try
                {
                    _stream.Write(data, 0, data.Length);
                    _stream.Flush();
                }
                catch (Exception ex)
                {
                    Log("Send error: " + ex.Message);
                    DisconnectClient();
                }
            }
        }

        private void SendTickUpdate(Symbol symbol)
        {
            var update = new JObject
            {
                ["type"] = "TICK",
                ["data"] = new JObject
                {
                    ["symbol"] = symbol.Name,
                    ["bid"] = symbol.Bid,
                    ["ask"] = symbol.Ask,
                    ["spread"] = symbol.Spread,
                    ["time"] = Server.Time.ToString("o")
                }
            };
            SendResponse(update);
        }

        private void DisconnectClient()
        {
            try
            {
                _stream?.Close();
                _client?.Close();
            }
            catch { }

            _stream = null;
            _client = null;
            _subscribedSymbols.Clear();
            Log("Client disconnected");
        }

        private JObject Success(string id, JObject data)
        {
            return new JObject
            {
                ["id"] = id,
                ["success"] = true,
                ["data"] = data
            };
        }

        private JObject Error(string id, string message)
        {
            return new JObject
            {
                ["id"] = id,
                ["success"] = false,
                ["error"] = message
            };
        }

        private void SendError(string id, string message)
        {
            SendResponse(Error(id, message));
        }

        private TimeFrame ParseTimeFrame(string tf)
        {
            switch (tf.ToUpper())
            {
                case "M1": return TimeFrame.Minute;
                case "M5": return TimeFrame.Minute5;
                case "M15": return TimeFrame.Minute15;
                case "M30": return TimeFrame.Minute30;
                case "H1": return TimeFrame.Hour;
                case "H4": return TimeFrame.Hour4;
                case "D1": return TimeFrame.Daily;
                case "W1": return TimeFrame.Weekly;
                case "MN1": return TimeFrame.Monthly;
                default: return TimeFrame.Hour;
            }
        }

        private string GetOrderTypeString(PendingOrder order)
        {
            if (order.OrderType == PendingOrderType.Limit)
                return order.TradeType == TradeType.Buy ? "BUY_LIMIT" : "SELL_LIMIT";
            else
                return order.TradeType == TradeType.Buy ? "BUY_STOP" : "SELL_STOP";
        }

        private void Log(string message)
        {
            Print("[ZorroBridge] " + message);
        }

        #endregion
    }
}
