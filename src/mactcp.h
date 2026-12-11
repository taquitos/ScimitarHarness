#ifndef SCIMITAR_MACTCP_H
#define SCIMITAR_MACTCP_H

#include <Types.h>
#include <Devices.h>
#include <stdint.h>

#include "prefs.h"

/* Classic MacTCP (.IPP) driver csCodes */
enum {
    kTCPCreate       = 30,
    kTCPPassiveOpen  = 31,
    kTCPActiveOpen   = 32,
    kTCPSend         = 34,
    kTCPNoCopyRcv    = 35,
    kTCPRcvBfrReturn = 36,
    kTCPRcv          = 37,
    kTCPClose        = 38,
    kTCPAbort        = 39,
    kTCPStatus       = 40,
    kTCPRelease      = 41
};

/* Common MacTCP OSErr codes */
enum {
    kTCPInProgress           = 1,
    kTCPConnectionClosing    = -23008,
    kTCPCommandTimeout       = -23015,
    kTCPConnectionTerminated = -23016
};

typedef enum {
    SCIM_IDLE = 0,
    SCIM_CONNECTING,
    SCIM_CONNECT_WAIT,
    SCIM_SENDING,
    SCIM_SEND_WAIT,
    SCIM_RECEIVING
} ScimitarState;

typedef void (*ScimitarTokenCallback)(const char *text, short len, void *ctx);
typedef void (*ScimitarDoneCallback)(Boolean ok, const char *errMsg, void *ctx);

#define SCIM_MAX_HISTORY     8
#define SCIM_MAX_MSG_LEN     1024
#define SCIM_REQ_BUF_SIZE    16384
#define SCIM_LINE_BUF_SIZE   4096
#define SCIM_RX_CHUNK_SIZE   1024
#define SCIM_STREAM_BUF_SIZE 8192

typedef struct {
    char role[12];
    char text[SCIM_MAX_MSG_LEN];
} ScimitarMessage;

typedef struct {
    short         ippRefNum;
    Boolean       ippOpened;

    ScimitarState state;
    StreamPtr     stream;
    Ptr           streamBuf;
    TCPiopb       pb;
    wdsEntry      wds[2];

    ScimitarPrefs prefs;

    char          reqBuf[SCIM_REQ_BUF_SIZE];
    uint16_t      reqLen;
    uint16_t      reqSent;
    uint16_t      chunkLen;
    uint32_t      waitUntilTick;

    char          rxChunk[SCIM_RX_CHUNK_SIZE];
    char          lineBuf[SCIM_LINE_BUF_SIZE];
    short         lineLen;
    Boolean       inHeaders;
    int           httpStatus;
    Boolean       sseDone;
    Boolean       gotAnyToken;

    /* Partial UTF-8 carry across chunk boundaries */
    uint8_t       utf8Buf[4];
    short         utf8Len;
    short         utf8Need;

    /* Rolling conversation history */
    ScimitarMessage history[SCIM_MAX_HISTORY];
    short           historyCount;
    char            curReply[SCIM_MAX_MSG_LEN];
    short           curReplyLen;

    ScimitarTokenCallback onToken;
    ScimitarDoneCallback  onDone;
    void                 *cbCtx;
} ScimitarClient;

Boolean Scimitar_ParseIPv4(const char *str, ip_addr *outIP);
void    Scimitar_Init(ScimitarClient *c, const ScimitarPrefs *prefs,
                      ScimitarTokenCallback onToken,
                      ScimitarDoneCallback onDone, void *ctx);
void    Scimitar_ClearHistory(ScimitarClient *c);
Boolean Scimitar_StartChat(ScimitarClient *c, const char *prompt,
                           char *errOut, short errOutSize);
void    Scimitar_Poll(ScimitarClient *c);
void    Scimitar_Abort(ScimitarClient *c);
void    Scimitar_Shutdown(ScimitarClient *c);

#endif /* SCIMITAR_MACTCP_H */
