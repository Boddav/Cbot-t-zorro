// ======================================
// Zorro-cTrader Bridge DLL Header
// Based on official Zorro Broker Plugin API
// ======================================

#ifndef ZORRO_CTRADER_H
#define ZORRO_CTRADER_H

#include <windows.h>

#ifdef ZORROCTRADER_EXPORTS
    #define DLLFUNC extern "C" __declspec(dllexport)
#else
    #define DLLFUNC extern "C" __declspec(dllimport)
#endif

// Zorro DATE type (OLE Automation date)
typedef double DATE;

// T6 structure - Zorro's bar format for BrokerHistory2
// 6 doubles = 48 bytes per bar
#pragma pack(push, 1)
typedef struct T6 {
    DATE  time;      // UTC timestamp as OLE date
    float fOpen;     // Open price
    float fClose;    // Close price
    float fHigh;     // High price
    float fLow;      // Low price
    float fVal;      // Volume or other value
} T6;
#pragma pack(pop)

// Callback function types (from Zorro)
typedef int (__cdecl *FARPROC_ERROR)(const char* Text);
typedef int (__cdecl *FARPROC_PROGRESS)(const int Progress);

// ============ Broker Plugin Functions ============

// Called at startup - return broker name and version (2)
DLLFUNC int BrokerOpen(char* Name, FARPROC fpError, FARPROC fpProgress);

// Login/logout - returns 1 if logged in, 0 otherwise
DLLFUNC int BrokerLogin(char* User, char* Pwd, char* Type, char* Account);

// Get server time - returns 2 if market open, 1 if closed, 0 if error
DLLFUNC int BrokerTime(DATE* pTimeGMT);

// Get asset info - returns 1 on success, 0 on error
DLLFUNC int BrokerAsset(char* Asset,
    double* pPrice,      // Current ask price
    double* pSpread,     // Spread (ask - bid)
    double* pVolume,     // Minimum volume
    double* pPip,        // Pip size
    double* pPipCost,    // Pip cost per lot
    double* pMinAmount,  // Min lot size
    double* pMargin,     // Margin cost per lot
    double* pRollLong,   // Daily rollover long
    double* pRollShort); // Daily rollover short

// Get historical bars - returns number of bars, 0 on error
DLLFUNC int BrokerHistory2(char* Asset,
    DATE tStart,         // Start time (OLE date)
    DATE tEnd,           // End time (OLE date)
    int nTickMinutes,    // Bar period in minutes
    int nTicks,          // Max bars to return
    T6* ticks);          // Output array

// Place order - returns trade ID, or 0 on error
DLLFUNC int BrokerBuy2(char* Asset,
    int nAmount,         // Positive=buy, negative=sell, lots*10000
    double dStopDist,    // Stop distance, or 0, or -1 for closing
    double dLimit,       // Limit price, or 0
    double* pPrice,      // Filled price (output)
    int* pFill);         // Filled amount (output)

// Get trade status - returns lots (positive=long, negative=short), 0 if closed
DLLFUNC int BrokerTrade(int nTradeID,
    double* pOpen,       // Open price
    double* pClose,      // Current/close price
    double* pCost,       // Swap + commission
    double* pProfit);    // Current P/L

// Set stop loss - returns trade ID on success, 0 on error
DLLFUNC int BrokerStop(int nTradeID, double dStop);

// Close or reduce position - returns trade ID on success, 0 on error
DLLFUNC int BrokerSell(int nTradeID, int nAmount);

// Broker-specific commands
DLLFUNC double BrokerCommand(int Command, DWORD dwParameter);

// ============ Connection Settings ============

#define DEFAULT_HOST "127.0.0.1"
#define DEFAULT_PORT 5555
#define BUFFER_SIZE 65536
#define TIMEOUT_MS 5000

// ============ BrokerCommand Codes ============

#define GET_MAXTICKS        5    // Max history ticks
#define GET_MAXREQUESTS     6    // Max concurrent requests
#define GET_LOCK            7    // Thread-safe?
#define GET_POSITION        8    // Get net position
#define GET_PRICETYPE       9    // Price type for orders
#define SET_PRICETYPE      10
#define GET_VOLTYPE        11    // Volume type (lots vs contracts)
#define SET_VOLTYPE        12
#define GET_COMPLIANCE     14    // NFA compliance flags
#define SET_PATCH          16    // Patch mode
#define SET_HWND           23    // Window handle
#define GET_BROKERZONE     28    // Broker timezone
#define GET_CALLBACK       36    // Get callback function
#define SET_CCY            45    // Set currency
#define GET_HEARTBEAT      76    // Heartbeat interval
#define SET_LEVERAGE       83    // Set leverage
#define GET_FUTURES        94    // Futures mode
#define SET_DIAGNOSTICS   138    // Enable logging
#define SET_LIMIT         185    // Limit price
#define GET_BOOK          62     // Order book
#define GET_OPTIONS       64     // Options chain

// Compliance flags
#define COMPLIANCE_FIFO    1     // FIFO order closing
#define COMPLIANCE_HEDGING 2     // Hedging allowed
#define COMPLIANCE_POOLS   4     // Position pooling

#endif // ZORRO_CTRADER_H
