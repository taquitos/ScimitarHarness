#include "mactcp.h"

#include <Memory.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

/* Verify exact 68k MacTCP parameter block offsets at compile time */
_Static_assert(offsetof(TCPiopb, ioResult) == 0x10, "ioResult offset");
_Static_assert(offsetof(TCPiopb, ioCRefNum) == 0x18, "ioCRefNum offset");
_Static_assert(offsetof(TCPiopb, csCode) == 0x1A, "csCode offset");
_Static_assert(offsetof(TCPiopb, tcpStream) == 0x1C, "tcpStream offset");
_Static_assert(offsetof(TCPiopb, csParam) == 0x20, "csParam offset");
_Static_assert(offsetof(TCPiopb, csParam.open.remoteHost) == 0x24, "remoteHost offset");
_Static_assert(offsetof(TCPiopb, csParam.open.remotePort) == 0x28, "remotePort offset");
_Static_assert(offsetof(TCPiopb, csParam.open.localHost) == 0x2A, "localHost offset");
_Static_assert(offsetof(TCPiopb, csParam.open.localPort) == 0x2E, "localPort offset");
_Static_assert(offsetof(TCPiopb, csParam.send.wdsPtr) == 0x26, "wdsPtr offset");
_Static_assert(offsetof(TCPiopb, csParam.receive.rcvBuff) == 0x24, "rcvBuff offset");
_Static_assert(offsetof(TCPiopb, csParam.receive.rcvBuffLen) == 0x28, "rcvBuffLen offset");
_Static_assert(sizeof(wdsEntry) == 6, "wdsEntry size");

Boolean Scimitar_ParseIPv4(const char *str, ip_addr *outIP)
{
    unsigned int a, b, c, d;
    char tail;
    if (!str || !outIP) return false;
    if (sscanf(str, "%u.%u.%u.%u%c", &a, &b, &c, &d, &tail) != 4) return false;
    if (a > 255 || b > 255 || c > 255 || d > 255) return false;
    *outIP = ((ip_addr)a << 24) | ((ip_addr)b << 16) | ((ip_addr)c << 8) | (ip_addr)d;
    return true;
}

static Boolean EnsureIPP(ScimitarClient *c, char *errOut, short errOutSize)
{
    OSErr err;
    if (c->ippOpened) return true;
    err = OpenDriver("\p.IPP", &c->ippRefNum);
    if (err != noErr) {
        if (errOut && errOutSize > 0) {
            snprintf(errOut, errOutSize,
                     "OpenDriver(.IPP) failed (%d). Check TCP/IP control panel.", (int)err);
        }
        return false;
    }
    c->ippOpened = true;
    return true;
}

static void ResetStreamConn(ScimitarClient *c, Boolean abortOnly)
{
    TCPiopb ctl;

    if (!c->stream) {
        c->state = SCIM_IDLE;
        return;
    }

    if (!abortOnly) {
        memset(&ctl, 0, sizeof(ctl));
        ctl.ioCRefNum = c->ippRefNum;
        ctl.csCode = TCPClose;
        ctl.tcpStream = c->stream;
        ctl.csParam.close.ulpTimeoutValue = 2;
        ctl.csParam.close.ulpTimeoutAction = 1;
        ctl.csParam.close.validityFlags = (int8_t)0xC0;
        PBControlSync((ParmBlkPtr)&ctl);
    }

    /*
     * Always TCPAbort after closing so Open Transport's MacTCP compatibility
     * layer immediately resets the stream back to CLOSED for reuse without
     * accumulating TIME_WAIT / half-open endpoints (-23009).
     */
    memset(&ctl, 0, sizeof(ctl));
    ctl.ioCRefNum = c->ippRefNum;
    ctl.csCode = TCPAbort;
    ctl.tcpStream = c->stream;
    PBControlSync((ParmBlkPtr)&ctl);

    {
        unsigned long deadline = TickCount() + 60;
        while (c->pb.ioResult == inProgress && TickCount() < deadline) {
            /* Wait briefly for any pending async PB to finish */
        }
    }

    c->state = SCIM_IDLE;
}

static void DestroyStream(ScimitarClient *c)
{
    TCPiopb ctl;

    if (c->stream) {
        ResetStreamConn(c, true);
        memset(&ctl, 0, sizeof(ctl));
        ctl.ioCRefNum = c->ippRefNum;
        ctl.csCode = TCPRelease;
        ctl.tcpStream = c->stream;
        PBControlSync((ParmBlkPtr)&ctl);
        c->stream = 0;
    }
    if (c->streamBuf) {
        DisposePtr(c->streamBuf);
        c->streamBuf = NULL;
    }
    c->state = SCIM_IDLE;
}

static void PushHistory(ScimitarClient *c, const char *role, const char *text)
{
    short idx;
    if (!text || !text[0]) return;
    if (c->historyCount >= SCIM_MAX_HISTORY) {
        memmove(&c->history[0], &c->history[1],
                sizeof(ScimitarMessage) * (SCIM_MAX_HISTORY - 1));
        c->historyCount = SCIM_MAX_HISTORY - 1;
    }
    idx = c->historyCount++;
    strncpy(c->history[idx].role, role, sizeof(c->history[idx].role) - 1);
    c->history[idx].role[sizeof(c->history[idx].role) - 1] = '\0';
    strncpy(c->history[idx].text, text, sizeof(c->history[idx].text) - 1);
    c->history[idx].text[sizeof(c->history[idx].text) - 1] = '\0';
}

static void AppendJSONString(char *dst, short cap, short *pos, const char *src)
{
    const unsigned char *p = (const unsigned char *)src;
    if (*pos + 2 >= cap) return;
    dst[(*pos)++] = '"';
    while (*p && *pos + 8 < cap) {
        unsigned char ch = *p++;
        if (ch == '"' || ch == '\\') {
            dst[(*pos)++] = '\\';
            dst[(*pos)++] = (char)ch;
        } else if (ch == '\r' || ch == '\n') {
            dst[(*pos)++] = '\\';
            dst[(*pos)++] = 'n';
        } else if (ch == '\t') {
            dst[(*pos)++] = '\\';
            dst[(*pos)++] = 't';
        } else if (ch >= 0x20 && ch < 0x7F) {
            dst[(*pos)++] = (char)ch;
        } else if (ch >= 0x80) {
            if (ch == 0xD2 || ch == 0xD3) {
                dst[(*pos)++] = '\\';
                dst[(*pos)++] = '"';
            } else if (ch == 0xD4 || ch == 0xD5) {
                dst[(*pos)++] = '\'';
            } else if (ch == 0xD0 || ch == 0xD1) {
                dst[(*pos)++] = '-';
            } else {
                dst[(*pos)++] = ' ';
            }
        }
    }
    if (*pos + 1 < cap) dst[(*pos)++] = '"';
}

static void AppendLiteral(char *dst, short cap, short *pos, const char *s)
{
    while (*s && *pos + 1 < cap) {
        dst[(*pos)++] = *s++;
    }
}

static Boolean BuildHTTPRequest(ScimitarClient *c)
{
    static char body[SCIM_REQ_BUF_SIZE - 768];
    char numBuf[32];
    short bpos = 0;
    short cap = (short)sizeof(body) - 1;
    short i;
    Boolean firstMsg = true;
    int hdrLen;
    const char *path = c->prefs.path[0] == '/' ? c->prefs.path : "/v1/chat/completions";

    AppendLiteral(body, cap, &bpos, "{\"model\":");
    AppendJSONString(body, cap, &bpos, c->prefs.model);

    snprintf(numBuf, sizeof(numBuf), ",\"stream\":true,\"max_tokens\":%u",
             (unsigned)(c->prefs.maxTokens ? c->prefs.maxTokens : 512));
    AppendLiteral(body, cap, &bpos, numBuf);

    if (c->prefs.reasoningEffort[0]) {
        AppendLiteral(body, cap, &bpos, ",\"reasoning_effort\":");
        AppendJSONString(body, cap, &bpos, c->prefs.reasoningEffort);
    }

    AppendLiteral(body, cap, &bpos, ",\"messages\":[");

    if (c->prefs.systemPrompt[0]) {
        AppendLiteral(body, cap, &bpos, "{\"role\":\"system\",\"content\":");
        AppendJSONString(body, cap, &bpos, c->prefs.systemPrompt);
        AppendLiteral(body, cap, &bpos, "}");
        firstMsg = false;
    }

    for (i = 0; i < c->historyCount; i++) {
        if (!firstMsg) AppendLiteral(body, cap, &bpos, ",");
        AppendLiteral(body, cap, &bpos, "{\"role\":");
        AppendJSONString(body, cap, &bpos, c->history[i].role);
        AppendLiteral(body, cap, &bpos, ",\"content\":");
        AppendJSONString(body, cap, &bpos, c->history[i].text);
        AppendLiteral(body, cap, &bpos, "}");
        firstMsg = false;
    }
    AppendLiteral(body, cap, &bpos, "]}");
    body[bpos] = '\0';

    if (c->prefs.apiKey[0]) {
        hdrLen = snprintf(
            c->reqBuf, sizeof(c->reqBuf),
            "POST %s HTTP/1.0\r\n"
            "Host: %s:%u\r\n"
            "Authorization: Bearer %s\r\n"
            "Content-Type: application/json\r\n"
            "Content-Length: %d\r\n"
            "Connection: close\r\n"
            "\r\n",
            path, c->prefs.host, (unsigned)c->prefs.port,
            c->prefs.apiKey, (int)bpos);
    } else {
        hdrLen = snprintf(
            c->reqBuf, sizeof(c->reqBuf),
            "POST %s HTTP/1.0\r\n"
            "Host: %s:%u\r\n"
            "Content-Type: application/json\r\n"
            "Content-Length: %d\r\n"
            "Connection: close\r\n"
            "\r\n",
            path, c->prefs.host, (unsigned)c->prefs.port, (int)bpos);
    }

    if (hdrLen <= 0 || hdrLen + bpos >= (int)sizeof(c->reqBuf)) {
        return false;
    }
    memcpy(c->reqBuf + hdrLen, body, (size_t)bpos);
    c->reqLen = (uint16_t)(hdrLen + bpos);
    return true;
}

static void EmitMacCodepoint(char *out, short outCap, short *outLen, uint32_t cp)
{
    if (*outLen + 4 >= outCap) return;
    if (cp == '\n') {
        out[(*outLen)++] = '\r'; /* Classic Mac TextEdit uses CR */
    } else if (cp == '\r') {
        /* ignore CR/LF duplicate */
    } else if (cp == '\t') {
        out[(*outLen)++] = ' ';
        out[(*outLen)++] = ' ';
    } else if (cp >= 0x20 && cp <= 0x7E) {
        out[(*outLen)++] = (char)cp;
    } else if (cp == 0x00A0) {
        out[(*outLen)++] = ' ';
    } else if (cp == 0x2018 || cp == 0x2019) {
        out[(*outLen)++] = '\'';
    } else if (cp == 0x201C || cp == 0x201D) {
        out[(*outLen)++] = '"';
    } else if (cp == 0x2013) {
        out[(*outLen)++] = '-';
    } else if (cp == 0x2014) {
        out[(*outLen)++] = '-';
        out[(*outLen)++] = '-';
    } else if (cp == 0x2026) {
        out[(*outLen)++] = '.';
        out[(*outLen)++] = '.';
        out[(*outLen)++] = '.';
    } else if (cp == 0x2022) {
        out[(*outLen)++] = '*';
    } else if (cp == 0x00E9) {
        out[(*outLen)++] = (char)0x8E; /* MacRoman e-acute */
    }
}

static int HexVal(char ch)
{
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
    return -1;
}

static void FeedUTF8Byte(ScimitarClient *c, uint8_t b, char *out, short outCap, short *outLen)
{
    if (b < 0x80) {
        c->utf8Len = 0;
        c->utf8Need = 0;
        EmitMacCodepoint(out, outCap, outLen, b);
        return;
    }
    if ((b & 0xE0) == 0xC0) {
        c->utf8Buf[0] = b; c->utf8Len = 1; c->utf8Need = 2;
    } else if ((b & 0xF0) == 0xE0) {
        c->utf8Buf[0] = b; c->utf8Len = 1; c->utf8Need = 3;
    } else if ((b & 0xF8) == 0xF0) {
        c->utf8Buf[0] = b; c->utf8Len = 1; c->utf8Need = 4;
    } else if ((b & 0xC0) == 0x80 && c->utf8Need > 0 && c->utf8Len < 4) {
        c->utf8Buf[c->utf8Len++] = b;
        if (c->utf8Len == c->utf8Need) {
            uint32_t cp = 0;
            if (c->utf8Need == 2) {
                cp = ((uint32_t)(c->utf8Buf[0] & 0x1F) << 6) | (c->utf8Buf[1] & 0x3F);
            } else if (c->utf8Need == 3) {
                cp = ((uint32_t)(c->utf8Buf[0] & 0x0F) << 12) |
                     ((uint32_t)(c->utf8Buf[1] & 0x3F) << 6) |
                     (c->utf8Buf[2] & 0x3F);
            } else if (c->utf8Need == 4) {
                cp = ((uint32_t)(c->utf8Buf[0] & 0x07) << 18) |
                     ((uint32_t)(c->utf8Buf[1] & 0x3F) << 12) |
                     ((uint32_t)(c->utf8Buf[2] & 0x3F) << 6) |
                     (c->utf8Buf[3] & 0x3F);
            }
            c->utf8Len = 0;
            c->utf8Need = 0;
            EmitMacCodepoint(out, outCap, outLen, cp);
        }
    } else {
        c->utf8Len = 0;
        c->utf8Need = 0;
    }
}

static const char *FindJSONKey(const char *start, const char *key)
{
    size_t klen = strlen(key);
    const char *p = start;
    Boolean inStr = false;
    while (*p) {
        if (*p == '"') {
            if (!inStr) {
                const char *q = p + 1;
                if (strncmp(q, key, klen) == 0 && q[klen] == '"') {
                    const char *after = q + klen + 1;
                    while (*after == ' ' || *after == '\t') after++;
                    if (*after == ':') {
                        after++;
                        while (*after == ' ' || *after == '\t') after++;
                        return after;
                    }
                }
                inStr = true;
            } else {
                inStr = false;
            }
            p++;
        } else if (inStr && *p == '\\' && p[1]) {
            p += 2;
        } else {
            p++;
        }
    }
    return NULL;
}

static void NotifyState(ScimitarClient *c, ScimitarUIState st, uint32_t metric)
{
    c->uiState = st;
    if (c->onState) {
        c->onState(st, metric, c->cbCtx);
    }
}

static void HandleSSELine(ScimitarClient *c, const char *line)
{
    const char *p = line;
    const char *delta;
    const char *content;
    const char *reasoning;
    char decoded[1024];
    short dlen = 0;

    if (strncmp(p, "data:", 5) != 0) return;
    p += 5;
    while (*p == ' ' || *p == '\t') p++;
    if (strncmp(p, "[DONE]", 6) == 0) {
        c->sseDone = true;
        return;
    }

    delta = FindJSONKey(p, "delta");
    if (!delta || *delta != '{') return;

    /* Detect reasoning / thinking tokens before or alongside content */
    reasoning = FindJSONKey(delta + 1, "reasoning_content");
    if (!reasoning || *reasoning != '"') {
        reasoning = FindJSONKey(delta + 1, "reasoning");
    }
    if (reasoning && *reasoning == '"' && reasoning[1] != '"') {
        const char *rp = reasoning + 1;
        uint32_t rlen = 0;
        while (*rp && *rp != '"') {
            if (*rp == '\\' && rp[1]) { rp += 2; rlen++; }
            else { rp++; rlen++; }
        }
        if (rlen > 0) {
            c->thinkingChars += rlen;
            if (!c->gotAnyToken) {
                NotifyState(c, SCIM_UI_THINKING, c->thinkingChars);
            }
        }
    }

    content = FindJSONKey(delta + 1, "content");
    if (!content || *content != '"') return;

    p = content + 1;
    while (*p && *p != '"' && dlen < (short)sizeof(decoded) - 4) {
        if (*p == '\\' && p[1]) {
            p++;
            switch (*p) {
            case '"':  EmitMacCodepoint(decoded, sizeof(decoded), &dlen, '"'); p++; break;
            case '\\': EmitMacCodepoint(decoded, sizeof(decoded), &dlen, '\\'); p++; break;
            case '/':  EmitMacCodepoint(decoded, sizeof(decoded), &dlen, '/'); p++; break;
            case 'n':  EmitMacCodepoint(decoded, sizeof(decoded), &dlen, '\n'); p++; break;
            case 'r':  p++; break;
            case 't':  EmitMacCodepoint(decoded, sizeof(decoded), &dlen, '\t'); p++; break;
            case 'b':  p++; break;
            case 'f':  p++; break;
            case 'u':
                if (p[1] && p[2] && p[3] && p[4]) {
                    int h0 = HexVal(p[1]), h1 = HexVal(p[2]),
                        h2 = HexVal(p[3]), h3 = HexVal(p[4]);
                    if (h0 >= 0 && h1 >= 0 && h2 >= 0 && h3 >= 0) {
                        uint32_t cp = (uint32_t)((h0 << 12) | (h1 << 8) | (h2 << 4) | h3);
                        EmitMacCodepoint(decoded, sizeof(decoded), &dlen, cp);
                    }
                    p += 5;
                } else {
                    p++;
                }
                break;
            default:
                EmitMacCodepoint(decoded, sizeof(decoded), &dlen, (uint8_t)*p);
                p++;
                break;
            }
        } else {
            FeedUTF8Byte(c, (uint8_t)*p, decoded, sizeof(decoded), &dlen);
            p++;
        }
    }

    if (dlen > 0) {
        short copyLen = dlen;
        c->gotAnyToken = true;
        c->streamChars += (uint32_t)dlen;
        NotifyState(c, SCIM_UI_STREAMING, c->streamChars);
        if (c->curReplyLen + copyLen >= (short)sizeof(c->curReply) - 1) {
            copyLen = (short)(sizeof(c->curReply) - 1 - c->curReplyLen);
        }
        if (copyLen > 0) {
            memcpy(c->curReply + c->curReplyLen, decoded, (size_t)copyLen);
            c->curReplyLen += copyLen;
            c->curReply[c->curReplyLen] = '\0';
        }
        if (c->onToken) {
            c->onToken(decoded, dlen, c->cbCtx);
        }
    }
}

static void ProcessLine(ScimitarClient *c)
{
    c->lineBuf[c->lineLen] = '\0';
    if (c->inHeaders) {
        if (c->httpStatus == 0 && strncmp(c->lineBuf, "HTTP/", 5) == 0) {
            const char *sp = strchr(c->lineBuf, ' ');
            if (sp) sscanf(sp + 1, "%d", &c->httpStatus);
        }
        if (c->lineLen == 0) {
            c->inHeaders = false;
        }
    } else if (c->httpStatus == 200) {
        HandleSSELine(c, c->lineBuf);
    }
    c->lineLen = 0;
}

static void FeedIncomingBytes(ScimitarClient *c, const char *data, short len)
{
    short i;
    for (i = 0; i < len; i++) {
        char ch = data[i];
        if (ch == '\r') continue;
        if (ch == '\n') {
            ProcessLine(c);
        } else if (c->lineLen < SCIM_LINE_BUF_SIZE - 1) {
            c->lineBuf[c->lineLen++] = ch;
        }
    }
}

static void IssueNextSendChunk(ScimitarClient *c)
{
    uint16_t rem = (uint16_t)(c->reqLen - c->reqSent);
    c->chunkLen = (rem > 480) ? 480 : rem;

    c->wds[0].length = c->chunkLen;
    c->wds[0].ptr = c->reqBuf + c->reqSent;
    c->wds[1].length = 0;
    c->wds[1].ptr = NULL;

    memset(&c->pb, 0, sizeof(c->pb));
    c->pb.ioCRefNum = c->ippRefNum;
    c->pb.csCode = TCPSend;
    c->pb.tcpStream = c->stream;
    c->pb.csParam.send.ulpTimeoutValue = 20;
    c->pb.csParam.send.ulpTimeoutAction = 1;
    c->pb.csParam.send.validityFlags = (int8_t)0xC0;
    c->pb.csParam.send.pushFlag = true;
    c->pb.csParam.send.wdsPtr = (Ptr)c->wds;
    c->pb.ioResult = inProgress;

    c->state = SCIM_SENDING;
    PBControlAsync((ParmBlkPtr)&c->pb);
}

static void IssueNextRecv(ScimitarClient *c)
{
    memset(&c->pb, 0, sizeof(c->pb));
    c->pb.ioCRefNum = c->ippRefNum;
    c->pb.csCode = TCPRcv;
    c->pb.tcpStream = c->stream;
    c->pb.csParam.receive.commandTimeoutValue = 30;
    c->pb.csParam.receive.rcvBuff = c->rxChunk;
    c->pb.csParam.receive.rcvBuffLen = SCIM_RX_CHUNK_SIZE;
    c->pb.ioResult = inProgress;
    PBControlAsync((ParmBlkPtr)&c->pb);
}

static void FinishStream(ScimitarClient *c, Boolean ok, const char *errMsg)
{
    if (c->lineLen > 0 && !c->inHeaders && c->httpStatus == 200) {
        ProcessLine(c);
    }
    if (ok && c->curReplyLen > 0) {
        PushHistory(c, "assistant", c->curReply);
    }
    ResetStreamConn(c, !ok);
    NotifyState(c, ok ? SCIM_UI_READY : SCIM_UI_ERROR, c->streamChars);
    if (c->onDone) {
        c->onDone(ok, errMsg, c->cbCtx);
    }
}

void Scimitar_Init(ScimitarClient *c, const ScimitarPrefs *prefs,
                   ScimitarStateCallback onState,
                   ScimitarTokenCallback onToken,
                   ScimitarDoneCallback onDone, void *ctx)
{
    memset(c, 0, sizeof(*c));
    c->prefs = *prefs;
    c->uiState = SCIM_UI_READY;
    c->onState = onState;
    c->onToken = onToken;
    c->onDone = onDone;
    c->cbCtx = ctx;
}

void Scimitar_ClearHistory(ScimitarClient *c)
{
    c->historyCount = 0;
}

Boolean Scimitar_StartChat(ScimitarClient *c, const char *prompt,
                           char *errOut, short errOutSize)
{
    ip_addr remoteIP;
    TCPiopb createPB;
    OSErr err;

    if (c->state != SCIM_IDLE) {
        if (errOut) snprintf(errOut, errOutSize, "Already busy.");
        return false;
    }
    if (!Scimitar_ParseIPv4(c->prefs.host, &remoteIP)) {
        if (errOut) {
            snprintf(errOut, errOutSize,
                     "Invalid IPv4 host '%s' (open File -> Settings).", c->prefs.host);
        }
        return false;
    }
    if (!EnsureIPP(c, errOut, errOutSize)) {
        return false;
    }

    PushHistory(c, "user", prompt);
    if (!BuildHTTPRequest(c)) {
        if (errOut) snprintf(errOut, errOutSize, "Request too large.");
        return false;
    }

    /* Reuse one MacTCP stream across turns so Open Transport never runs out of streams */
    if (!c->stream) {
        if (!c->streamBuf) {
            c->streamBuf = NewPtr(SCIM_STREAM_BUF_SIZE);
            if (!c->streamBuf) {
                if (errOut) snprintf(errOut, errOutSize, "Out of memory for TCP buffer.");
                return false;
            }
        }

        memset(&createPB, 0, sizeof(createPB));
        createPB.ioCRefNum = c->ippRefNum;
        createPB.csCode = TCPCreate;
        createPB.csParam.create.rcvBuff = c->streamBuf;
        createPB.csParam.create.rcvBuffLen = SCIM_STREAM_BUF_SIZE;
        err = PBControlSync((ParmBlkPtr)&createPB);
        if (err != noErr) {
            DisposePtr(c->streamBuf);
            c->streamBuf = NULL;
            if (errOut) snprintf(errOut, errOutSize, "TCPCreate failed (%d).", (int)err);
            return false;
        }
        c->stream = createPB.tcpStream;
    }

    c->reqSent = 0;
    c->chunkLen = 0;
    c->waitUntilTick = 0;
    c->lineLen = 0;
    c->inHeaders = true;
    c->httpStatus = 0;
    c->sseDone = false;
    c->gotAnyToken = false;
    c->thinkingChars = 0;
    c->streamChars = 0;
    c->utf8Len = 0;
    c->utf8Need = 0;
    c->curReplyLen = 0;
    c->curReply[0] = '\0';

    memset(&c->pb, 0, sizeof(c->pb));
    c->pb.ioCRefNum = c->ippRefNum;
    c->pb.csCode = TCPActiveOpen;
    c->pb.tcpStream = c->stream;
    c->pb.csParam.open.ulpTimeoutValue = 20;
    c->pb.csParam.open.ulpTimeoutAction = 1;
    c->pb.csParam.open.validityFlags = (int8_t)0xC0;
    c->pb.csParam.open.remoteHost = remoteIP;
    c->pb.csParam.open.remotePort = c->prefs.port;
    c->pb.ioResult = inProgress;

    c->state = SCIM_CONNECTING;
    NotifyState(c, SCIM_UI_CONNECTING, 0);
    PBControlAsync((ParmBlkPtr)&c->pb);
    return true;
}

void Scimitar_Poll(ScimitarClient *c)
{
    OSErr res;
    char msg[96];

    if (c->state == SCIM_IDLE) return;

    if (c->state == SCIM_CONNECT_WAIT || c->state == SCIM_SEND_WAIT) {
        if ((int32_t)(TickCount() - c->waitUntilTick) < 0) return;
        IssueNextSendChunk(c);
        return;
    }

    res = c->pb.ioResult;
    if (res == inProgress) return;

    switch (c->state) {
    case SCIM_CONNECTING:
        if (res != noErr) {
            if (res == invalidStreamPtr || res == connectionExists) {
                DestroyStream(c);
            }
            snprintf(msg, sizeof(msg), "Connect failed (%d) to %s:%u",
                     (int)res, c->prefs.host, (unsigned)c->prefs.port);
            FinishStream(c, false, msg);
            return;
        }
        /* Brief settle protects optimistic NAT routers whose connect() is async */
        c->waitUntilTick = TickCount() + 15;
        c->state = SCIM_CONNECT_WAIT;
        NotifyState(c, SCIM_UI_WORKING, 0);
        break;

    case SCIM_SENDING:
        if (res != noErr) {
            snprintf(msg, sizeof(msg), "Send failed (%d)", (int)res);
            FinishStream(c, false, msg);
            return;
        }
        c->reqSent = (uint16_t)(c->reqSent + c->chunkLen);
        if (c->reqSent < c->reqLen) {
            c->waitUntilTick = TickCount() + 3;
            c->state = SCIM_SEND_WAIT;
            return;
        }
        c->state = SCIM_RECEIVING;
        IssueNextRecv(c);
        break;

    case SCIM_RECEIVING:
        if (res == noErr || res == connectionClosing) {
            short got = (short)c->pb.csParam.receive.rcvBuffLen;
            if (got > 0) {
                FeedIncomingBytes(c, c->rxChunk, got);
            }
            if (c->sseDone || res == connectionClosing) {
                if (c->httpStatus != 0 && c->httpStatus != 200) {
                    snprintf(msg, sizeof(msg), "HTTP error %d", c->httpStatus);
                    FinishStream(c, false, msg);
                } else {
                    FinishStream(c, true, NULL);
                }
            } else {
                IssueNextRecv(c);
            }
        } else if (res == commandTimeout) {
            if (c->gotAnyToken) {
                IssueNextRecv(c);
            } else {
                FinishStream(c, false, "Timed out waiting for response.");
            }
        } else if (res == connectionTerminated) {
            if (c->gotAnyToken || c->sseDone) {
                FinishStream(c, true, NULL);
            } else {
                FinishStream(c, false, "Connection closed by server.");
            }
        } else {
            snprintf(msg, sizeof(msg), "Receive error (%d)", (int)res);
            FinishStream(c, false, msg);
        }
        break;

    default:
        break;
    }
}

void Scimitar_Abort(ScimitarClient *c)
{
    if (c->state == SCIM_IDLE) return;
    ResetStreamConn(c, true);
    NotifyState(c, SCIM_UI_READY, c->streamChars);
    if (c->onDone) {
        c->onDone(false, "Stopped.", c->cbCtx);
    }
}

void Scimitar_Shutdown(ScimitarClient *c)
{
    DestroyStream(c);
}
