#include "chatstore.h"

#include <Files.h>
#include <Memory.h>
#include <OSUtils.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

static const unsigned char kChatsFileName[]     = "\pScimitarHarness Chats";
static const unsigned char kArchiveFolderName[] = "\pScimitarHarness Archive";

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

#define CHATSTORE_FILE_MAGIC     0x53434854UL /* 'SCHT' */
#define CHATSTORE_FILE_VERSION   1u
#define CHATARCHIVE_FILE_MAGIC   0x53415243UL /* 'SARC' */
#define CHATARCHIVE_FILE_VERSION 1u

/* Size of ChatSession before coachingModeStored was appended (v1 on-disk layout) */
#define CHATSTORE_V1_SESSION_SIZE offsetof(ChatSession, coachingModeStored)
#define CHATSTORE_SESSION_SIZE_OK(sz) \
    ((sz) >= (uint32_t)CHATSTORE_V1_SESSION_SIZE && (sz) <= (uint32_t)sizeof(ChatSession))

/* Guards 68k 2-byte struct alignment: the v1 on-disk size must equal the offset of the new tail field */
typedef char kChatSessionV2SizeCheck[(sizeof(ChatSession) == CHATSTORE_V1_SESSION_SIZE + 2) ? 1 : -1];

typedef struct {
    uint32_t magic;
    uint16_t version;
    int16_t  count;
    int16_t  activeIdx;
    uint16_t reserved;
    uint32_t sessionSize;
} ChatStoreFileHeader;

typedef struct {
    uint32_t magic;
    uint16_t version;
    uint16_t reserved;
    uint32_t archivedAt;
    uint32_t sessionSize;
    char     title[CHAT_TITLE_MAX];
    char     preview[CHATSTORE_PREVIEW_MAX];
    int16_t  bubbleCount;
    int16_t  turnCount;
} ChatArchiveFileHeader;

static void LocateChatsFolder(int16_t *vRefNum, int32_t *dirID)
{
    if (FindFolder(kOnSystemDisk, kPreferencesFolderType, true, vRefNum, dirID) != noErr) {
        *vRefNum = 0;
        *dirID = 0;
    }
}

static Boolean LocateArchiveFolder(Boolean createIfMissing, int16_t *vRefOut, int32_t *dirIDOut)
{
    int16_t prefVRef = 0;
    int32_t prefDirID = 0;
    CInfoPBRec cpb;
    Str255 name;
    OSErr err;

    LocateChatsFolder(&prefVRef, &prefDirID);
    memcpy(name, kArchiveFolderName, kArchiveFolderName[0] + 1);

    memset(&cpb, 0, sizeof(cpb));
    cpb.dirInfo.ioNamePtr = name;
    cpb.dirInfo.ioVRefNum = prefVRef;
    cpb.dirInfo.ioFDirIndex = 0;
    cpb.dirInfo.ioDrDirID = prefDirID;
    err = PBGetCatInfoSync(&cpb);
    if (err == noErr && (cpb.dirInfo.ioFlAttrib & 0x10)) {
        *vRefOut = prefVRef;
        *dirIDOut = cpb.dirInfo.ioDrDirID;
        return true;
    }
    if (!createIfMissing) return false;

    {
        HParamBlockRec hpb;
        memset(&hpb, 0, sizeof(hpb));
        hpb.fileParam.ioNamePtr = name;
        hpb.fileParam.ioVRefNum = prefVRef;
        hpb.fileParam.ioDirID = prefDirID;
        err = PBDirCreateSync(&hpb);
        if (err != noErr) return false;
        *vRefOut = prefVRef;
        *dirIDOut = hpb.fileParam.ioDirID;
        return true;
    }
}

static Boolean SessionHasContent(const ChatSession *sess)
{
    short i;
    if (!sess) return false;
    if (sess->netState.historyCount > 0 || sess->firstPrompt[0] != '\0') return true;
    for (i = 0; i < sess->bubbleCount; i++) {
        if (sess->bubbleRole[i] == CHAT_ROLE_USER ||
            sess->bubbleRole[i] == CHAT_ROLE_ASSISTANT) {
            return true;
        }
    }
    return false;
}

static Boolean SessionIsEmptyUntitled(const ChatSession *sess)
{
    if (!sess) return true;
    return (!sess->hasTitle && !SessionHasContent(sess));
}

static void BuildArchivePreview(const ChatSession *sess, char *out, short cap)
{
    const char *src = NULL;
    short i, j = 0;

    if (!out || cap <= 1) return;
    out[0] = '\0';
    if (!sess) return;

    if (sess->firstPrompt[0]) {
        src = sess->firstPrompt;
    } else {
        for (i = 0; i < sess->bubbleCount; i++) {
            if (sess->bubbleRole[i] == CHAT_ROLE_USER ||
                sess->bubbleRole[i] == CHAT_ROLE_ASSISTANT) {
                if (sess->bubbleLen[i] > 0) {
                    src = sess->pool + sess->bubbleOff[i];
                    break;
                }
            }
        }
    }
    if (!src) return;

    while (*src == ' ' || *src == '\t' || *src == '\r' || *src == '\n') src++;
    while (*src && j < cap - 1) {
        char ch = *src++;
        if (ch == '\r' || ch == '\n' || ch == '\t') ch = ' ';
        if (ch == ' ' && j > 0 && out[j - 1] == ' ') continue;
        if ((unsigned char)ch >= 0x20) {
            out[j++] = ch;
        }
    }
    while (j > 0 && out[j - 1] == ' ') j--;
    out[j] = '\0';
}

static int16_t CountSessionTurns(const ChatSession *sess)
{
    short i;
    int16_t cnt = 0;
    if (!sess) return 0;
    for (i = 0; i < sess->bubbleCount; i++) {
        if (sess->bubbleRole[i] == CHAT_ROLE_USER ||
            sess->bubbleRole[i] == CHAT_ROLE_ASSISTANT) {
            cnt++;
        }
    }
    if (sess->netState.historyCount > cnt) {
        cnt = sess->netState.historyCount;
    }
    return cnt;
}

static void MakeUniqueArchiveName(int16_t vRef, int32_t dirID,
                                  const char *title, uint32_t ts, Str255 pNameOut)
{
    char stem[20];
    char fname[32];
    short i, sn = 0;
    uint16_t tag = (uint16_t)(ts & 0xFFFFu);
    short attempt;

    for (i = 0; title && title[i] && sn < 16; i++) {
        char ch = title[i];
        if (ch == ':' || ch == '/' || ch == '\\' || ch == '?' || ch == '*') ch = '-';
        if ((unsigned char)ch >= 0x20 && (unsigned char)ch < 0x7F) {
            stem[sn++] = ch;
        }
    }
    while (sn > 0 && (stem[sn - 1] == ' ' || stem[sn - 1] == '.')) sn--;
    if (sn == 0) {
        strncpy(stem, "Chat", sizeof(stem) - 1);
        sn = 4;
    }
    stem[sn] = '\0';

    for (attempt = 0; attempt < 64; attempt++) {
        CInfoPBRec cpb;
        size_t flen;
        snprintf(fname, sizeof(fname), "%s-%04X.arc",
                 stem, (unsigned)((tag + (uint16_t)attempt) & 0xFFFFu));
        flen = strlen(fname);
        if (flen > 31) flen = 31;
        pNameOut[0] = (unsigned char)flen;
        memcpy(pNameOut + 1, fname, flen);

        memset(&cpb, 0, sizeof(cpb));
        cpb.hFileInfo.ioNamePtr = pNameOut;
        cpb.hFileInfo.ioVRefNum = vRef;
        cpb.hFileInfo.ioFDirIndex = 0;
        cpb.hFileInfo.ioDirID = dirID;
        if (PBGetCatInfoSync(&cpb) != noErr) {
            return;
        }
    }
}

static Boolean ArchiveSessionHandle(Handle hSess, char *archivedTitleOut, short titleCap)
{
    int16_t vRef = 0;
    int32_t dirID = 0;
    short refNum = 0;
    Str255 pName;
    ChatArchiveFileHeader hdr;
    const ChatSession *sess;
    unsigned long now = 0;
    long nbytes;
    OSErr err;

    if (!hSess) return false;
    if (!LocateArchiveFolder(true, &vRef, &dirID)) return false;

    GetDateTime(&now);
    HLock(hSess);
    sess = (const ChatSession *)*hSess;

    memset(&hdr, 0, sizeof(hdr));
    hdr.magic = CHATARCHIVE_FILE_MAGIC;
    hdr.version = CHATARCHIVE_FILE_VERSION;
    hdr.archivedAt = (uint32_t)now;
    hdr.sessionSize = (uint32_t)sizeof(ChatSession);
    strncpy(hdr.title, sess->title[0] ? sess->title : "Untitled Chat",
            sizeof(hdr.title) - 1);
    BuildArchivePreview(sess, hdr.preview, (short)sizeof(hdr.preview));
    hdr.bubbleCount = sess->bubbleCount;
    hdr.turnCount = CountSessionTurns(sess);

    MakeUniqueArchiveName(vRef, dirID, hdr.title, hdr.archivedAt, pName);
    HCreate(vRef, dirID, pName, 'SCIM', 'SARC');
    err = HOpen(vRef, dirID, pName, fsWrPerm, &refNum);
    if (err != noErr) {
        HUnlock(hSess);
        return false;
    }

    SetEOF(refNum, 0);
    nbytes = (long)sizeof(hdr);
    err = FSWrite(refNum, &nbytes, &hdr);
    if (err == noErr) {
        nbytes = (long)sizeof(ChatSession);
        err = FSWrite(refNum, &nbytes, sess);
    }
    FSClose(refNum);
    HUnlock(hSess);

    if (err != noErr) {
        HDelete(vRef, dirID, pName);
        return false;
    }

    if (archivedTitleOut && titleCap > 1) {
        strncpy(archivedTitleOut, hdr.title, (size_t)(titleCap - 1));
        archivedTitleOut[titleCap - 1] = '\0';
    }
    return true;
}

static Handle AllocSession(void)
{
    OSErr err = noErr;
    Handle h = TempNewHandle((Size)sizeof(ChatSession), &err);
    if (!h || err != noErr) {
        h = NewHandle((Size)sizeof(ChatSession));
    }
    if (h) {
        HLock(h);
        memset(*h, 0, sizeof(ChatSession));
        strncpy(((ChatSession *)*h)->title, "New Chat", CHAT_TITLE_MAX - 1);
        ((ChatSession *)*h)->netState.needsHarnessPrompt = true;
        HUnlock(h);
    }
    return h;
}

static void PackViewIntoSession(ChatSession *sess, const ChatView *cv)
{
    short i;
    sess->bubbleCount = 0;
    sess->poolUsed = 0;
    if (!cv) return;

    for (i = 0; i < cv->bubbleCount && sess->bubbleCount < CHAT_MAX_BUBBLES; i++) {
        const ChatBubble *b = &cv->bubbles[i];
        uint16_t len = (uint16_t)(b->textLen > 0 ? b->textLen : 0);
        if ((uint32_t)sess->poolUsed + len + 1u > CHATSTORE_POOL_SIZE) {
            if (sess->poolUsed + 1u >= CHATSTORE_POOL_SIZE) break;
            len = (uint16_t)(CHATSTORE_POOL_SIZE - 1u - sess->poolUsed);
        }
        sess->bubbleRole[sess->bubbleCount] = (uint8_t)b->role;
        sess->bubbleOff[sess->bubbleCount] = sess->poolUsed;
        sess->bubbleLen[sess->bubbleCount] = len;
        if (len > 0) {
            memcpy(sess->pool + sess->poolUsed, b->text, len);
        }
        sess->pool[sess->poolUsed + len] = '\0';
        sess->poolUsed = (uint16_t)(sess->poolUsed + len + 1u);
        sess->bubbleCount++;
    }
}

static void UnpackSessionIntoView(const ChatSession *sess, ChatView *cv)
{
    short i;
    if (!sess || !cv) return;

    ChatView_ClearNoDraw(cv);
    for (i = 0; i < sess->bubbleCount; i++) {
        const char *txt = sess->pool + sess->bubbleOff[i];
        ChatRole role = (sess->bubbleRole[i] <= (uint8_t)CHAT_ROLE_VERIFY)
                        ? (ChatRole)sess->bubbleRole[i] : CHAT_ROLE_SYSTEM;
        ChatView_AddBubbleNoDraw(cv, role, txt);
    }
    ChatView_FinishBatch(cv);
}

Boolean ChatStore_Init(ChatStore *s, const ScimitarClient *c, const ChatView *cv)
{
    Handle h;
    memset(s, 0, sizeof(*s));
    h = AllocSession();
    if (!h) return false;
    s->sessions[0] = h;
    s->count = 1;
    s->activeIdx = 0;
    if (c) {
        HLock(h);
        /* Seed new session with the default mode (c is const here, so the live
           client's activeMode is already initialised from prefs by Scimitar_Init) */
        ((ChatSession *)*h)->coachingModeStored = (uint8_t)(c->prefs.defaultMode + 1u);
        HUnlock(h);
    }
    ChatStore_SaveActive(s, c, cv);
    return true;
}

void ChatStore_Dispose(ChatStore *s)
{
    short i;
    for (i = 0; i < s->count; i++) {
        if (s->sessions[i]) {
            DisposeHandle(s->sessions[i]);
            s->sessions[i] = NULL;
        }
    }
    s->count = 0;
    s->activeIdx = 0;
}

void ChatStore_SaveActive(ChatStore *s, const ScimitarClient *c, const ChatView *cv)
{
    Handle h;
    ChatSession *sess;
    if (s->activeIdx < 0 || s->activeIdx >= s->count) return;
    h = s->sessions[s->activeIdx];
    if (!h) return;

    HLock(h);
    sess = (ChatSession *)*h;
    if (c) {
        Scimitar_ExportHistory(c, &sess->netState);
        sess->coachingModeStored = (uint8_t)((c->activeMode <= SCIM_MODE_REFERENCE
                                                  ? c->activeMode : SCIM_MODE_COACH) + 1u);
    }
    if (cv) PackViewIntoSession(sess, cv);
    HUnlock(h);
}

void ChatStore_LoadActive(ChatStore *s, ScimitarClient *c, ChatView *cv)
{
    Handle h;
    ChatSession *sess;
    if (s->activeIdx < 0 || s->activeIdx >= s->count) return;
    h = s->sessions[s->activeIdx];
    if (!h) return;

    HLock(h);
    sess = (ChatSession *)*h;
    if (c) {
        Scimitar_ImportHistory(c, &sess->netState);
        c->activeMode = (sess->coachingModeStored >= 1u && sess->coachingModeStored <= 4u)
                            ? (uint8_t)(sess->coachingModeStored - 1u)
                            : c->prefs.defaultMode;
        Scimitar_RefreshContextEstimate(c);
    }
    if (cv) {
        UnpackSessionIntoView(sess, cv);
    }
    HUnlock(h);
}

Boolean ChatStore_NewChat(ChatStore *s, ScimitarClient *c, ChatView *cv,
                          const char *welcomeMsg)
{
    Handle h;

    /* Save current chat first */
    ChatStore_SaveActive(s, c, cv);

    /* If we already have an empty untitled chat at the end, just switch to it */
    if (s->count > 0) {
        Handle lastH = s->sessions[s->count - 1];
        if (lastH) {
            ChatSession *lastS;
            Boolean isEmptyNew;
            HLock(lastH);
            lastS = (ChatSession *)*lastH;
            isEmptyNew = (!lastS->hasTitle && lastS->netState.historyCount == 0 &&
                          lastS->firstPrompt[0] == '\0');
            if (isEmptyNew) {
                /* Unused placeholder: drop any stale mode so "+ New" uses the current default */
                lastS->coachingModeStored = (uint8_t)(c->prefs.defaultMode + 1u);
            }
            HUnlock(lastH);
            if (isEmptyNew) {
                s->activeIdx = (short)(s->count - 1);
                ChatStore_LoadActive(s, c, cv);
                ChatStore_SyncSidebar(s, cv);
                return true;
            }
        }
    }

    if (s->count >= CHATSTORE_MAX) {
        /* Auto-archive oldest chat (index 0) before freeing its slot */
        if (s->sessions[0]) {
            Boolean hasContent;
            HLock(s->sessions[0]);
            hasContent = SessionHasContent((const ChatSession *)*s->sessions[0]);
            HUnlock(s->sessions[0]);
            if (hasContent) {
                ArchiveSessionHandle(s->sessions[0], NULL, 0);
                ChatStore_ScanArchive(s);
            }
            DisposeHandle(s->sessions[0]);
        }
        memmove(&s->sessions[0], &s->sessions[1], sizeof(Handle) * (CHATSTORE_MAX - 1));
        s->sessions[CHATSTORE_MAX - 1] = NULL;
        s->count = CHATSTORE_MAX - 1;
        if (s->activeIdx > 0) s->activeIdx--;
    }

    h = AllocSession();
    if (!h) return false;

    s->sessions[s->count] = h;
    s->activeIdx = s->count;
    s->count++;

    Scimitar_ClearHistory(c);
    c->activeMode = c->prefs.defaultMode;
    HLock(h);
    ((ChatSession *)*h)->coachingModeStored = (uint8_t)(c->prefs.defaultMode + 1u);
    HUnlock(h);
    ChatView_ClearNoDraw(cv);
    if (welcomeMsg && welcomeMsg[0]) {
        ChatView_AddBubbleNoDraw(cv, CHAT_ROLE_SYSTEM, welcomeMsg);
    }
    ChatView_FinishBatch(cv);

    ChatStore_SaveActive(s, c, cv);
    ChatStore_SyncSidebar(s, cv);
    return true;
}

Boolean ChatStore_SwitchTo(ChatStore *s, short idx, ScimitarClient *c, ChatView *cv)
{
    if (idx < 0 || idx >= s->count) return false;
    if (idx == s->activeIdx) return true;

    ChatStore_SaveActive(s, c, cv);
    s->activeIdx = idx;
    ChatStore_LoadActive(s, c, cv);
    ChatStore_SyncSidebar(s, cv);
    return true;
}

void ChatStore_ResetActive(ChatStore *s, ScimitarClient *c, ChatView *cv,
                           const char *welcomeMsg)
{
    Handle h;
    if (s->activeIdx < 0 || s->activeIdx >= s->count) return;
    h = s->sessions[s->activeIdx];
    if (h) {
        HLock(h);
        memset(*h, 0, sizeof(ChatSession));
        strncpy(((ChatSession *)*h)->title, "New Chat", CHAT_TITLE_MAX - 1);
        ((ChatSession *)*h)->netState.needsHarnessPrompt = true;
        ((ChatSession *)*h)->coachingModeStored = (uint8_t)(c->prefs.defaultMode + 1u);
        HUnlock(h);
    }

    Scimitar_ClearHistory(c);
    c->activeMode = c->prefs.defaultMode;
    ChatView_ClearNoDraw(cv);
    if (welcomeMsg && welcomeMsg[0]) {
        ChatView_AddBubbleNoDraw(cv, CHAT_ROLE_SYSTEM, welcomeMsg);
    }
    ChatView_FinishBatch(cv);
    ChatStore_SaveActive(s, c, cv);
    ChatStore_SyncSidebar(s, cv);
}

void ChatStore_DeleteActive(ChatStore *s, ScimitarClient *c, ChatView *cv,
                            const char *welcomeMsg)
{
    short i;
    if (s->count <= 1) {
        ChatStore_ResetActive(s, c, cv, welcomeMsg);
        return;
    }

    if (s->sessions[s->activeIdx]) {
        DisposeHandle(s->sessions[s->activeIdx]);
        s->sessions[s->activeIdx] = NULL;
    }
    for (i = s->activeIdx; i < s->count - 1; i++) {
        s->sessions[i] = s->sessions[i + 1];
    }
    s->sessions[s->count - 1] = NULL;
    s->count--;
    if (s->activeIdx >= s->count) {
        s->activeIdx = (short)(s->count - 1);
    }

    ChatStore_LoadActive(s, c, cv);
    ChatStore_SyncSidebar(s, cv);
}

Boolean ChatStore_ActiveHasTitle(const ChatStore *s)
{
    Handle h;
    Boolean has;
    if (s->activeIdx < 0 || s->activeIdx >= s->count) return true;
    h = s->sessions[s->activeIdx];
    if (!h) return true;
    HLock(h);
    has = ((const ChatSession *)*h)->hasTitle;
    HUnlock(h);
    return has;
}

void ChatStore_RecordFirstPrompt(ChatStore *s, const char *prompt)
{
    Handle h;
    ChatSession *sess;
    if (!prompt || !prompt[0]) return;
    if (s->activeIdx < 0 || s->activeIdx >= s->count) return;
    h = s->sessions[s->activeIdx];
    if (!h) return;

    HLock(h);
    sess = (ChatSession *)*h;
    if (!sess->firstPrompt[0]) {
        strncpy(sess->firstPrompt, prompt, sizeof(sess->firstPrompt) - 1);
        sess->firstPrompt[sizeof(sess->firstPrompt) - 1] = '\0';
        if (!sess->hasTitle) {
            Scimitar_MakeFallbackTitle(prompt, sess->title, CHAT_TITLE_MAX);
        }
    }
    HUnlock(h);
}

Boolean ChatStore_GetActiveFirstPrompt(const ChatStore *s, char *out, short outSize)
{
    Handle h;
    const ChatSession *sess;
    Boolean ok = false;
    if (!out || outSize <= 1) return false;
    out[0] = '\0';
    if (s->activeIdx < 0 || s->activeIdx >= s->count) return false;
    h = s->sessions[s->activeIdx];
    if (!h) return false;

    HLock(h);
    sess = (const ChatSession *)*h;
    if (sess->firstPrompt[0]) {
        strncpy(out, sess->firstPrompt, (size_t)(outSize - 1));
        out[outSize - 1] = '\0';
        ok = true;
    }
    HUnlock(h);
    return ok;
}

void ChatStore_SetActiveTitle(ChatStore *s, const char *title, Boolean finalTitle)
{
    Handle h;
    ChatSession *sess;
    if (!title || !title[0]) return;
    if (s->activeIdx < 0 || s->activeIdx >= s->count) return;
    h = s->sessions[s->activeIdx];
    if (!h) return;

    HLock(h);
    sess = (ChatSession *)*h;
    strncpy(sess->title, title, CHAT_TITLE_MAX - 1);
    sess->title[CHAT_TITLE_MAX - 1] = '\0';
    if (finalTitle) {
        sess->hasTitle = true;
        sess->isNaming = false;
    }
    HUnlock(h);
}

void ChatStore_SetActiveNaming(ChatStore *s, Boolean isNaming)
{
    Handle h;
    if (s->activeIdx < 0 || s->activeIdx >= s->count) return;
    h = s->sessions[s->activeIdx];
    if (!h) return;
    HLock(h);
    ((ChatSession *)*h)->isNaming = isNaming;
    HUnlock(h);
}

void ChatStore_GetActiveTitle(const ChatStore *s, char *out, short outSize)
{
    Handle h;
    if (!out || outSize <= 1) return;
    out[0] = '\0';
    if (s->activeIdx < 0 || s->activeIdx >= s->count) return;
    h = s->sessions[s->activeIdx];
    if (!h) return;
    HLock(h);
    strncpy(out, ((const ChatSession *)*h)->title, (size_t)(outSize - 1));
    out[outSize - 1] = '\0';
    HUnlock(h);
}

void ChatStore_SyncSidebar(const ChatStore *s, ChatView *cv)
{
    ChatSidebarItem items[CHAT_SIDEBAR_MAX];
    short i;
    short n = s->count;
    if (n > CHAT_SIDEBAR_MAX) n = CHAT_SIDEBAR_MAX;

    for (i = 0; i < n; i++) {
        Handle h = s->sessions[i];
        memset(&items[i], 0, sizeof(items[i]));
        if (h) {
            const ChatSession *sess;
            HLock(h);
            sess = (const ChatSession *)*h;
            strncpy(items[i].title, sess->title, CHAT_TITLE_MAX - 1);
            items[i].isNaming = sess->isNaming;
            HUnlock(h);
        } else {
            strncpy(items[i].title, "New Chat", CHAT_TITLE_MAX - 1);
        }
    }
    ChatView_SetSidebar(cv, items, n, s->activeIdx, s->archiveCount);
}

Boolean ChatStore_SaveToDisk(const ChatStore *s)
{
    int16_t vRef = 0;
    int32_t dirID = 0;
    short refNum = 0;
    ChatStoreFileHeader hdr;
    long nbytes;
    short i;
    OSErr err;

    if (!s || s->count <= 0) return false;
    LocateChatsFolder(&vRef, &dirID);

    HCreate(vRef, dirID, kChatsFileName, 'SCIM', 'SCHT');
    err = HOpen(vRef, dirID, kChatsFileName, fsWrPerm, &refNum);
    if (err != noErr) return false;

    memset(&hdr, 0, sizeof(hdr));
    hdr.magic = CHATSTORE_FILE_MAGIC;
    hdr.version = CHATSTORE_FILE_VERSION;
    hdr.count = s->count;
    hdr.activeIdx = s->activeIdx;
    hdr.sessionSize = (uint32_t)sizeof(ChatSession);

    SetEOF(refNum, 0);
    nbytes = (long)sizeof(hdr);
    err = FSWrite(refNum, &nbytes, &hdr);
    for (i = 0; err == noErr && i < s->count; i++) {
        Handle h = s->sessions[i];
        if (!h) {
            err = memFullErr;
            break;
        }
        HLock(h);
        nbytes = (long)sizeof(ChatSession);
        err = FSWrite(refNum, &nbytes, *h);
        HUnlock(h);
    }

    FSClose(refNum);
    return (err == noErr);
}

Boolean ChatStore_LoadFromDisk(ChatStore *s, ScimitarClient *c, ChatView *cv)
{
    int16_t vRef = 0;
    int32_t dirID = 0;
    short refNum = 0;
    ChatStoreFileHeader hdr;
    long nbytes;
    short i;
    OSErr err;
    Handle loaded[CHATSTORE_MAX];

    if (!s) return false;
    memset(loaded, 0, sizeof(loaded));
    LocateChatsFolder(&vRef, &dirID);

    err = HOpen(vRef, dirID, kChatsFileName, fsRdPerm, &refNum);
    if (err != noErr) return false;

    nbytes = (long)sizeof(hdr);
    err = FSRead(refNum, &nbytes, &hdr);
    if (err != noErr || nbytes != (long)sizeof(hdr) ||
        hdr.magic != CHATSTORE_FILE_MAGIC ||
        hdr.version != CHATSTORE_FILE_VERSION ||
        !CHATSTORE_SESSION_SIZE_OK(hdr.sessionSize) ||
        hdr.count <= 0 || hdr.count > CHATSTORE_MAX) {
        FSClose(refNum);
        return false;
    }

    for (i = 0; i < hdr.count; i++) {
        Handle h = AllocSession();
        if (!h) {
            err = memFullErr;
            break;
        }
        HLock(h);
        nbytes = (long)hdr.sessionSize;
        err = FSRead(refNum, &nbytes, *h);
        if (err == noErr && nbytes == (long)hdr.sessionSize) {
            ((ChatSession *)*h)->isNaming = false;
            ((ChatSession *)*h)->title[CHAT_TITLE_MAX - 1] = '\0';
        }
        HUnlock(h);
        if (err != noErr || nbytes != (long)hdr.sessionSize) {
            DisposeHandle(h);
            err = eofErr;
            break;
        }
        loaded[i] = h;
    }
    FSClose(refNum);

    if (err != noErr) {
        for (i = 0; i < hdr.count; i++) {
            if (loaded[i]) DisposeHandle(loaded[i]);
        }
        return false;
    }

    /* Replace current in-memory sessions with loaded sessions */
    ChatStore_Dispose(s);
    for (i = 0; i < hdr.count; i++) {
        s->sessions[i] = loaded[i];
    }
    s->count = hdr.count;
    s->activeIdx = hdr.activeIdx;
    if (s->activeIdx < 0 || s->activeIdx >= s->count) {
        s->activeIdx = 0;
    }

    ChatStore_LoadActive(s, c, cv);
    ChatStore_SyncSidebar(s, cv);
    return true;
}

static Boolean OpenExportDesktopFile(const char *title, short *refNumOut,
                                     char *savedNameOut, short savedNameCap)
{
    char fname[32];
    Str255 pName;
    int16_t vRef = 0;
    int32_t dirID = 0;
    short refNum = 0;
    short i, fn = 0;
    OSErr err;

    /* Sanitize into a valid <=31-char Classic Mac HFS filename */
    for (i = 0; title && title[i] && fn < 24; i++) {
        char ch = title[i];
        if (ch == ':' || ch == '/' || ch == '\\' || ch == '?' || ch == '*') ch = '-';
        if ((unsigned char)ch >= 0x20 && (unsigned char)ch < 0x7F) {
            fname[fn++] = ch;
        }
    }
    while (fn > 0 && fname[fn - 1] == ' ') fn--;
    if (fn == 0) {
        strncpy(fname, "ScimitarChat", sizeof(fname) - 5);
        fn = (short)strlen(fname);
    }
    memcpy(fname + fn, ".txt", 5);

    /* Save directly to Desktop Folder (kDesktopFolderType = 'desk') */
    if (FindFolder(kOnSystemDisk, 'desk', true, &vRef, &dirID) != noErr) {
        LocateChatsFolder(&vRef, &dirID);
    }

    {
        size_t flen = strlen(fname);
        if (flen > 31) flen = 31;
        pName[0] = (unsigned char)flen;
        memcpy(pName + 1, fname, flen);
    }

    HCreate(vRef, dirID, pName, 'ttxt', 'TEXT');
    err = HOpen(vRef, dirID, pName, fsWrPerm, &refNum);
    if (err != noErr) return false;

    SetEOF(refNum, 0);
    {
        char hdrLine[128];
        long hlen = (long)snprintf(hdrLine, sizeof(hdrLine),
                                   "ScimitarHarness Export: %s\r"
                                   "========================================\r\r",
                                   (title && title[0]) ? title : "ScimitarChat");
        FSWrite(refNum, &hlen, hdrLine);
    }

    *refNumOut = refNum;
    if (savedNameOut && savedNameCap > 1) {
        strncpy(savedNameOut, fname, (size_t)(savedNameCap - 1));
        savedNameOut[savedNameCap - 1] = '\0';
    }
    return true;
}

static void WriteExportBubble(short refNum, ChatRole role, const char *text, short textLen)
{
    const char *tag = "System";
    char prefix[32];
    long plen, tlen;
    if (role == CHAT_ROLE_USER) tag = "You";
    else if (role == CHAT_ROLE_ASSISTANT) tag = "Assistant";
    else if (role == CHAT_ROLE_TOOL) tag = "Tool";
    else if (role == CHAT_ROLE_ERROR) tag = "Error";
    else if (role == CHAT_ROLE_VERIFY) tag = "Verification";

    plen = (long)snprintf(prefix, sizeof(prefix), "[%s]\r", tag);
    FSWrite(refNum, &plen, prefix);
    if (text && textLen > 0) {
        tlen = (long)textLen;
        FSWrite(refNum, &tlen, text);
    }
    plen = 2;
    FSWrite(refNum, &plen, "\r\r");
}

Boolean ChatStore_ExportActive(const ChatStore *s, const ChatView *cv,
                               char *savedNameOut, short savedNameCap)
{
    char title[CHAT_TITLE_MAX];
    short refNum = 0;
    short i;

    if (!s || !cv) return false;
    ChatStore_GetActiveTitle(s, title, (short)sizeof(title));
    if (!title[0]) strncpy(title, "ScimitarChat", sizeof(title) - 1);

    if (!OpenExportDesktopFile(title, &refNum, savedNameOut, savedNameCap)) {
        return false;
    }

    for (i = 0; i < cv->bubbleCount; i++) {
        const ChatBubble *b = &cv->bubbles[i];
        WriteExportBubble(refNum, b->role, b->text, b->textLen);
    }

    FSClose(refNum);
    return true;
}

static Handle LoadArchivedSessionFile(int16_t vRef, int32_t dirID, const char *fileName)
{
    Str255 pName;
    short refNum = 0;
    ChatArchiveFileHeader hdr;
    long nbytes;
    Handle h;
    OSErr err;
    size_t flen;

    if (!fileName || !fileName[0]) return NULL;
    flen = strlen(fileName);
    if (flen > 31) flen = 31;
    pName[0] = (unsigned char)flen;
    memcpy(pName + 1, fileName, flen);

    err = HOpen(vRef, dirID, pName, fsRdPerm, &refNum);
    if (err != noErr) return NULL;

    nbytes = (long)sizeof(hdr);
    err = FSRead(refNum, &nbytes, &hdr);
    if (err != noErr || nbytes != (long)sizeof(hdr) ||
        hdr.magic != CHATARCHIVE_FILE_MAGIC ||
        hdr.version != CHATARCHIVE_FILE_VERSION ||
        !CHATSTORE_SESSION_SIZE_OK(hdr.sessionSize)) {
        FSClose(refNum);
        return NULL;
    }

    h = AllocSession();
    if (!h) {
        FSClose(refNum);
        return NULL;
    }

    HLock(h);
    nbytes = (long)hdr.sessionSize;
    err = FSRead(refNum, &nbytes, *h);
    if (err == noErr && nbytes == (long)hdr.sessionSize) {
        ((ChatSession *)*h)->isNaming = false;
        ((ChatSession *)*h)->title[CHAT_TITLE_MAX - 1] = '\0';
    }
    HUnlock(h);
    FSClose(refNum);

    if (err != noErr || nbytes != (long)hdr.sessionSize) {
        DisposeHandle(h);
        return NULL;
    }
    return h;
}

Boolean ChatStore_ExportArchivedAt(const ChatStore *s, short archIdx,
                                   char *savedNameOut, short savedNameCap)
{
    int16_t vRef = 0;
    int32_t dirID = 0;
    Handle h;
    const ChatSession *sess;
    short refNum = 0;
    short i;
    Boolean ok;

    if (!s || archIdx < 0 || archIdx >= s->archiveCount) return false;
    if (!LocateArchiveFolder(false, &vRef, &dirID)) return false;

    h = LoadArchivedSessionFile(vRef, dirID, s->archive[archIdx].fileName);
    if (!h) return false;

    HLock(h);
    sess = (const ChatSession *)*h;
    ok = OpenExportDesktopFile(sess->title[0] ? sess->title : s->archive[archIdx].title,
                               &refNum, savedNameOut, savedNameCap);
    if (ok) {
        for (i = 0; i < sess->bubbleCount && i < CHAT_MAX_BUBBLES; i++) {
            uint16_t off = sess->bubbleOff[i];
            uint16_t len = sess->bubbleLen[i];
            if (off < CHATSTORE_POOL_SIZE) {
                if ((uint32_t)off + len >= CHATSTORE_POOL_SIZE) {
                    len = (uint16_t)(CHATSTORE_POOL_SIZE - 1u - off);
                }
                WriteExportBubble(refNum, (ChatRole)sess->bubbleRole[i],
                                  sess->pool + off, (short)len);
            }
        }
        FSClose(refNum);
    }
    HUnlock(h);
    DisposeHandle(h);
    return ok;
}

short ChatStore_ScanArchive(ChatStore *s)
{
    int16_t vRef = 0;
    int32_t dirID = 0;
    CInfoPBRec cpb;
    Str255 itemName;
    short idx;
    short found = 0;

    if (!s) return 0;
    s->archiveCount = 0;
    if (!LocateArchiveFolder(false, &vRef, &dirID)) {
        return 0;
    }

    for (idx = 1; idx <= 128 && found < CHATSTORE_ARCHIVE_MAX; idx++) {
        short refNum = 0;
        ChatArchiveFileHeader hdr;
        long nbytes;
        OSErr err;
        short fnLen;

        memset(&cpb, 0, sizeof(cpb));
        itemName[0] = 0;
        cpb.hFileInfo.ioNamePtr = itemName;
        cpb.hFileInfo.ioVRefNum = vRef;
        cpb.hFileInfo.ioFDirIndex = idx;
        cpb.hFileInfo.ioDirID = dirID;
        if (PBGetCatInfoSync(&cpb) != noErr) break;
        if (cpb.hFileInfo.ioFlAttrib & 0x10) continue; /* Skip folders */
        if (itemName[0] == 0 || itemName[1] == '.') continue;

        if (HOpen(vRef, dirID, itemName, fsRdPerm, &refNum) != noErr) continue;
        nbytes = (long)sizeof(hdr);
        err = FSRead(refNum, &nbytes, &hdr);
        FSClose(refNum);
        if (err != noErr || nbytes != (long)sizeof(hdr) ||
            hdr.magic != CHATARCHIVE_FILE_MAGIC ||
            hdr.version != CHATARCHIVE_FILE_VERSION ||
            !CHATSTORE_SESSION_SIZE_OK(hdr.sessionSize)) {
            continue;
        }

        {
            ChatArchiveMeta meta;
            short pos = found;
            memset(&meta, 0, sizeof(meta));
            fnLen = itemName[0];
            if (fnLen >= (short)sizeof(meta.fileName)) {
                fnLen = (short)sizeof(meta.fileName) - 1;
            }
            memcpy(meta.fileName, itemName + 1, (size_t)fnLen);
            meta.fileName[fnLen] = '\0';

            strncpy(meta.title, hdr.title[0] ? hdr.title : meta.fileName,
                    sizeof(meta.title) - 1);
            strncpy(meta.preview, hdr.preview, sizeof(meta.preview) - 1);
            meta.archivedAt = hdr.archivedAt;
            meta.bubbleCount = hdr.bubbleCount;
            meta.turnCount = hdr.turnCount;

            /* Insertion-sort newest first */
            while (pos > 0 && s->archive[pos - 1].archivedAt < meta.archivedAt) {
                s->archive[pos] = s->archive[pos - 1];
                pos--;
            }
            s->archive[pos] = meta;
            found++;
        }
    }

    s->archiveCount = found;
    return found;
}

short ChatStore_ArchiveCount(const ChatStore *s)
{
    return s ? s->archiveCount : 0;
}

const ChatArchiveMeta *ChatStore_GetArchive(const ChatStore *s, short idx)
{
    if (!s || idx < 0 || idx >= s->archiveCount) return NULL;
    return &s->archive[idx];
}

Boolean ChatStore_ArchiveActive(ChatStore *s, ScimitarClient *c, ChatView *cv,
                                const char *welcomeMsg,
                                char *archivedTitleOut, short titleCap,
                                char *errOut, short errCap)
{
    Handle h;
    Boolean hasContent;

    if (!s || s->activeIdx < 0 || s->activeIdx >= s->count) {
        if (errOut) snprintf(errOut, (size_t)errCap, "No active chat to archive.");
        return false;
    }

    ChatStore_SaveActive(s, c, cv);
    h = s->sessions[s->activeIdx];
    if (!h) {
        if (errOut) snprintf(errOut, (size_t)errCap, "No active chat to archive.");
        return false;
    }

    HLock(h);
    hasContent = SessionHasContent((const ChatSession *)*h);
    HUnlock(h);
    if (!hasContent) {
        if (errOut) snprintf(errOut, (size_t)errCap, "Current chat is empty; nothing to archive.");
        return false;
    }

    if (!ArchiveSessionHandle(h, archivedTitleOut, titleCap)) {
        if (errOut) snprintf(errOut, (size_t)errCap, "Could not save chat to Archive folder.");
        return false;
    }

    /* Remove archived chat from active sidebar (or reset if it was the only one) */
    if (s->count <= 1) {
        ChatStore_ResetActive(s, c, cv, welcomeMsg);
    } else {
        short i;
        DisposeHandle(s->sessions[s->activeIdx]);
        s->sessions[s->activeIdx] = NULL;
        for (i = s->activeIdx; i < s->count - 1; i++) {
            s->sessions[i] = s->sessions[i + 1];
        }
        s->sessions[s->count - 1] = NULL;
        s->count--;
        if (s->activeIdx >= s->count) {
            s->activeIdx = (short)(s->count - 1);
        }
        ChatStore_LoadActive(s, c, cv);
    }

    ChatStore_ScanArchive(s);
    ChatStore_SaveToDisk(s);
    ChatStore_SyncSidebar(s, cv);
    return true;
}

Boolean ChatStore_UnarchiveAt(ChatStore *s, short archIdx,
                              ScimitarClient *c, ChatView *cv,
                              char *restoredTitleOut, short titleCap,
                              char *errOut, short errCap)
{
    int16_t vRef = 0;
    int32_t dirID = 0;
    char fileName[32];
    Str255 pName;
    Handle h;
    Boolean replaceEmpty = false;
    size_t flen;

    if (!s || archIdx < 0 || archIdx >= s->archiveCount) {
        if (errOut) snprintf(errOut, (size_t)errCap, "Archived chat not found.");
        return false;
    }
    if (!LocateArchiveFolder(false, &vRef, &dirID)) {
        if (errOut) snprintf(errOut, (size_t)errCap, "Archive folder not found.");
        return false;
    }

    strncpy(fileName, s->archive[archIdx].fileName, sizeof(fileName) - 1);
    fileName[sizeof(fileName) - 1] = '\0';

    h = LoadArchivedSessionFile(vRef, dirID, fileName);
    if (!h) {
        if (errOut) snprintf(errOut, (size_t)errCap, "Could not read archived chat file.");
        return false;
    }

    if (restoredTitleOut && titleCap > 1) {
        HLock(h);
        strncpy(restoredTitleOut, ((const ChatSession *)*h)->title, (size_t)(titleCap - 1));
        restoredTitleOut[titleCap - 1] = '\0';
        HUnlock(h);
    }

    ChatStore_SaveActive(s, c, cv);

    /* Replace single empty untitled placeholder chat if present */
    if (s->count == 1 && s->sessions[0]) {
        HLock(s->sessions[0]);
        replaceEmpty = SessionIsEmptyUntitled((const ChatSession *)*s->sessions[0]);
        HUnlock(s->sessions[0]);
    }

    if (replaceEmpty) {
        DisposeHandle(s->sessions[0]);
        s->sessions[0] = h;
        s->activeIdx = 0;
    } else if (s->count < CHATSTORE_MAX) {
        s->sessions[s->count] = h;
        s->activeIdx = s->count;
        s->count++;
    } else {
        /* Active sidebar full: auto-archive oldest active chat before making room */
        if (s->sessions[0]) {
            Boolean hasContent;
            HLock(s->sessions[0]);
            hasContent = SessionHasContent((const ChatSession *)*s->sessions[0]);
            HUnlock(s->sessions[0]);
            if (hasContent && !ArchiveSessionHandle(s->sessions[0], NULL, 0)) {
                DisposeHandle(h);
                if (errOut) {
                    snprintf(errOut, (size_t)errCap,
                             "Active chats full and auto-archive failed.");
                }
                return false;
            }
            DisposeHandle(s->sessions[0]);
        }
        memmove(&s->sessions[0], &s->sessions[1], sizeof(Handle) * (CHATSTORE_MAX - 1));
        s->sessions[CHATSTORE_MAX - 1] = h;
        s->activeIdx = CHATSTORE_MAX - 1;
    }

    ChatStore_LoadActive(s, c, cv);
    ChatStore_SaveToDisk(s);

    /* Remove restored file from Archive folder after active store is saved */
    flen = strlen(fileName);
    if (flen > 31) flen = 31;
    pName[0] = (unsigned char)flen;
    memcpy(pName + 1, fileName, flen);
    HDelete(vRef, dirID, pName);

    ChatStore_ScanArchive(s);
    ChatStore_SyncSidebar(s, cv);
    return true;
}

Boolean ChatStore_DeleteArchivedAt(ChatStore *s, short archIdx, ChatView *cv)
{
    int16_t vRef = 0;
    int32_t dirID = 0;
    Str255 pName;
    size_t flen;
    OSErr err;

    if (!s || archIdx < 0 || archIdx >= s->archiveCount) return false;
    if (!LocateArchiveFolder(false, &vRef, &dirID)) return false;

    flen = strlen(s->archive[archIdx].fileName);
    if (flen > 31) flen = 31;
    pName[0] = (unsigned char)flen;
    memcpy(pName + 1, s->archive[archIdx].fileName, flen);

    err = HDelete(vRef, dirID, pName);
    ChatStore_ScanArchive(s);
    if (cv) ChatStore_SyncSidebar(s, cv);
    return (err == noErr);
}
