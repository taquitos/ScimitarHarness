#include "chatstore.h"

#include <Memory.h>
#include <string.h>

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
