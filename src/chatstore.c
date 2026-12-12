#include "chatstore.h"

#include <Files.h>
#include <Memory.h>
#include <stdio.h>
#include <string.h>

static const unsigned char kChatsFileName[] = "\pScimitarHarness Chats";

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

#define CHATSTORE_FILE_MAGIC   0x53434854UL /* 'SCHT' */
#define CHATSTORE_FILE_VERSION 1u

typedef struct {
    uint32_t magic;
    uint16_t version;
    int16_t  count;
    int16_t  activeIdx;
    uint16_t reserved;
    uint32_t sessionSize;
} ChatStoreFileHeader;

static void LocateChatsFolder(int16_t *vRefNum, int32_t *dirID)
{
    if (FindFolder(kOnSystemDisk, kPreferencesFolderType, true, vRefNum, dirID) != noErr) {
        *vRefNum = 0;
        *dirID = 0;
    }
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
        ChatView_AddBubbleNoDraw(cv, (ChatRole)sess->bubbleRole[i], txt);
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
    if (c) Scimitar_ExportHistory(c, &sess->netState);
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
        /* Evict oldest inactive chat (index 0) when at capacity */
        if (s->sessions[0]) DisposeHandle(s->sessions[0]);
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
        HUnlock(h);
    }

    Scimitar_ClearHistory(c);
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
    ChatView_SetSidebar(cv, items, n, s->activeIdx);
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
        hdr.sessionSize != (uint32_t)sizeof(ChatSession) ||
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
        nbytes = (long)sizeof(ChatSession);
        err = FSRead(refNum, &nbytes, *h);
        if (err == noErr && nbytes == (long)sizeof(ChatSession)) {
            ((ChatSession *)*h)->isNaming = false;
            ((ChatSession *)*h)->title[CHAT_TITLE_MAX - 1] = '\0';
        }
        HUnlock(h);
        if (err != noErr || nbytes != (long)sizeof(ChatSession)) {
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

Boolean ChatStore_ExportActive(const ChatStore *s, const ChatView *cv,
                               char *savedNameOut, short savedNameCap)
{
    char title[CHAT_TITLE_MAX];
    char fname[32];
    Str255 pName;
    int16_t vRef = 0;
    int32_t dirID = 0;
    short refNum = 0;
    short i, fn = 0;
    OSErr err;

    if (!s || !cv) return false;
    ChatStore_GetActiveTitle(s, title, (short)sizeof(title));
    if (!title[0]) strncpy(title, "ScimitarChat", sizeof(title) - 1);

    /* Sanitize into a valid <=31-char Classic Mac HFS filename */
    for (i = 0; title[i] && fn < 24; i++) {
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
                                   title);
        FSWrite(refNum, &hlen, hdrLine);
    }

    for (i = 0; i < cv->bubbleCount; i++) {
        const ChatBubble *b = &cv->bubbles[i];
        const char *tag = "System";
        char prefix[32];
        long plen, tlen;
        if (b->role == CHAT_ROLE_USER) tag = "You";
        else if (b->role == CHAT_ROLE_ASSISTANT) tag = "Assistant";
        else if (b->role == CHAT_ROLE_TOOL) tag = "Tool";
        else if (b->role == CHAT_ROLE_ERROR) tag = "Error";

        plen = (long)snprintf(prefix, sizeof(prefix), "[%s]\r", tag);
        FSWrite(refNum, &plen, prefix);
        if (b->textLen > 0) {
            tlen = (long)b->textLen;
            FSWrite(refNum, &tlen, b->text);
        }
        plen = 2;
        FSWrite(refNum, &plen, "\r\r");
    }

    FSClose(refNum);
    if (savedNameOut && savedNameCap > 1) {
        strncpy(savedNameOut, fname, (size_t)(savedNameCap - 1));
        savedNameOut[savedNameCap - 1] = '\0';
    }
    return true;
}
