// ======================================
// Zorro-cTrader Bridge DLL Header
// ======================================

#ifndef ZORRO_CTRADER_H
#define ZORRO_CTRADER_H

#ifdef _WIN32
    #ifdef ZORROCTRADER_EXPORTS
        #define DLLFUNC extern "C" __declspec(dllexport)
    #else
        #define DLLFUNC extern "C" __declspec(dllimport)
    #endif
#else
    #define DLLFUNC extern "C"
#endif

// Zorro broker plugin functions
DLLFUNC int BrokerOpen(char* Name, char* (*fpError)(char* Text), char* (*fpProgress)(int Progress));
DLLFUNC int BrokerLogin(char* User, char* Pwd, char* Type, char* Account);
DLLFUNC int BrokerTime(double* pTimeGMT);
DLLFUNC int BrokerAsset(char* Asset, double* pPrice, double* pSpread, double* pVolume, double* pPip, double* pPipCost, double* pLotAmount, double* pMarginCost, double* pRollLong, double* pRollShort);
DLLFUNC int BrokerHistory2(char* Asset, double tStart, double tEnd, int nTickMinutes, int nTicks, double* ticks);
DLLFUNC int BrokerBuy2(char* Asset, int nAmount, double dStopDist, double dLimit, double* pPrice, int* pFill);
DLLFUNC int BrokerTrade(int nTradeID, double* pOpen, double* pClose, double* pCost, double* pProfit);
DLLFUNC int BrokerStop(int nTradeID, double dStop);
DLLFUNC int BrokerSell(int nTradeID, int nAmount);
DLLFUNC double BrokerCommand(int Command, intptr_t dwParameter);

// Connection settings
#define DEFAULT_HOST "127.0.0.1"
#define DEFAULT_PORT 5555
#define BUFFER_SIZE 65536
#define TIMEOUT_MS 5000

// Zorro trade status flags
#define TRADE_OPEN     1
#define TRADE_CLOSED   2
#define TRADE_PENDING  4

// BrokerCommand codes (from Zorro)
#define GET_MAXTICKS       5
#define GET_MAXREQUESTS    6
#define GET_LOCK           7
#define GET_POSITION       8
#define GET_PRICETYPE      9
#define SET_PRICETYPE      10
#define GET_VOLTYPE        11
#define SET_VOLTYPE        12
#define GET_COMPLIANCE     14
#define SET_PATCH          16
#define GET_BROKERZONE     28
#define SET_HWND           23
#define GET_CALLBACK       36
#define SET_CCY            45
#define GET_HEARTBEAT      76
#define SET_LEVERAGE       83
#define GET_FUTURES        94
#define SET_DIAGNOSTICS    138

#endif // ZORRO_CTRADER_H
