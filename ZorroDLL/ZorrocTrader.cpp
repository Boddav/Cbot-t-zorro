// ======================================
// Zorro-cTrader Bridge DLL
// TCP Client for cBot communication
// Based on official Zorro Broker Plugin API
// ======================================

#define ZORROCTRADER_EXPORTS
#define _CRT_SECURE_NO_WARNINGS
#define _WINSOCK_DEPRECATED_NO_WARNINGS

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <string>
#include <map>
#include <mutex>
#include <sstream>
#include <ctime>
#include <cmath>

#pragma comment(lib, "ws2_32.lib")

#include "ZorrocTrader.h"
#include "json.hpp"  // nlohmann/json - download from https://github.com/nlohmann/json

using json = nlohmann::json;

// ============ Global State ============

static SOCKET g_socket = INVALID_SOCKET;
static bool g_connected = false;
static int (__cdecl *g_fpError)(const char* Text) = nullptr;
static int (__cdecl *g_fpProgress)(const int Progress) = nullptr;
static std::string g_host = DEFAULT_HOST;
static int g_port = DEFAULT_PORT;
static int g_requestId = 0;
static std::mutex g_mutex;
static std::string g_account;
static std::string g_receiveBuffer;
static bool g_diagnostics = false;

// Cache for asset info
struct AssetInfo {
    double bid;
    double ask;
    double pipSize;
    double pipValue;
    double lotSize;
    double minVolume;
    double tickSize;
    int digits;
    bool valid;
};
static std::map<std::string, AssetInfo> g_assetCache;

// Trade mapping (Zorro ID to cTrader Position ID)
static std::map<int, long long> g_tradeMap;
static int g_nextTradeId = 1;

// ============ Utility Functions ============

static void LogError(const char* msg) {
    if (g_fpError) {
        g_fpError(msg);
    }
}

static void LogProgress(const char* msg) {
    if (g_diagnostics && g_fpError) {
        g_fpError(msg);
    }
}

// OLE Automation Date conversion (days since Dec 30, 1899)
static double UnixToOleTime(time_t unixTime) {
    return ((double)unixTime / 86400.0) + 25569.0;
}

static time_t OleTimeToUnix(double oleTime) {
    return (time_t)((oleTime - 25569.0) * 86400.0);
}

static std::string GenerateRequestId() {
    return std::to_string(++g_requestId);
}

// Parse ISO 8601 time string to time_t
static time_t ParseIsoTime(const std::string& timeStr) {
    if (timeStr.empty()) return 0;

    struct tm tm = {};
    int year, month, day, hour, min, sec;
    if (sscanf(timeStr.c_str(), "%d-%d-%dT%d:%d:%d",
        &year, &month, &day, &hour, &min, &sec) >= 6) {
        tm.tm_year = year - 1900;
        tm.tm_mon = month - 1;
        tm.tm_mday = day;
        tm.tm_hour = hour;
        tm.tm_min = min;
        tm.tm_sec = sec;
        return _mkgmtime(&tm);
    }
    return 0;
}

// ============ Socket Communication ============

static bool InitWinsock() {
    static bool initialized = false;
    if (!initialized) {
        WSADATA wsaData;
        if (WSAStartup(MAKEWORD(2, 2), &wsaData) != 0) {
            LogError("WSAStartup failed");
            return false;
        }
        initialized = true;
    }
    return true;
}

static bool ConnectToBroker() {
    if (g_connected && g_socket != INVALID_SOCKET) {
        return true;
    }

    if (!InitWinsock()) return false;

    g_socket = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (g_socket == INVALID_SOCKET) {
        LogError("Socket creation failed");
        return false;
    }

    // Set socket options
    int timeout = TIMEOUT_MS;
    setsockopt(g_socket, SOL_SOCKET, SO_RCVTIMEO, (char*)&timeout, sizeof(timeout));
    setsockopt(g_socket, SOL_SOCKET, SO_SNDTIMEO, (char*)&timeout, sizeof(timeout));

    BOOL nodelay = TRUE;
    setsockopt(g_socket, IPPROTO_TCP, TCP_NODELAY, (char*)&nodelay, sizeof(nodelay));

    sockaddr_in serverAddr;
    serverAddr.sin_family = AF_INET;
    serverAddr.sin_port = htons(g_port);
    inet_pton(AF_INET, g_host.c_str(), &serverAddr.sin_addr);

    if (connect(g_socket, (sockaddr*)&serverAddr, sizeof(serverAddr)) == SOCKET_ERROR) {
        std::string err = "Connection failed to " + g_host + ":" + std::to_string(g_port);
        LogError(err.c_str());
        closesocket(g_socket);
        g_socket = INVALID_SOCKET;
        return false;
    }

    g_connected = true;
    g_receiveBuffer.clear();
    LogProgress("Connected to cTrader bridge");
    return true;
}

static void Disconnect() {
    if (g_socket != INVALID_SOCKET) {
        closesocket(g_socket);
        g_socket = INVALID_SOCKET;
    }
    g_connected = false;
    g_receiveBuffer.clear();
}

static bool SendMessage(const std::string& msg) {
    if (!g_connected || g_socket == INVALID_SOCKET) return false;

    std::string data = msg + "\n";
    int sent = send(g_socket, data.c_str(), (int)data.length(), 0);

    if (sent == SOCKET_ERROR) {
        LogError("Send failed");
        Disconnect();
        return false;
    }

    LogProgress(("TX: " + msg).c_str());
    return true;
}

static std::string ReceiveMessage() {
    if (!g_connected || g_socket == INVALID_SOCKET) return "";

    char buffer[BUFFER_SIZE];

    // Check if we have a complete message in buffer
    size_t newlinePos = g_receiveBuffer.find('\n');
    while (newlinePos == std::string::npos) {
        int received = recv(g_socket, buffer, BUFFER_SIZE - 1, 0);

        if (received <= 0) {
            if (received == 0) {
                LogError("Connection closed by server");
            } else {
                int err = WSAGetLastError();
                if (err != WSAETIMEDOUT) {
                    LogError("Receive failed");
                    Disconnect();
                }
            }
            return "";
        }

        buffer[received] = '\0';
        g_receiveBuffer += buffer;
        newlinePos = g_receiveBuffer.find('\n');
    }

    std::string message = g_receiveBuffer.substr(0, newlinePos);
    g_receiveBuffer = g_receiveBuffer.substr(newlinePos + 1);

    LogProgress(("RX: " + message).c_str());
    return message;
}

static json SendRequest(const std::string& cmd, const json& params = json::object()) {
    std::lock_guard<std::mutex> lock(g_mutex);

    if (!ConnectToBroker()) {
        return json();
    }

    std::string id = GenerateRequestId();
    json request = {
        {"id", id},
        {"cmd", cmd},
        {"params", params}
    };

    if (!SendMessage(request.dump())) {
        return json();
    }

    // Wait for matching response
    int attempts = 0;
    while (attempts < 100) {  // Max 100 messages to find response
        std::string response = ReceiveMessage();
        if (response.empty()) {
            return json();
        }

        try {
            json resp = json::parse(response);

            // Check if this is the response we're waiting for
            if (resp.contains("id") && resp["id"].get<std::string>() == id) {
                return resp;
            }

            // Handle async updates (ticks, etc.) - skip for now
            attempts++;
        }
        catch (const std::exception& e) {
            LogError(("JSON parse error: " + std::string(e.what())).c_str());
            return json();
        }
    }

    LogError("Response timeout");
    return json();
}

// ============ Zorro Broker Plugin Functions ============

DLLFUNC int BrokerOpen(char* Name, FARPROC fpError, FARPROC fpProgress) {
    // Cast FARPROC to our callback types
    g_fpError = (int (__cdecl *)(const char*))fpError;
    g_fpProgress = (int (__cdecl *)(const int))fpProgress;

    if (Name) {
        strcpy(Name, "cTrader");
    }

    return 2;  // Broker API version 2 (supports BrokerBuy2, BrokerHistory2)
}

DLLFUNC int BrokerLogin(char* User, char* Pwd, char* Type, char* Account) {
    // User can be "host:port" or empty for defaults
    if (User && strlen(User) > 0) {
        std::string userStr(User);
        size_t colonPos = userStr.find(':');
        if (colonPos != std::string::npos) {
            g_host = userStr.substr(0, colonPos);
            g_port = std::stoi(userStr.substr(colonPos + 1));
        } else {
            g_host = userStr;
        }
    }

    // Empty password = logout
    if (!Pwd || strlen(Pwd) == 0) {
        Disconnect();
        g_assetCache.clear();
        g_tradeMap.clear();
        return 0;
    }

    if (!ConnectToBroker()) {
        return 0;  // Login failed
    }

    // Test connection with PING
    json response = SendRequest("PING");
    if (response.empty() || !response.value("success", false)) {
        Disconnect();
        return 0;
    }

    // Get account info
    response = SendRequest("GET_ACCOUNT");
    if (response.empty() || !response.value("success", false)) {
        Disconnect();
        return 0;
    }

    auto data = response["data"];
    g_account = data.value("currency", "USD");
    double balance = data.value("balance", 0.0);

    if (Account) {
        sprintf(Account, "cTrader %.2f %s", balance, g_account.c_str());
    }

    return 1;  // Login successful
}

DLLFUNC int BrokerTime(DATE* pTimeGMT) {
    if (!g_connected) return 0;

    json response = SendRequest("PING");
    if (response.empty() || !response.value("success", false)) {
        return 0;
    }

    std::string timeStr = response["data"].value("serverTime", "");
    if (!timeStr.empty() && pTimeGMT) {
        time_t unixTime = ParseIsoTime(timeStr);
        *pTimeGMT = UnixToOleTime(unixTime);
    }

    return 2;  // Connection OK, market open (2 = market hours, 1 = closed)
}

DLLFUNC int BrokerAsset(char* Asset,
    double* pPrice, double* pSpread, double* pVolume,
    double* pPip, double* pPipCost, double* pMinAmount,
    double* pMargin, double* pRollLong, double* pRollShort) {

    if (!g_connected || !Asset) return 0;

    std::string symbol(Asset);

    // Get current price
    json priceResponse = SendRequest("GET_PRICE", {{"symbol", symbol}});
    if (priceResponse.empty() || !priceResponse.value("success", false)) {
        return 0;
    }

    auto priceData = priceResponse["data"];
    double bid = priceData.value("bid", 0.0);
    double ask = priceData.value("ask", 0.0);

    if (pPrice) *pPrice = ask;
    if (pSpread) *pSpread = ask - bid;

    // Get symbol info (cache it)
    if (g_assetCache.find(symbol) == g_assetCache.end()) {
        json infoResponse = SendRequest("GET_SYMBOL_INFO", {{"symbol", symbol}});
        if (infoResponse.empty() || !infoResponse.value("success", false)) {
            return 0;
        }

        auto infoData = infoResponse["data"];
        AssetInfo info;
        info.bid = bid;
        info.ask = ask;
        info.pipSize = infoData.value("pipSize", 0.0001);
        info.pipValue = infoData.value("pipValue", 1.0);
        info.lotSize = infoData.value("lotSize", 100000.0);
        info.minVolume = infoData.value("minVolume", 0.01);
        info.tickSize = infoData.value("tickSize", 0.00001);
        info.digits = infoData.value("digits", 5);
        info.valid = true;
        g_assetCache[symbol] = info;
    }

    auto& info = g_assetCache[symbol];

    if (pPip) *pPip = info.pipSize;
    if (pPipCost) *pPipCost = info.pipValue;
    if (pMinAmount) *pMinAmount = info.minVolume;  // Min lots
    if (pVolume) *pVolume = 0;  // Current volume (not used for forex)

    // Margin and rollover - defaults (broker-specific)
    if (pMargin) *pMargin = 0;
    if (pRollLong) *pRollLong = 0;
    if (pRollShort) *pRollShort = 0;

    return 1;
}

DLLFUNC int BrokerHistory2(char* Asset, DATE tStart, DATE tEnd,
    int nTickMinutes, int nTicks, T6* ticks) {

    if (!g_connected || !Asset || !ticks || nTicks <= 0) return 0;

    std::string symbol(Asset);

    // Map minutes to timeframe string
    std::string timeframe;
    if (nTickMinutes <= 1) timeframe = "M1";
    else if (nTickMinutes <= 5) timeframe = "M5";
    else if (nTickMinutes <= 15) timeframe = "M15";
    else if (nTickMinutes <= 30) timeframe = "M30";
    else if (nTickMinutes <= 60) timeframe = "H1";
    else if (nTickMinutes <= 240) timeframe = "H4";
    else if (nTickMinutes <= 1440) timeframe = "D1";
    else if (nTickMinutes <= 10080) timeframe = "W1";
    else timeframe = "MN1";

    json response = SendRequest("GET_HISTORY", {
        {"symbol", symbol},
        {"timeframe", timeframe},
        {"count", nTicks}
    });

    if (response.empty() || !response.value("success", false)) {
        return 0;
    }

    auto bars = response["data"]["bars"];
    int count = 0;

    // Fill T6 array - bars should be from oldest to newest
    for (auto it = bars.begin(); it != bars.end() && count < nTicks; ++it, ++count) {
        std::string timeStr = (*it).value("time", "");
        time_t unixTime = ParseIsoTime(timeStr);

        ticks[count].time = UnixToOleTime(unixTime);
        ticks[count].fOpen = (float)(*it).value("open", 0.0);
        ticks[count].fClose = (float)(*it).value("close", 0.0);
        ticks[count].fHigh = (float)(*it).value("high", 0.0);
        ticks[count].fLow = (float)(*it).value("low", 0.0);
        ticks[count].fVal = (float)(*it).value("volume", 0.0);
    }

    return count;
}

DLLFUNC int BrokerBuy2(char* Asset, int nAmount, double dStopDist,
    double dLimit, double* pPrice, int* pFill) {

    if (!g_connected || !Asset) return 0;

    std::string symbol(Asset);

    // nAmount: positive = buy, negative = sell
    // Unit: lots * 10000, so 10000 = 1 lot, 1000 = 0.1 lot
    bool isBuy = nAmount > 0;
    double volume = std::abs(nAmount) / 10000.0;

    // dStopDist == -1 means closing a position (handled by BrokerSell)
    if (dStopDist < 0) {
        // This shouldn't happen if BrokerSell is implemented
        return 0;
    }

    std::string cmd = isBuy ? "BUY" : "SELL";

    json params = {
        {"symbol", symbol},
        {"volume", volume},
        {"comment", "Zorro"}
    };

    // Stop loss from distance
    if (dStopDist > 0) {
        // Get current price to calculate SL
        json priceResp = SendRequest("GET_PRICE", {{"symbol", symbol}});
        if (priceResp.value("success", false)) {
            double price = isBuy
                ? priceResp["data"].value("ask", 0.0)
                : priceResp["data"].value("bid", 0.0);
            double sl = isBuy ? price - dStopDist : price + dStopDist;
            params["stopLoss"] = sl;
        }
    }

    // Take profit / limit
    if (dLimit > 0) {
        params["takeProfit"] = dLimit;
    }

    json response = SendRequest(cmd, params);

    if (response.empty() || !response.value("success", false)) {
        std::string err = response.value("error", "Trade failed");
        LogError(err.c_str());
        return 0;
    }

    auto data = response["data"];
    long long positionId = data.value("positionId", 0LL);
    double openPrice = data.value("openPrice", 0.0);

    if (pPrice) *pPrice = openPrice;
    if (pFill) *pFill = std::abs(nAmount);

    // Map Zorro trade ID to cTrader position ID
    int tradeId = g_nextTradeId++;
    g_tradeMap[tradeId] = positionId;

    return tradeId;
}

DLLFUNC int BrokerTrade(int nTradeID, double* pOpen, double* pClose,
    double* pCost, double* pProfit) {

    if (!g_connected || nTradeID <= 0) return 0;

    // Find cTrader position ID
    auto it = g_tradeMap.find(nTradeID);
    if (it == g_tradeMap.end()) {
        return 0;  // Trade not found
    }

    long long positionId = it->second;

    // Get all positions
    json response = SendRequest("GET_POSITIONS");
    if (response.empty() || !response.value("success", false)) {
        return 0;
    }

    auto positions = response["data"]["positions"];
    for (auto& pos : positions) {
        if (pos.value("id", 0LL) == positionId) {
            if (pOpen) *pOpen = pos.value("openPrice", 0.0);
            if (pClose) *pClose = pos.value("currentPrice", 0.0);
            if (pProfit) *pProfit = pos.value("profit", 0.0);
            if (pCost) {
                double swap = pos.value("swap", 0.0);
                double commission = pos.value("commission", 0.0);
                *pCost = swap + commission;
            }

            // Return amount: positive for long, negative for short
            double volume = pos.value("volume", 0.0);
            std::string type = pos.value("type", "BUY");
            int amount = (int)(volume * 10000);  // Convert lots to Zorro units
            return (type == "BUY") ? amount : -amount;
        }
    }

    // Not in open positions - check if closed
    json histResponse = SendRequest("GET_HISTORY_TRADES", {});
    if (histResponse.value("success", false)) {
        auto trades = histResponse["data"]["trades"];
        for (auto& trade : trades) {
            if (trade.value("id", 0LL) == positionId) {
                if (pOpen) *pOpen = trade.value("openPrice", 0.0);
                if (pClose) *pClose = trade.value("closePrice", 0.0);
                if (pProfit) *pProfit = trade.value("profit", 0.0);
                if (pCost) {
                    double swap = trade.value("swap", 0.0);
                    double commission = trade.value("commission", 0.0);
                    *pCost = swap + commission;
                }
                // Trade is closed
                g_tradeMap.erase(it);
                return 0;
            }
        }
    }

    return 0;  // Position not found
}

DLLFUNC int BrokerStop(int nTradeID, double dStop) {
    if (!g_connected || nTradeID <= 0) return 0;

    auto it = g_tradeMap.find(nTradeID);
    if (it == g_tradeMap.end()) return 0;

    json response = SendRequest("MODIFY", {
        {"positionId", it->second},
        {"stopLoss", dStop}
    });

    if (response.empty() || !response.value("success", false)) {
        return 0;
    }

    return nTradeID;  // Success
}

DLLFUNC int BrokerSell(int nTradeID, int nAmount) {
    if (!g_connected || nTradeID <= 0) return 0;

    auto it = g_tradeMap.find(nTradeID);
    if (it == g_tradeMap.end()) return 0;

    // Close the position (partial close not supported in basic cTrader API)
    json response = SendRequest("CLOSE", {
        {"positionId", it->second}
    });

    if (response.empty() || !response.value("success", false)) {
        std::string err = response.value("error", "Close failed");
        LogError(err.c_str());
        return 0;
    }

    // Remove from map
    g_tradeMap.erase(it);
    return nTradeID;  // Success
}

DLLFUNC double BrokerCommand(int Command, DWORD dwParameter) {
    switch (Command) {
        case GET_MAXTICKS:
            return 10000;  // Max history bars

        case GET_MAXREQUESTS:
            return 10;  // Max concurrent requests

        case GET_LOCK:
            return 1;  // Thread-safe (we use mutex)

        case GET_PRICETYPE:
            return 1;  // 1 = ask price for opening longs

        case SET_PRICETYPE:
            return 1;

        case GET_VOLTYPE:
            return 0;  // 0 = lots

        case SET_VOLTYPE:
            return (double)dwParameter;

        case GET_COMPLIANCE:
            return 2;  // Hedging allowed (cTrader supports hedging)

        case GET_BROKERZONE:
            return 0;  // UTC

        case SET_DIAGNOSTICS:
            g_diagnostics = (dwParameter != 0);
            return 1;

        case GET_HEARTBEAT:
            return 60;  // Ping every 60 seconds

        case SET_HWND:
            return 1;

        default:
            return 0;
    }
}

// ============ DLL Entry Point ============

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID lpReserved) {
    switch (ul_reason_for_call) {
        case DLL_PROCESS_ATTACH:
            DisableThreadLibraryCalls(hModule);
            break;
        case DLL_PROCESS_DETACH:
            Disconnect();
            WSACleanup();
            break;
    }
    return TRUE;
}
