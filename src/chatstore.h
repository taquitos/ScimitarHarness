#ifndef SCIMITAR_CHATSTORE_H
#define SCIMITAR_CHATSTORE_H

#include <Types.h>
#include <stdint.h>

#include "mactcp.h"
#include "chatview.h"

#define CHATSTORE_MAX       CHAT_SIDEBAR_MAX
#define CHATSTORE_POOL_SIZE 16384

typedef struct {
    char                 title[CHAT_TITLE_MAX];
    Boolean              hasTitle;
    Boolean              isNaming;
    char                 firstPrompt[384];

    ScimitarHistoryState netState;

    short                bubbleCount;
    uint8_t              bubbleRole[CHAT_MAX_BUBBLES];
    uint16_t             bubbleOff[CHAT_MAX_BUBBLES];
    uint16_t             bubbleLen[CHAT_MAX_BUBBLES];
    uint16_t             poolUsed;
    char                 pool[CHATSTORE_POOL_SIZE];
} ChatSession;

typedef struct {
    Handle sessions[CHATSTORE_MAX]; /* TempNewHandle(sizeof(ChatSession)) */
    short  count;
    short  activeIdx;
} ChatStore;

Boolean ChatStore_Init(ChatStore *s, const ScimitarClient *c, const ChatView *cv);
void    ChatStore_Dispose(ChatStore *s);

/* Persist/restore all chats to System Folder:Preferences:ScimitarHarness Chats */
Boolean ChatStore_SaveToDisk(const ChatStore *s);
Boolean ChatStore_LoadFromDisk(ChatStore *s, ScimitarClient *c, ChatView *cv);

/* Export active chat bubbles as plain-text SimpleText file */
Boolean ChatStore_ExportActive(const ChatStore *s, const ChatView *cv,
                               char *savedNameOut, short savedNameCap);

void    ChatStore_SaveActive(ChatStore *s, const ScimitarClient *c, const ChatView *cv);
void    ChatStore_LoadActive(ChatStore *s, ScimitarClient *c, ChatView *cv);

Boolean ChatStore_NewChat(ChatStore *s, ScimitarClient *c, ChatView *cv,
                          const char *welcomeMsg);
Boolean ChatStore_SwitchTo(ChatStore *s, short idx, ScimitarClient *c, ChatView *cv);
void    ChatStore_DeleteActive(ChatStore *s, ScimitarClient *c, ChatView *cv,
                               const char *welcomeMsg);
void    ChatStore_ResetActive(ChatStore *s, ScimitarClient *c, ChatView *cv,
                              const char *welcomeMsg);

Boolean ChatStore_ActiveHasTitle(const ChatStore *s);
void    ChatStore_RecordFirstPrompt(ChatStore *s, const char *prompt);
Boolean ChatStore_GetActiveFirstPrompt(const ChatStore *s, char *out, short outSize);
void    ChatStore_SetActiveTitle(ChatStore *s, const char *title, Boolean finalTitle);
void    ChatStore_SetActiveNaming(ChatStore *s, Boolean isNaming);
void    ChatStore_GetActiveTitle(const ChatStore *s, char *out, short outSize);

void    ChatStore_SyncSidebar(const ChatStore *s, ChatView *cv);

#endif /* SCIMITAR_CHATSTORE_H */
