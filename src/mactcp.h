#ifndef SCIMITAR_MACTCP_H
#define SCIMITAR_MACTCP_H

#include <Types.h>
#include <Devices.h>
#include <stdint.h>

#include "prefs.h"

/* Official MacTCP csCodes (TCPCreate=30 .. TCPRelease=42) and OSErr codes
 * (inProgress=1, connectionClosing=-23005, connectionTerminated=-23012,
 * commandTimeout=-23016) are provided directly by <Devices.h>/<Multiverse.h>. */

typedef enum {
    SCIM_IDLE = 0,
    SCIM_CONNECTING,
    SCIM_CONNECT_WAIT,
    SCIM_SENDING,
    SCIM_SEND_WAIT,
    SCIM_RECEIVING
} ScimitarState;

typedef enum {
    SCIM_OP_CHAT = 0,
    SCIM_OP_COMPACT,
    SCIM_OP_TITLE,
    SCIM_OP_CHECK
} ScimitarOp;

typedef enum {
    SCIM_UI_READY = 0,
    SCIM_UI_CONNECTING,
    SCIM_UI_WORKING,
    SCIM_UI_THINKING,
    SCIM_UI_STREAMING,
    SCIM_UI_TOOL,
    SCIM_UI_COMPACTING,
    SCIM_UI_NAMING,
    SCIM_UI_ERROR
} ScimitarUIState;

typedef void (*ScimitarStateCallback)(ScimitarUIState uiState, uint32_t metric, void *ctx);
typedef void (*ScimitarTokenCallback)(const char *text, short len, void *ctx);
typedef void (*ScimitarDoneCallback)(Boolean ok, const char *errMsg, void *ctx);
typedef void (*ScimitarCompactCallback)(uint32_t beforeTokens, uint32_t afterTokens,
                                        Boolean ok, const char *errMsg,
                                        Boolean autoTriggered, void *ctx);
typedef void (*ScimitarTitleCallback)(const char *title, void *ctx);
typedef Boolean (*ScimitarToolCallback)(const char *toolName, const char *argsJSON,
                                        char *resultOut, short resultCap, void *ctx);

#define SCIM_MAX_HISTORY     16
#define SCIM_MAX_MSG_LEN     1280
#define SCIM_REQ_BUF_SIZE    16384
#define SCIM_LINE_BUF_SIZE   4096
#define SCIM_RX_CHUNK_SIZE   1024
#define SCIM_STREAM_BUF_SIZE 8192

#define SCIM_MAX_TOOL_CALLS  4
#define SCIM_TOOL_ID_MAX     40
#define SCIM_TOOL_NAME_MAX   32
#define SCIM_TOOL_ARGS_MAX   512

typedef struct {
    char    role[12];
    char    toolCallId[SCIM_TOOL_ID_MAX];
    char    toolName[SCIM_TOOL_NAME_MAX];
    uint8_t toolGroup;
    char    text[SCIM_MAX_MSG_LEN];
} ScimitarMessage;

typedef struct {
    char    id[SCIM_TOOL_ID_MAX];
    char    name[SCIM_TOOL_NAME_MAX];
    char    args[SCIM_TOOL_ARGS_MAX];
    short   argsLen;
} ScimitarPendingTool;

/* Per-chat exportable/importable conversation & token state */
typedef struct {
    ScimitarMessage history[SCIM_MAX_HISTORY];
    short           historyCount;
    Boolean         needsHarnessPrompt;
    uint32_t        usedTokens;
    uint32_t        lastServerTotalTokens;
    Boolean         hasServerUsage;
    uint16_t        compactionCount;
} ScimitarHistoryState;

typedef struct {
    short         ippRefNum;
    Boolean       ippOpened;

    ScimitarState state;
    ScimitarOp    activeOp;
    uint8_t       activeMode;   /* ScimitarCoachMode for current chat */
    StreamPtr     stream;
    Ptr           streamBuf;
    Boolean       streamReused;
    Boolean       connectRetried;
    ip_addr       activeRemoteIP;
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
    ScimitarUIState uiState;
    uint32_t      thinkingChars;
    uint32_t      streamChars;

    /* Partial UTF-8 carry across chunk boundaries */
    uint8_t       utf8Buf[4];
    short         utf8Len;
    short         utf8Need;

    /* Rolling conversation history for the active chat */
    ScimitarMessage history[SCIM_MAX_HISTORY];
    short           historyCount;
    char            curReply[SCIM_MAX_MSG_LEN];
    short           curReplyLen;

    /* Harness prompt injection + context/compaction/naming/tool tracking */
    Boolean         needsHarnessPrompt;
    Boolean         compactAutoTriggered;
    Boolean         hasPendingPrompt;
    char            pendingPrompt[SCIM_MAX_MSG_LEN];
    char            titlePrompt[384];
    uint32_t        usedTokens;
    uint32_t        baseTokens;
    uint32_t        lastServerTotalTokens;
    Boolean         hasServerUsage;
    uint32_t        compactBeforeTokens;
    uint16_t        compactionCount;

    /* Streaming tool_calls accumulator + multi-step agent loop state */
    ScimitarPendingTool pendingTools[SCIM_MAX_TOOL_CALLS];
    short               pendingToolCount;
    Boolean             finishReasonToolCalls;
    uint8_t             agentTurn;
    uint8_t             nextToolGroup;

    ScimitarStateCallback   onState;
    ScimitarTokenCallback   onToken;
    ScimitarDoneCallback    onDone;
    ScimitarCompactCallback onCompacted;
    ScimitarTitleCallback   onTitle;
    ScimitarToolCallback    onToolCall;
    void                   *cbCtx;
} ScimitarClient;

Boolean Scimitar_ParseIPv4(const char *str, ip_addr *outIP);
void    Scimitar_Init(ScimitarClient *c, const ScimitarPrefs *prefs,
                      ScimitarStateCallback onState,
                      ScimitarTokenCallback onToken,
                      ScimitarDoneCallback onDone,
                      ScimitarCompactCallback onCompacted,
                      ScimitarTitleCallback onTitle,
                      ScimitarToolCallback onToolCall, void *ctx);
void    Scimitar_ClearHistory(ScimitarClient *c);
void    Scimitar_ExportHistory(const ScimitarClient *c, ScimitarHistoryState *out);
void    Scimitar_ImportHistory(ScimitarClient *c, const ScimitarHistoryState *in);
Boolean Scimitar_StartChat(ScimitarClient *c, const char *prompt,
                           char *errOut, short errOutSize);
Boolean Scimitar_StartCompact(ScimitarClient *c, char *errOut, short errOutSize);
/* /check: ask the model (or the relay's critic) to verify the latest assistant
 * reply. The verifier's answer streams via onToken/onDone but is NOT stored
 * in c->history. focusClaim may be NULL/empty. */
Boolean Scimitar_SendCheck(ScimitarClient *c, const char *focusClaim,
                           char *errOut, short errOutSize);
Boolean Scimitar_StartTitle(ScimitarClient *c, const char *firstPrompt,
                            char *errOut, short errOutSize);
void    Scimitar_MakeFallbackTitle(const char *prompt, char *out, short outSize);
void    Scimitar_GetContextStats(const ScimitarClient *c,
                                 uint32_t *usedOut, uint32_t *totalOut,
                                 uint32_t *freeOut, uint16_t *pctOut);
void    Scimitar_RefreshContextEstimate(ScimitarClient *c);
void    Scimitar_Poll(ScimitarClient *c);
void    Scimitar_Abort(ScimitarClient *c);
void    Scimitar_Shutdown(ScimitarClient *c);

#endif /* SCIMITAR_MACTCP_H */
