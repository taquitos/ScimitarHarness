#include "prefs.h"

#include <Files.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const unsigned char kPrefsFileName[] = "\pScimitarHarness Prefs";

/* Classic Mac Folder Manager constants */
#ifndef kOnSystemDisk
#define kOnSystemDisk ((int16_t)-32768)
#endif
#ifndef kPreferencesFolderType
#define kPreferencesFolderType 'pref'
#endif
#ifndef fsRdPerm
#define fsRdPerm 1
#endif
#ifndef fsWrPerm
#define fsWrPerm 2
#endif

void Prefs_ShortModelName(const char *fullModel, char *out, short outSize)
{
    const char *start;
    const char *slash;
    short n = 0;

    if (!out || outSize <= 1) return;
    if (!fullModel || !fullModel[0]) {
        strncpy(out, "Model", (size_t)(outSize - 1));
        out[outSize - 1] = '\0';
        return;
    }

    /* Strip leading provider/org prefix if present (e.g. "org/model-v1") */
    slash = strrchr(fullModel, '/');
    start = (slash && slash[1]) ? (slash + 1) : fullModel;

    /* Keep only the first token before '-', '_', ':', or whitespace */
    while (start[n] && n < outSize - 1) {
        char ch = start[n];
        if (ch == '-' || ch == '_' || ch == ':' || ch == ' ' || ch == '\t') {
            break;
        }
        out[n] = ch;
        n++;
    }
    if (n == 0) {
        strncpy(out, "Model", (size_t)(outSize - 1));
        out[outSize - 1] = '\0';
    } else {
        out[n] = '\0';
    }
}

const char *Prefs_ModeWireName(uint8_t mode)
{
    switch (mode) {
    case SCIM_MODE_SOCRATIC:  return "socratic";
    case SCIM_MODE_SPARRING:  return "sparring";
    case SCIM_MODE_REFERENCE: return "reference";
    default:                  return "coach";
    }
}

const char *Prefs_ModeDisplayName(uint8_t mode)
{
    switch (mode) {
    case SCIM_MODE_SOCRATIC:  return "Socratic";
    case SCIM_MODE_SPARRING:  return "Sparring";
    case SCIM_MODE_REFERENCE: return "Reference";
    default:                  return "Coach";
    }
}

const char *Prefs_ModeShortName(uint8_t mode)
{
    switch (mode) {
    case SCIM_MODE_SOCRATIC:  return "Socratic";
    case SCIM_MODE_SPARRING:  return "Sparring";
    case SCIM_MODE_REFERENCE: return "Ref";
    default:                  return "Coach";
    }
}

static int ModeCaseEq(const char *a, size_t alen, const char *b)
{
    size_t i;
    if (strlen(b) != alen) return 0;
    for (i = 0; i < alen; i++) {
        char ca = a[i], cb = b[i];
        if (ca >= 'A' && ca <= 'Z') ca = (char)(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z') cb = (char)(cb - 'A' + 'a');
        if (ca != cb) return 0;
    }
    return 1;
}

Boolean Prefs_ParseMode(const char *str, uint8_t *outMode)
{
    size_t len;
    if (!str) return false;
    while (*str == ' ' || *str == '\t' || *str == '\r' || *str == '\n') str++;
    len = strlen(str);
    while (len > 0 && (str[len - 1] == ' ' || str[len - 1] == '\t' ||
                       str[len - 1] == '\r' || str[len - 1] == '\n')) len--;
    if (len == 0) return false;
    if (ModeCaseEq(str, len, "coach"))          { if (outMode) *outMode = SCIM_MODE_COACH;     return true; }
    if (ModeCaseEq(str, len, "socratic"))       { if (outMode) *outMode = SCIM_MODE_SOCRATIC;  return true; }
    if (ModeCaseEq(str, len, "sparring"))       { if (outMode) *outMode = SCIM_MODE_SPARRING;  return true; }
    if (ModeCaseEq(str, len, "reference") ||
        ModeCaseEq(str, len, "ref"))            { if (outMode) *outMode = SCIM_MODE_REFERENCE; return true; }
    return false;
}

void Prefs_SetDefaults(ScimitarPrefs *p)
{
    memset(p, 0, sizeof(*p));
    strncpy(p->host, "192.168.1.100", sizeof(p->host) - 1);
    p->port = 18006;
    strncpy(p->path, "/v1/chat/completions", sizeof(p->path) - 1);
    strncpy(p->model, "local-model", sizeof(p->model) - 1);
    p->apiKey[0] = '\0';
    p->reasoningEffort[0] = '\0';
    p->maxTokens = 512;
    p->contextWindow = 32768;
    p->autoCompactPct = 75;
    p->toolsEnabled = true;
    p->autoApproveWrites = false;
    p->memoryEnabled = true;
    p->maxAgentTurns = 6;
    p->defaultMode = SCIM_MODE_COACH;
    p->evidenceTagsEnabled = true;
    strncpy(p->systemPrompt,
            "You are a concise, thoughtful assistant in a classic Macintosh app (640x360 screen). "
            "Reply in plain English text with zero markdown (no **bold** or bullets), stay under "
            "65 words by default, and favor real insight over filler.",
            sizeof(p->systemPrompt) - 1);
    strncpy(p->harnessPrompt,
            "Session context: ScimitarHarness on a classic 68k Macintosh (640x360 screen). "
            "Default to high-signal brevity: answer directly in 2-3 short plain-text English "
            "sentences (under 65 words total, zero markdown -- no **bold**, *italics*, tables, "
            "or code fences -- and no preamble fluff, unrequested lists, or sign-off filler) "
            "unless asked for depth. Ask at most one short follow-up question when natural "
            "(without spoiling it in a hint), and make it count: spark a teaching moment, "
            "cause-and-effect insight, transfer prediction, or non-obvious connection across "
            "ideas -- never ask about personal preferences, favorites, opinions, topic menus, "
            "or rote recall. If the user doesn't know, bridge to the insight in 2-3 clear "
            "sentences without tacking on a new question. Track key facts across turns.",
            sizeof(p->harnessPrompt) - 1);
}

static Boolean LocatePrefsFolder(int16_t *vRefNum, int32_t *dirID)
{
    OSErr err = FindFolder(kOnSystemDisk, kPreferencesFolderType, true, vRefNum, dirID);
    if (err == noErr) return true;
    /* Fallback to current working directory on older systems */
    *vRefNum = 0;
    *dirID = 0;
    return true;
}

static void DecodeEscapedValue(const char *src, char *dst, size_t dstCap)
{
    size_t out = 0;
    while (*src && out + 1 < dstCap) {
        if (*src == '\\' && src[1] == 'n') {
            dst[out++] = '\r';
            src += 2;
        } else if (*src == '\\' && src[1] == '\\') {
            dst[out++] = '\\';
            src += 2;
        } else {
            dst[out++] = *src++;
        }
    }
    dst[out] = '\0';
}

static void EncodeEscapedValue(const char *src, char *dst, size_t dstCap)
{
    size_t out = 0;
    while (*src && out + 2 < dstCap) {
        if (*src == '\r' || *src == '\n') {
            dst[out++] = '\\';
            dst[out++] = 'n';
            src++;
        } else if (*src == '\\') {
            dst[out++] = '\\';
            dst[out++] = '\\';
            src++;
        } else {
            dst[out++] = *src++;
        }
    }
    dst[out] = '\0';
}

static void ApplyKeyValue(ScimitarPrefs *p, const char *key, const char *val)
{
    if (strcmp(key, "host") == 0 && val[0]) {
        strncpy(p->host, val, sizeof(p->host) - 1);
        p->host[sizeof(p->host) - 1] = '\0';
    } else if (strcmp(key, "port") == 0) {
        long v = strtol(val, NULL, 10);
        if (v > 0 && v <= 65535) p->port = (uint16_t)v;
    } else if (strcmp(key, "path") == 0 && val[0] == '/') {
        strncpy(p->path, val, sizeof(p->path) - 1);
        p->path[sizeof(p->path) - 1] = '\0';
    } else if (strcmp(key, "model") == 0 && val[0]) {
        strncpy(p->model, val, sizeof(p->model) - 1);
        p->model[sizeof(p->model) - 1] = '\0';
    } else if (strcmp(key, "api_key") == 0) {
        strncpy(p->apiKey, val, sizeof(p->apiKey) - 1);
        p->apiKey[sizeof(p->apiKey) - 1] = '\0';
    } else if (strcmp(key, "reasoning_effort") == 0) {
        strncpy(p->reasoningEffort, val, sizeof(p->reasoningEffort) - 1);
        p->reasoningEffort[sizeof(p->reasoningEffort) - 1] = '\0';
    } else if (strcmp(key, "max_tokens") == 0) {
        long v = strtol(val, NULL, 10);
        if (v == 0 || (v >= 16 && v <= 1000000)) p->maxTokens = (uint32_t)v;
    } else if (strcmp(key, "context_window") == 0) {
        long v = strtol(val, NULL, 10);
        if (v >= 256 && v <= 2000000) p->contextWindow = (uint32_t)v;
    } else if (strcmp(key, "compact_pct") == 0) {
        long v = strtol(val, NULL, 10);
        if (v == 0 || (v >= 10 && v <= 95)) p->autoCompactPct = (uint8_t)v;
    } else if (strcmp(key, "tools") == 0) {
        p->toolsEnabled = (strtol(val, NULL, 10) != 0);
    } else if (strcmp(key, "auto_approve_writes") == 0) {
        p->autoApproveWrites = (strtol(val, NULL, 10) != 0);
    } else if (strcmp(key, "memory") == 0) {
        p->memoryEnabled = (strtol(val, NULL, 10) != 0);
    } else if (strcmp(key, "max_turns") == 0) {
        long v = strtol(val, NULL, 10);
        if (v >= 1 && v <= 20) p->maxAgentTurns = (uint8_t)v;
    } else if (strcmp(key, "default_mode") == 0) {
        uint8_t m;
        if (Prefs_ParseMode(val, &m)) p->defaultMode = m;
    } else if (strcmp(key, "evidence_tags") == 0) {
        p->evidenceTagsEnabled = (strtol(val, NULL, 10) != 0);
    } else if (strcmp(key, "system_prompt") == 0) {
        DecodeEscapedValue(val, p->systemPrompt, sizeof(p->systemPrompt));
    } else if (strcmp(key, "harness_prompt") == 0) {
        DecodeEscapedValue(val, p->harnessPrompt, sizeof(p->harnessPrompt));
    }
}

Boolean Prefs_Load(ScimitarPrefs *p)
{
    int16_t vRef = 0;
    int32_t dirID = 0;
    short refNum = 0;
    long eof = 0;
    static char buf[5120];
    char *cur;
    OSErr err;

    Prefs_SetDefaults(p);
    LocatePrefsFolder(&vRef, &dirID);

    err = HOpen(vRef, dirID, kPrefsFileName, fsRdPerm, &refNum);
    if (err != noErr) return false;

    err = GetEOF(refNum, &eof);
    if (err != noErr || eof <= 0) {
        FSClose(refNum);
        return false;
    }
    if (eof >= (long)sizeof(buf)) eof = (long)sizeof(buf) - 1;

    err = FSRead(refNum, &eof, buf);
    FSClose(refNum);
    if (err != noErr && err != eofErr) return false;
    buf[eof] = '\0';

    cur = buf;
    while (*cur) {
        char *line = cur;
        char *eq;
        while (*cur && *cur != '\r' && *cur != '\n') cur++;
        if (*cur) *cur++ = '\0';
        while (*cur == '\r' || *cur == '\n') cur++;

        if (line[0] == '#' || line[0] == '\0') continue;
        eq = strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        ApplyKeyValue(p, line, eq + 1);
    }

    return true;
}

Boolean Prefs_Save(const ScimitarPrefs *p)
{
    int16_t vRef = 0;
    int32_t dirID = 0;
    short refNum = 0;
    static char buf[5120];
    static char sysEsc[PREFS_SYSTEM_MAX * 2];
    static char harnEsc[PREFS_HARNESS_MAX * 2];
    long len;
    OSErr err;

    LocatePrefsFolder(&vRef, &dirID);

    HCreate(vRef, dirID, kPrefsFileName, 'ttxt', 'TEXT');
    err = HOpen(vRef, dirID, kPrefsFileName, fsWrPerm, &refNum);
    if (err != noErr) return false;

    EncodeEscapedValue(p->systemPrompt, sysEsc, sizeof(sysEsc));
    EncodeEscapedValue(p->harnessPrompt, harnEsc, sizeof(harnEsc));

    len = snprintf(
        buf, sizeof(buf),
        "# ScimitarHarness Preferences\r"
        "host=%s\r"
        "port=%u\r"
        "path=%s\r"
        "model=%s\r"
        "api_key=%s\r"
        "reasoning_effort=%s\r"
        "max_tokens=%lu\r"
        "context_window=%lu\r"
        "compact_pct=%u\r"
        "tools=%u\r"
        "auto_approve_writes=%u\r"
        "memory=%u\r"
        "max_turns=%u\r"
        "default_mode=%s\r"
        "evidence_tags=%u\r"
        "system_prompt=%s\r"
        "harness_prompt=%s\r",
        p->host,
        (unsigned)p->port,
        p->path,
        p->model,
        p->apiKey,
        p->reasoningEffort,
        (unsigned long)p->maxTokens,
        (unsigned long)p->contextWindow,
        (unsigned)p->autoCompactPct,
        (unsigned)(p->toolsEnabled ? 1 : 0),
        (unsigned)(p->autoApproveWrites ? 1 : 0),
        (unsigned)(p->memoryEnabled ? 1 : 0),
        (unsigned)p->maxAgentTurns,
        Prefs_ModeWireName(p->defaultMode),
        (unsigned)(p->evidenceTagsEnabled ? 1 : 0),
        sysEsc,
        harnEsc);

    if (len < 0) len = 0;
    if (len >= (long)sizeof(buf)) len = (long)sizeof(buf) - 1;

    SetEOF(refNum, 0);
    err = FSWrite(refNum, &len, buf);
    FSClose(refNum);
    return (err == noErr);
}
