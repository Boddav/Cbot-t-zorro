// ======================================
// Zorro-cTrader Bridge DLL
// TCP Client for cBot communication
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
#include "json.hpp"  // nlohmann/json header-only library

using json = nlohmann::json;

// ============ Global State ============

static SOCKET g_socket = INVALID_SOCKET;
static bool g_connected = false;
static char* (*g_fpError)(char* Text) = nullptr;
static char* (*g_fpProgress)(int Progress) = nullptr;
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
        g_fpError((char*)msg);
    }
}

static void LogProgress(const char* msg) {
    if (g_diagnostics && g_fpError) {
        g_fpError((char*)msg);
    }
}

static double OleTimeToUnix(double oleTime) {
    // OLE time: days since Dec 30, 1899
    // Unix time: seconds since Jan 1, 1970
    return (oleTime - 25569.0) * 86400.0;
}

static double UnixToOleTime(double unixTime) {
    return (unixTime / 86400.0) + 25569.0;
}

static std::string GenerateRequestId() {
    return std::to_string(++g_requestId);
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

    LogProgress(("Sent: " + msg).c_str());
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

    LogProgress(("Received: " + message).c_str());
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
    while (true) {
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

            // Handle async updates (ticks, etc.) - discard for now
            // Could implement callback mechanism later
        }
        catch (const std::exception& e) {
            LogError(("JSON parse error: " + std::string(e.what())).c_str());
            return json();
        }
    }
}

// ============ Zorro Broker Plugin Functions ============

DLLFUNC int BrokerOpen(char* Name, char* (*fpError)(char* Text), char* (*fpProgress)(int Progress)) {
    g_fpError = fpError;
    g_fpProgress = fpProgress;

    strcpy(Name, "cTrader");
    return 2;  // Version 2 (supports BrokerBuy2, BrokerHistory2)
}

DLLFUNC int BrokerLogin(char* User, char* Pwd, char* Type, char* Account) {
    // User = host:port or just password (use default host)
    // Account = will be filled with account info

    if (User && strlen(User) > 0) {
        std::string userStr(User);
        size_t colonPos = userStr.find(':');
        if (colonPos != std::string::npos) {
            g_host = userStr.substr(0, colonPos);
            g_port = std::stoi(userStr.substr(colonPos + 1));
        }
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

    if (Account) {
        sprintf(Account, "cTrader %.2f %s",
            data.value("balance", 0.0),
            g_account.c_str());
    }

    return 1;  // Login successful
}

DLLFUNC int BrokerTime(double* pTimeGMT) {
    if (!g_connected) return 0;

    json response = SendRequest("PING");
    if (response.empty() || !response.value("success", false)) {
        return 0;
    }

    // Parse ISO 8601 time from server
    std::string timeStr = response["data"].value("serverTime", "");
    if (!timeStr.empty() && pTimeGMT) {
        // Simple ISO time parsing
        struct tm tm = {};
        sscanf(timeStr.c_str(), "%d-%d-%dT%d:%d:%d",
            &tm.tm_year, &tm.tm_mon, &tm.tm_mday,
            &tm.tm_hour, &tm.tm_min, &tm.tm_sec);
        tm.tm_year -= 1900;
        tm.tm_mon -= 1;

        time_t unixTime = _mkgmtime(&tm);
        *pTimeGMT = UnixToOleTime((double)unixTime);
    }

    return 2;  // Connection OK, market open
}

DLLFUNC int BrokerAsset(char* Asset, double* pPrice, double* pSpread,
    double* pVolume, double* pPip, double* pPipCost,
    double* pLotAmount, double* pMarginCost,
    double* pRollLong, double* pRollShort) {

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

    // Get symbol info (cached if available)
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
        info.minVolume = infoData.value("minVolume", 1000.0);
        info.tickSize = infoData.value("tickSize", 0.00001);
        info.digits = infoData.value("digits", 5);
        info.valid = true;
        g_assetCache[symbol] = info;
    }

    auto& info = g_assetCache[symbol];

    if (pPip) *pPip = info.pipSize;
    if (pPipCost) *pPipCost = info.pipValue;
    if (pLotAmount) *pLotAmount = info.lotSize;
    if (pVolume) *pVolume = info.minVolume;

    // Margin and rollover not directly available, use defaults
    if (pMarginCost) *pMarginCost = 0;
    if (pRollLong) *pRollLong = 0;
    if (pRollShort) *pRollShort = 0;

    return 1;
}

DLLFUNC int BrokerHistory2(char* Asset, double tStart, double tEnd,
    int nTickMinutes, int nTicks, double* ticks) {

    if (!g_connected || !Asset || !ticks || nTicks <= 0) return 0;

    std::string symbol(Asset);

    // Map minutes to timeframe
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

    // Zorro expects: T[0], T[1], ..., T[N-1] where T[0] is oldest
    // Each tick: fOpen, fClose, fHigh, fLow, fVal (time), fVol
    for (auto it = bars.begin(); it != bars.end() && count < nTicks; ++it, ++count) {
        int idx = count * 6;

        // Parse time
        std::string timeStr = (*it).value("time", "");
        struct tm tm = {};
        sscanf(timeStr.c_str(), "%d-%d-%dT%d:%d:%d",
            &tm.tm_year, &tm.tm_mon, &tm.tm_mday,
            &tm.tm_hour, &tm.tm_min, &tm.tm_sec);
        tm.tm_year -= 1900;
        tm.tm_mon -= 1;
        time_t unixTime = _mkgmtime(&tm);

        ticks[idx + 0] = (*it).value("open", 0.0);    // fOpen
        ticks[idx + 1] = (*it).value("close", 0.0);   // fClose
        ticks[idx + 2] = (*it).value("high", 0.0);    // fHigh
        ticks[idx + 3] = (*it).value("low", 0.0);     // fLow
        ticks[idx + 4] = UnixToOleTime((double)unixTime);  // fVal (time as DATE)
        ticks[idx + 5] = (double)(*it).value("volume", 0);  // fVol
    }

    return count;
}

DLLFUNC int BrokerBuy2(char* Asset, int nAmount, double dStopDist,
    double dLimit, double* pPrice, int* pFill) {

    if (!g_connected || !Asset) return 0;

    std::string symbol(Asset);
    std::string cmd = (nAmount > 0) ? "BUY" : "SELL";
    double volume = std::abs(nAmount) / 10000.0;  // Zorro uses 10000 = 1 lot

    // Get current price for SL calculation
    double currentPrice = 0;
    if (dStopDist != 0) {
        json priceResp = SendRequest("GET_PRICE", {{"symbol", symbol}});
        if (priceResp.value("success", false)) {
            currentPrice = (nAmount > 0)
                ? priceResp["data"].value("ask", 0.0)
                : priceResp["data"].value("bid", 0.0);
        }
    }

    json params = {
        {"symbol", symbol},
        {"volume", volume},
        {"comment", "Zorro"}
    };

    // Calculate stop loss from distance
    if (dStopDist != 0 && currentPrice != 0) {
        double sl = (nAmount > 0)
            ? currentPrice - dStopDist
            : currentPrice + dStopDist;
        params["stopLoss"] = sl;
    }

    // Limit order
    if (dLimit != 0) {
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

    if (pPrice) *pPrice = data.value("openPrice", 0.0);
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

    // Get all positions and find ours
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

            // Return number of contracts (lots * 10000)
            double volume = pos.value("volume", 0.0);
            std::string type = pos.value("type", "BUY");
            int amount = (int)(volume * 10000);
            return (type == "BUY") ? amount : -amount;
        }
    }

    // Position not found in open positions - might be closed
    // Check history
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
                return 0;  // Position is closed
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

    return 1;
}

DLLFUNC int BrokerSell(int nTradeID, int nAmount) {
    if (!g_connected || nTradeID <= 0) return 0;

    auto it = g_tradeMap.find(nTradeID);
    if (it == g_tradeMap.end()) return 0;

    // If nAmount is 0, close the whole position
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
    return nTradeID;
}

DLLFUNC double BrokerCommand(int Command, intptr_t dwParameter) {
    switch (Command) {
        case GET_MAXTICKS:
            return 10000;  // Max history ticks

        case GET_MAXREQUESTS:
            return 10;  // Max concurrent requests

        case GET_LOCK:
            return 1;  // Thread-safe

        case GET_PRICETYPE:
            return 1;  // Ask price for opening

        case SET_PRICETYPE:
            return 1;

        case GET_VOLTYPE:
            return 0;  // Lots (not contracts)

        case SET_VOLTYPE:
            return dwParameter;

        case GET_COMPLIANCE:
            return 15;  // NFA compliant (FIFO, no hedging)

        case GET_BROKERZONE:
            return 0;  // UTC

        case SET_DIAGNOSTICS:
            g_diagnostics = (dwParameter != 0);
            return 1;

        case GET_HEARTBEAT:
            return 60;  // Heartbeat every 60 seconds

        case SET_HWND:
            return 1;

        default:
            return 0;
    }
}

// DLL Entry Point
BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID lpReserved) {
    switch (ul_reason_for_call) {
        case DLL_PROCESS_ATTACH:
            break;
        case DLL_PROCESS_DETACH:
            Disconnect();
            WSACleanup();
            break;
    }
    return TRUE;
}
