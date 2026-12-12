/*
 * ScimitarHarness - Classic 68k Macintosh AI chat harness.
 * Color QuickDraw chat bubbles (user right, assistant left) + live animated
 * states (Ready, Connecting, Working, Thinking, Streaming, Error) over native
 * MacTCP (.IPP) OpenAI-compatible SSE streaming.
 */
#include <Types.h>
#include <Quickdraw.h>
#include <Fonts.h>
#include <Windows.h>
#include <Menus.h>
#include <Events.h>
#include <Dialogs.h>
#include <TextEdit.h>
#include <Memory.h>
#include <OSUtils.h>
#include <ToolUtils.h>
#include <Files.h>
#include <Processes.h>
#include <Resources.h>

#ifndef kHasBundle
#define kHasBundle     0x2000
#endif
#ifndef kHasBeenInited
#define kHasBeenInited 0x0100
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "prefs.h"
#include "mactcp.h"
#include "chatview.h"
#include "chatstore.h"
#include "memory.h"
#include "skills.h"
#include "tools.h"

/* Resource IDs */
#define rMenuBar          128
#define rWindow           128
#define rAboutAlert       128
#define rSettingsDialog   129
#define rToolApproveDlg   130
#define rArchiveDialog    131

/* Menu IDs & items */
#define mApple          128
#define iAbout          1

#define mFile           129
#define iNewChat        1
#define iArchiveChat    2
#define iArchivedChats  3
#define iClear          4
#define iDeleteChat     5
#define iCompact        7
#define iExport         8
#define iSettings       10
#define iQuit           12

#define mEdit           130
#define iCut            1
#define iCopy           2
#define iPaste          3
#define iSelectAll      5

/* Unified Settings dialog item numbers */
#define kDlgOK          1
#define kDlgCancel      2
#define kDlgHost        4
#define kDlgPort        6
#define kDlgPath        8
#define kDlgModel       10
#define kDlgApiKey      12
#define kDlgReasoning   14
#define kDlgMaxTokens   16
#define kDlgCtxWindow   18
#define kDlgCompactPct     20
#define kDlgSystem         22
#define kDlgHarness        24
#define kDlgToolsChk       26
#define kDlgMaxTurns       28
#define kDlgAutoApproveChk 29
#define kDlgMemoryChk      30
#define kDlgModeLbl        31
#define kDlgModeBtn        32
#define kDlgEvidenceChk    33

/* Tool Approval dialog item numbers */
#define kApproveOnce       1
#define kApproveDeny       2
#define kApproveSession    3
#define kApproveSummary    5
#define kApproveArgs       6

/* Archived Chats dialog item numbers */
#define kArchUnarchive     1
#define kArchClose         2
#define kArchExport        3
#define kArchDelete        4
#define kArchHeader        5
#define kArchList          6
#define kArchPreview       7

/* Classic Mac font & control IDs */
#define kFontSystem     0
#define kFontGeneva     3
#define kPushButProc    0
#define kScrollBarProc  16

/* Window content layout (608 x 314): left chat sidebar + right chat viewport */
static const Rect kSidebarRect = {   8,   8, 290, 156 };
static const Rect kLogFrame    = {   8, 164, 240, 584 };
static const Rect kScrollRect  = {   8, 584, 240, 600 };
static const Rect kInputFrame  = { 248, 164, 290, 514 };
static const Rect kInputView   = { 252, 168, 286, 510 };
static const Rect kButtonRect  = { 253, 524, 285, 600 };
static const Rect kStatusRect  = { 295,   8, 312, 600 };

static WindowPtr      gWindow    = NULL;
static TEHandle       gInputTE   = NULL;
static ControlHandle  gScrollBar = NULL;
static ControlHandle  gSendBtn   = NULL;
static Boolean        gDone      = false;

static ScimitarClient gClient;
static ChatView       gChatView;
static ChatStore      gChatStore;

static const char kWelcomeReady[] =
    "ScimitarHarness ready. Type a message below and press Return.";
static const char kWelcomeFirst[] =
    "Welcome to ScimitarHarness! Open File -> Settings... (Cmd-,) to configure.";

static void CToP(const char *src, Str255 dst)
{
    size_t n = strlen(src);
    if (n > 255) n = 255;
    dst[0] = (unsigned char)n;
    memcpy(dst + 1, src, n);
}

static void PToC(ConstStr255Param src, char *dst, short dstSize)
{
    short n = src[0];
    if (n >= dstSize) n = dstSize - 1;
    memcpy(dst, src + 1, (size_t)n);
    dst[n] = '\0';
}

static void FormatTokBadge(uint32_t n, char *out, size_t cap)
{
    if (n < 1000u) {
        snprintf(out, cap, "%lu", (unsigned long)n);
    } else if (n < 10000u) {
        uint32_t tenths = (n + 50u) / 100u;
        if ((tenths % 10u) == 0) {
            snprintf(out, cap, "%luk", (unsigned long)(tenths / 10u));
        } else {
            snprintf(out, cap, "%lu.%luk", (unsigned long)(tenths / 10u),
                     (unsigned long)(tenths % 10u));
        }
    } else if (n < 1000000u) {
        snprintf(out, cap, "%luk", (unsigned long)((n + 500u) / 1000u));
    } else {
        uint32_t tenths = (n + 50000u) / 100000u;
        if ((tenths % 10u) == 0) {
            snprintf(out, cap, "%luM", (unsigned long)(tenths / 10u));
        } else {
            snprintf(out, cap, "%lu.%luM", (unsigned long)(tenths / 10u),
                     (unsigned long)(tenths % 10u));
        }
    }
}

static void SyncContextMeter(void)
{
    uint32_t used = 0, total = 0;
    Scimitar_GetContextStats(&gClient, &used, &total, NULL, NULL);
    ChatView_SetContext(&gChatView, used, total, gClient.prefs.autoCompactPct);
}

static void FormatReadyStatus(char *buf, size_t cap)
{
    char shortModel[32];
    Prefs_ShortModelName(gClient.prefs.model, shortModel, (short)sizeof(shortModel));
    snprintf(buf, cap, "Ready  |  %s  |  %s  (Cmd-, Settings)",
             shortModel, Prefs_ModeShortName(gClient.activeMode));
}

static void UpdateWindowTitle(void)
{
    char title[CHAT_TITLE_MAX];
    char full[112];
    Str255 pstr;

    if (!gWindow) return;
    ChatStore_GetActiveTitle(&gChatStore, title, (short)sizeof(title));
    if (title[0] && strcmp(title, "New Chat") != 0) {
        snprintf(full, sizeof(full), "ScimitarHarness - %s", title);
    } else {
        snprintf(full, sizeof(full), "ScimitarHarness");
    }
    CToP(full, pstr);
    SetWTitle(gWindow, pstr);
}

static void DrawDefaultButtonOutline(Boolean active)
{
    Rect r = kButtonRect;
    GrafPtr savePort;

    if (!gWindow) return;
    GetPort(&savePort);
    SetPort(gWindow);
    InsetRect(&r, -4, -4);
    PenSize(3, 3);
    PenPat(active ? &qd.black : &qd.white);
    FrameRoundRect(&r, 16, 16);
    PenNormal();
    SetPort(savePort);
}

static void UpdateSendButton(Boolean busy)
{
    if (!gSendBtn) return;
    SetControlTitle(gSendBtn, busy ? "\pStop" : "\pSend");
    DrawDefaultButtonOutline(!busy);
}

static pascal void ScrollActionProc(ControlHandle ctl, short part)
{
    (void)ctl;
    ChatView_HandleScrollPart(&gChatView, part);
}

/* Callbacks from ScimitarClient */
static void OnStateChange(ScimitarUIState st, uint32_t metric, void *ctx)
{
    char buf[160];
    char shortModel[32];
    const char *modeTag = Prefs_ModeShortName(gClient.activeMode);
    (void)ctx;

    Prefs_ShortModelName(gClient.prefs.model, shortModel, (short)sizeof(shortModel));
    SyncContextMeter();

    switch (st) {
    case SCIM_UI_READY:
        FormatReadyStatus(buf, sizeof(buf));
        ChatView_SetState(&gChatView, SCIM_UI_READY, metric, buf);
        UpdateSendButton(false);
        break;
    case SCIM_UI_CONNECTING:
        snprintf(buf, sizeof(buf), "Connecting to %s [%s]...",
                 shortModel, modeTag);
        ChatView_SetState(&gChatView, SCIM_UI_CONNECTING, metric, buf);
        UpdateSendButton(true);
        break;
    case SCIM_UI_WORKING:
        snprintf(buf, sizeof(buf), "Working -- %s [%s]...",
                 shortModel, modeTag);
        ChatView_SetState(&gChatView, SCIM_UI_WORKING, metric, buf);
        break;
    case SCIM_UI_THINKING:
        snprintf(buf, sizeof(buf), "Thinking [%s]... (%lu chars)",
                 modeTag, (unsigned long)metric);
        ChatView_SetState(&gChatView, SCIM_UI_THINKING, metric, buf);
        break;
    case SCIM_UI_STREAMING:
        snprintf(buf, sizeof(buf), "Streaming %s [%s]... (%lu chars)",
                 shortModel, modeTag, (unsigned long)metric);
        ChatView_SetState(&gChatView, SCIM_UI_STREAMING, metric, buf);
        break;
    case SCIM_UI_TOOL:
        snprintf(buf, sizeof(buf), "Running Mac tool (%lu)...", (unsigned long)(metric ? metric : 1));
        ChatView_SetState(&gChatView, SCIM_UI_TOOL, metric, buf);
        UpdateSendButton(true);
        break;
    case SCIM_UI_COMPACTING:
        if (metric > 0) {
            snprintf(buf, sizeof(buf), "Compacting context... (%lu)",
                     (unsigned long)metric);
        } else {
            snprintf(buf, sizeof(buf), "Compacting context...");
        }
        ChatView_SetState(&gChatView, SCIM_UI_COMPACTING, metric, buf);
        UpdateSendButton(true);
        break;
    case SCIM_UI_NAMING:
        snprintf(buf, sizeof(buf), "Naming chat...");
        ChatView_SetState(&gChatView, SCIM_UI_NAMING, metric, buf);
        break;
    case SCIM_UI_ERROR:
        /* Final error message is set in OnDone / OnCompacted */
        break;
    }
}

static void SetDlgText(DialogPtr dlg, short itemNo, const char *cstr);
static void SetDlgCheck(DialogPtr dlg, short itemNo, Boolean checked);
static Boolean GetDlgCheck(DialogPtr dlg, short itemNo);

/* Modal classic Mac Tool Approval dialog for mutating tools */
static Boolean PromptToolApproval(const char *toolName, const char *argsJSON)
{
    DialogPtr dlg;
    short itemHit = 0;
    char summary[160];
    char preview[240];
    short plen;

    dlg = GetNewDialog(rToolApproveDlg, NULL, (WindowPtr)-1);
    if (!dlg) return false;

    Tools_FormatSummary(toolName, argsJSON, summary, (short)sizeof(summary));
    SetDlgText(dlg, kApproveSummary, summary);

    strncpy(preview, argsJSON ? argsJSON : "{}", sizeof(preview) - 1);
    preview[sizeof(preview) - 1] = '\0';
    plen = (short)strlen(preview);
    if (plen > 220) {
        preview[217] = '.'; preview[218] = '.'; preview[219] = '.'; preview[220] = '\0';
    }
    SetDlgText(dlg, kApproveArgs, preview);

    do {
        ModalDialog(NULL, &itemHit);
    } while (itemHit != kApproveOnce && itemHit != kApproveDeny && itemHit != kApproveSession);

    DisposeDialog(dlg);
    if (gWindow) SetPort(gWindow);

    if (itemHit == kApproveSession) {
        Tools_ApproveForSession(toolName);
        return true;
    }
    return (itemHit == kApproveOnce);
}

static Boolean OnToolCall(const char *toolName, const char *argsJSON,
                          char *resultOut, short resultCap, void *ctx)
{
    char summary[140];
    char card[384];
    char snippet[180];
    Boolean ok = false;
    short i, j;
    (void)ctx;

    Tools_FormatSummary(toolName, argsJSON, summary, (short)sizeof(summary));
    snprintf(card, sizeof(card), "Running %s...", summary);
    ChatView_SetState(&gChatView, SCIM_UI_TOOL, 1, card);

    /* Drop empty pending assistant placeholder so tool card appears above final reply */
    if (gChatView.activeAssistantIdx >= 0 &&
        gChatView.activeAssistantIdx < gChatView.bubbleCount &&
        gChatView.bubbles[gChatView.activeAssistantIdx].textLen == 0) {
        ChatView_EndAssistant(&gChatView, true, NULL);
    }

    if (Tools_RequiresApproval(toolName) &&
        !gClient.prefs.autoApproveWrites &&
        !Tools_IsSessionApproved(toolName)) {
        if (!PromptToolApproval(toolName, argsJSON)) {
            snprintf(resultOut, (size_t)resultCap, "User denied execution of %s.", toolName);
            snprintf(card, sizeof(card), "%s\r[Denied by user]", summary);
            ChatView_AddBubble(&gChatView, CHAT_ROLE_TOOL, card);
            ChatView_BeginAssistant(&gChatView);
            ChatStore_SaveActive(&gChatStore, &gClient, &gChatView);
            return false;
        }
    }

    ok = Tools_Execute(toolName, argsJSON, resultOut, resultCap);

    /* Build compact 2-line preview snippet for the inline tool card */
    for (i = 0, j = 0; resultOut[i] && j < (short)sizeof(snippet) - 4; i++) {
        char ch = resultOut[i];
        if (ch == '\n' || ch == '\r') {
            if (j > 0 && snippet[j - 1] != ' ') snippet[j++] = ' ';
        } else {
            snippet[j++] = ch;
        }
    }
    if (resultOut[i]) {
        snippet[j++] = '.'; snippet[j++] = '.'; snippet[j++] = '.';
    }
    snippet[j] = '\0';

    snprintf(card, sizeof(card), "%s\r-> %s", summary, snippet[0] ? snippet : "(ok)");
    ChatView_AddBubble(&gChatView, CHAT_ROLE_TOOL, card);
    ChatView_BeginAssistant(&gChatView);
    ChatStore_SaveActive(&gChatStore, &gClient, &gChatView);
    return ok;
}

static void OnToken(const char *text, short len, void *ctx)
{
    (void)ctx;
    ChatView_AppendAssistant(&gChatView, text, len);
    SyncContextMeter();
}

static void OnTitle(const char *title, void *ctx)
{
    (void)ctx;
    ChatStore_SetActiveTitle(&gChatStore, title, true);
    ChatStore_SaveActive(&gChatStore, &gClient, &gChatView);
    ChatStore_SaveToDisk(&gChatStore);
    ChatStore_SyncSidebar(&gChatStore, &gChatView);
    UpdateWindowTitle();
}

static void OnDone(Boolean ok, const char *errMsg, void *ctx)
{
    char buf[160];
    (void)ctx;

    ChatView_EndAssistant(&gChatView, ok, errMsg);
    ChatStore_SaveActive(&gChatStore, &gClient, &gChatView);
    ChatStore_SaveToDisk(&gChatStore);
    SyncContextMeter();
    if (!ok && errMsg && errMsg[0]) {
        ChatView_SetState(&gChatView, SCIM_UI_ERROR, 0, errMsg);
        UpdateSendButton(false);
        return;
    }

    FormatReadyStatus(buf, sizeof(buf));
    ChatView_SetState(&gChatView, SCIM_UI_READY, gClient.streamChars, buf);
    UpdateSendButton(false);

    /* Ask the LLM for a 5-8 word title after the first successful exchange in an untitled chat */
    if (ok && !ChatStore_ActiveHasTitle(&gChatStore)) {
        char firstPrompt[384];
        if (ChatStore_GetActiveFirstPrompt(&gChatStore, firstPrompt, (short)sizeof(firstPrompt))) {
            ChatStore_SetActiveNaming(&gChatStore, true);
            ChatStore_SyncSidebar(&gChatStore, &gChatView);
            if (!Scimitar_StartTitle(&gClient, firstPrompt, NULL, 0)) {
                char fallback[CHAT_TITLE_MAX];
                Scimitar_MakeFallbackTitle(firstPrompt, fallback, (short)sizeof(fallback));
                OnTitle(fallback, NULL);
            }
        }
    }
}

static void OnCompacted(uint32_t beforeTokens, uint32_t afterTokens,
                        Boolean ok, const char *errMsg,
                        Boolean autoTriggered, void *ctx)
{
    char bStr[16], aStr[16], msg[160];
    (void)ctx;

    /* Drop any empty pending assistant placeholder so the compaction pill sits above the next reply */
    if (gChatView.activeAssistantIdx >= 0 &&
        gChatView.activeAssistantIdx < gChatView.bubbleCount &&
        gChatView.bubbles[gChatView.activeAssistantIdx].textLen == 0) {
        ChatView_EndAssistant(&gChatView, true, NULL);
    }

    SyncContextMeter();
    if (ok) {
        FormatTokBadge(beforeTokens, bStr, sizeof(bStr));
        FormatTokBadge(afterTokens, aStr, sizeof(aStr));
        snprintf(msg, sizeof(msg), "%s: %s -> %s tok (harness refreshed)",
                 autoTriggered ? "Auto-compacted context" : "Compacted context",
                 bStr, aStr);
        ChatView_AddBubble(&gChatView, CHAT_ROLE_SYSTEM, msg);
    } else if (errMsg && errMsg[0]) {
        ChatView_AddBubble(&gChatView, CHAT_ROLE_ERROR, errMsg);
        ChatView_SetState(&gChatView, SCIM_UI_ERROR, 0, errMsg);
    }
    ChatStore_SaveActive(&gChatStore, &gClient, &gChatView);
    ChatStore_SaveToDisk(&gChatStore);

    if (gClient.state == SCIM_IDLE) {
        if (ok) {
            FormatReadyStatus(msg, sizeof(msg));
            ChatView_SetState(&gChatView, SCIM_UI_READY, afterTokens, msg);
        }
        UpdateSendButton(false);
    }
}

static Boolean EnsureIdleForChatSwitch(void)
{
    if (gClient.state == SCIM_IDLE) return true;
    if (gClient.activeOp == SCIM_OP_TITLE) {
        Scimitar_Abort(&gClient);
        return true;
    }
    SysBeep(10);
    return false;
}

static void NewChat(void)
{
    char buf[160];
    if (!EnsureIdleForChatSwitch()) return;
    if (!ChatStore_NewChat(&gChatStore, &gClient, &gChatView, kWelcomeReady)) {
        SysBeep(10);
        return;
    }
    ChatStore_SaveToDisk(&gChatStore);
    SyncContextMeter();
    FormatReadyStatus(buf, sizeof(buf));
    ChatView_SetState(&gChatView, SCIM_UI_READY, 0, buf);
    UpdateWindowTitle();
    UpdateSendButton(false);
}

static void SwitchChat(short idx)
{
    char buf[160];
    if (!EnsureIdleForChatSwitch()) return;
    if (!ChatStore_SwitchTo(&gChatStore, idx, &gClient, &gChatView)) return;
    SyncContextMeter();
    FormatReadyStatus(buf, sizeof(buf));
    ChatView_SetState(&gChatView, SCIM_UI_READY, 0, buf);
    UpdateWindowTitle();
    UpdateSendButton(false);
}

static void DeleteChat(void)
{
    char buf[160];
    if (!EnsureIdleForChatSwitch()) return;
    ChatStore_DeleteActive(&gChatStore, &gClient, &gChatView, kWelcomeReady);
    ChatStore_SaveToDisk(&gChatStore);
    SyncContextMeter();
    FormatReadyStatus(buf, sizeof(buf));
    ChatView_SetState(&gChatView, SCIM_UI_READY, 0, buf);
    UpdateWindowTitle();
    UpdateSendButton(false);
}

static void ArchiveChat(void)
{
    char title[CHAT_TITLE_MAX];
    char errBuf[128];
    char statusBuf[160];

    if (!EnsureIdleForChatSwitch()) return;
    title[0] = '\0';
    errBuf[0] = '\0';
    if (!ChatStore_ArchiveActive(&gChatStore, &gClient, &gChatView, kWelcomeReady,
                                 title, (short)sizeof(title),
                                 errBuf, (short)sizeof(errBuf))) {
        if (errBuf[0]) {
            ChatView_AddBubble(&gChatView, CHAT_ROLE_SYSTEM, errBuf);
        }
        SysBeep(6);
        return;
    }

    SyncContextMeter();
    snprintf(statusBuf, sizeof(statusBuf), "Archived: %s  |  %s", title[0] ? title : "Chat",
             Prefs_ModeShortName(gClient.activeMode));
    ChatView_SetState(&gChatView, SCIM_UI_READY, 0, statusBuf);
    UpdateWindowTitle();
    UpdateSendButton(false);
}

static void UnarchiveChat(short archIdx)
{
    char title[CHAT_TITLE_MAX];
    char errBuf[128];
    char statusBuf[160];

    if (!EnsureIdleForChatSwitch()) return;
    title[0] = '\0';
    errBuf[0] = '\0';
    if (!ChatStore_UnarchiveAt(&gChatStore, archIdx, &gClient, &gChatView,
                               title, (short)sizeof(title),
                               errBuf, (short)sizeof(errBuf))) {
        ChatView_AddBubble(&gChatView, CHAT_ROLE_ERROR,
                           errBuf[0] ? errBuf : "Could not unarchive chat.");
        return;
    }

    SyncContextMeter();
    snprintf(statusBuf, sizeof(statusBuf), "Restored: %s  |  %s", title[0] ? title : "Chat",
             Prefs_ModeShortName(gClient.activeMode));
    ChatView_SetState(&gChatView, SCIM_UI_READY, 0, statusBuf);
    UpdateWindowTitle();
    UpdateSendButton(false);
}

static void DoArchiveDialog(void);

static void ClearChat(void)
{
    char buf[160];
    if (gClient.state != SCIM_IDLE) {
        Scimitar_Abort(&gClient);
    }
    ChatStore_ResetActive(&gChatStore, &gClient, &gChatView, kWelcomeReady);
    ChatStore_SaveToDisk(&gChatStore);
    SyncContextMeter();
    FormatReadyStatus(buf, sizeof(buf));
    ChatView_SetState(&gChatView, SCIM_UI_READY, 0, buf);
    UpdateWindowTitle();
    UpdateSendButton(false);
}

static void ExportChatNow(void)
{
    char savedName[48];
    char msg[128];
    savedName[0] = '\0';
    if (ChatStore_ExportActive(&gChatStore, &gChatView, savedName, (short)sizeof(savedName))) {
        snprintf(msg, sizeof(msg), "Exported chat to Desktop: %s", savedName);
        ChatView_AddBubble(&gChatView, CHAT_ROLE_SYSTEM, msg);
    } else {
        ChatView_AddBubble(&gChatView, CHAT_ROLE_ERROR, "Could not export chat to Desktop.");
    }
}

static void CompactChatNow(void)
{
    char errBuf[128];
    if (gClient.state != SCIM_IDLE) {
        SysBeep(10);
        return;
    }
    errBuf[0] = '\0';
    if (!Scimitar_StartCompact(&gClient, errBuf, sizeof(errBuf))) {
        ChatView_AddBubble(&gChatView, CHAT_ROLE_SYSTEM, errBuf);
        return;
    }
    UpdateSendButton(true);
}

static Boolean HandleSlashCommand(const char *cmdLine, char *sendPromptOut, short sendPromptCap)
{
    char verb[32];
    const char *arg;
    short i = 0;

    if (!cmdLine || cmdLine[0] != '/') return false;
    while (cmdLine[i] && cmdLine[i] != ' ' && cmdLine[i] != '\t' && i < (short)sizeof(verb) - 1) {
        char ch = cmdLine[i];
        if (ch >= 'A' && ch <= 'Z') ch = (char)(ch + 32);
        verb[i++] = ch;
    }
    verb[i] = '\0';
    arg = cmdLine + i;
    while (*arg == ' ' || *arg == '\t') arg++;

    if (strcmp(verb, "/help") == 0) {
        ChatView_AddBubble(&gChatView, CHAT_ROLE_SYSTEM,
            "Commands: /help, /skills, /skill <name> [prompt], /memory, "
            "/remember <fact>, /forget, /new, /archive, /archived, "
            "/unarchive <n>, /clear, /compact, /export, "
            "/reasoning <none|low|high|xhigh>, "
            "/mode [coach|socratic|sparring|reference], "
            "/check [claim] (verify the last reply; tags: [FACT] [STEP] "
            "[ASSUMPTION] [CHECK])");
        return true;
    }
    if (strcmp(verb, "/mode") == 0) {
        uint8_t newMode;
        char msg[192];
        if (!arg[0]) {
            snprintf(msg, sizeof(msg),
                     "Coaching mode: %s (Settings default: %s)\r"
                     "Available: /mode <coach|socratic|sparring|reference>",
                     Prefs_ModeDisplayName(gClient.activeMode),
                     Prefs_ModeDisplayName(gClient.prefs.defaultMode));
            ChatView_AddBubble(&gChatView, CHAT_ROLE_SYSTEM, msg);
            return true;
        }
        if (!Prefs_ParseMode(arg, &newMode)) {
            ChatView_AddBubble(&gChatView, CHAT_ROLE_SYSTEM,
                "Usage: /mode <coach|socratic|sparring|reference>");
            return true;
        }
        gClient.activeMode = newMode;
        snprintf(msg, sizeof(msg), "Coaching mode set to %s for this chat.",
                 Prefs_ModeDisplayName(newMode));
        ChatView_AddBubble(&gChatView, CHAT_ROLE_SYSTEM, msg);
        ChatStore_SaveActive(&gChatStore, &gClient, &gChatView);
        ChatStore_SaveToDisk(&gChatStore);
        if (gClient.state == SCIM_IDLE) {
            char statusBuf[160];
            FormatReadyStatus(statusBuf, sizeof(statusBuf));
            ChatView_SetState(&gChatView, SCIM_UI_READY, 0, statusBuf);
        }
        return true;
    }
    if (strcmp(verb, "/new") == 0) {
        NewChat();
        return true;
    }
    if (strcmp(verb, "/archive") == 0) {
        ArchiveChat();
        return true;
    }
    if (strcmp(verb, "/archived") == 0) {
        if (strcmp(arg, "list") == 0) {
            short n = ChatStore_ScanArchive(&gChatStore);
            ChatStore_SyncSidebar(&gChatStore, &gChatView);
            if (n <= 0) {
                ChatView_AddBubble(&gChatView, CHAT_ROLE_SYSTEM,
                    "No archived chats. Use /archive or File -> Archive Chat.");
            } else {
                char listBuf[768];
                short pos = (short)snprintf(listBuf, sizeof(listBuf),
                                            "Archived Chats (%d) -- /unarchive <n>:", (int)n);
                for (short k = 0; k < n && pos < (short)sizeof(listBuf) - 64; k++) {
                    const ChatArchiveMeta *m = ChatStore_GetArchive(&gChatStore, k);
                    if (m) {
                        pos += (short)snprintf(listBuf + pos, sizeof(listBuf) - (size_t)pos,
                                               "\r%d. %s (%d msgs)",
                                               (int)(k + 1), m->title, (int)m->turnCount);
                    }
                }
                ChatView_AddBubble(&gChatView, CHAT_ROLE_SYSTEM, listBuf);
            }
        } else {
            DoArchiveDialog();
        }
        return true;
    }
    if (strcmp(verb, "/unarchive") == 0) {
        long idx = strtol(arg, NULL, 10);
        short n = ChatStore_ScanArchive(&gChatStore);
        ChatStore_SyncSidebar(&gChatStore, &gChatView);
        if (idx < 1 || idx > n) {
            ChatView_AddBubble(&gChatView, CHAT_ROLE_SYSTEM,
                "Usage: /unarchive <n>  (use /archived or File -> Archived Chats...)");
            return true;
        }
        UnarchiveChat((short)(idx - 1));
        return true;
    }
    if (strcmp(verb, "/clear") == 0) {
        ClearChat();
        return true;
    }
    if (strcmp(verb, "/compact") == 0) {
        CompactChatNow();
        return true;
    }
    if (strcmp(verb, "/export") == 0) {
        ExportChatNow();
        return true;
    }
    if (strcmp(verb, "/check") == 0) {
        char errBuf[160];
        if (gClient.state != SCIM_IDLE && gClient.activeOp != SCIM_OP_TITLE) {
            ChatView_AddBubble(&gChatView, CHAT_ROLE_SYSTEM,
                               "Busy: wait for the current reply to finish (or press Stop), then run /check.");
            return true;
        }
        errBuf[0] = '\0';
        /* Create the amber Verification bubble first so the pending caption reads "Verification" */
        ChatView_BeginVerify(&gChatView);
        if (!Scimitar_SendCheck(&gClient, arg, errBuf, (short)sizeof(errBuf))) {
            Boolean noReply = (strncmp(errBuf, "No AI reply", 11) == 0);
            char statusBuf[160];
            ChatView_EndAssistant(&gChatView, true, NULL);
            ChatView_AddBubble(&gChatView, noReply ? CHAT_ROLE_SYSTEM : CHAT_ROLE_ERROR,
                               errBuf[0] ? errBuf : "Could not start /check.");
            FormatReadyStatus(statusBuf, sizeof(statusBuf));
            ChatView_SetState(&gChatView, SCIM_UI_READY, 0, statusBuf);
            UpdateSendButton(false);
            return true;
        }
        ChatStore_SaveActive(&gChatStore, &gClient, &gChatView);
        UpdateSendButton(true);
        return true;
    }
    if (strcmp(verb, "/skills") == 0) {
        short n = Skills_Scan();
        char listBuf[768];
        short pos = (short)snprintf(listBuf, sizeof(listBuf),
                                    "Skills (%d in Preferences:ScimitarHarness Skills):", (int)n);
        for (short k = 0; k < n && pos < (short)sizeof(listBuf) - 48; k++) {
            const ScimitarSkillMeta *m = Skills_Get(k);
            if (m) {
                pos += (short)snprintf(listBuf + pos, sizeof(listBuf) - (size_t)pos,
                                       "\r/%s -- %s", m->name, m->desc);
            }
        }
        ChatView_AddBubble(&gChatView, CHAT_ROLE_SYSTEM, listBuf);
        return true;
    }
    if (strcmp(verb, "/memory") == 0) {
        const char *mem = Memory_GetText();
        if (mem && mem[0]) {
            char mBuf[1024];
            snprintf(mBuf, sizeof(mBuf), "Long-Term Memory:\r%s", mem);
            ChatView_AddBubble(&gChatView, CHAT_ROLE_SYSTEM, mBuf);
        } else {
            ChatView_AddBubble(&gChatView, CHAT_ROLE_SYSTEM,
                               "Long-Term Memory is empty. Use /remember <fact>.");
        }
        return true;
    }
    if (strcmp(verb, "/remember") == 0) {
        char err[128];
        if (!arg[0]) {
            ChatView_AddBubble(&gChatView, CHAT_ROLE_SYSTEM, "Usage: /remember <fact>");
            return true;
        }
        err[0] = '\0';
        if (Memory_AddEntry(arg, err, (short)sizeof(err))) {
            char okMsg[256];
            snprintf(okMsg, sizeof(okMsg), "Saved to Memory: %s", arg);
            ChatView_AddBubble(&gChatView, CHAT_ROLE_SYSTEM, okMsg);
            Scimitar_RefreshContextEstimate(&gClient);
            SyncContextMeter();
        } else {
            ChatView_AddBubble(&gChatView, CHAT_ROLE_ERROR, err[0] ? err : "Could not save memory.");
        }
        return true;
    }
    if (strcmp(verb, "/forget") == 0) {
        Memory_Clear();
        ChatView_AddBubble(&gChatView, CHAT_ROLE_SYSTEM, "Cleared Long-Term Memory.");
        Scimitar_RefreshContextEstimate(&gClient);
        SyncContextMeter();
        return true;
    }
    if (strcmp(verb, "/reasoning") == 0) {
        char msg[96];
        strncpy(gClient.prefs.reasoningEffort, arg, sizeof(gClient.prefs.reasoningEffort) - 1);
        gClient.prefs.reasoningEffort[sizeof(gClient.prefs.reasoningEffort) - 1] = '\0';
        Prefs_Save(&gClient.prefs);
        snprintf(msg, sizeof(msg), "Reasoning effort set to: %s",
                 gClient.prefs.reasoningEffort[0] ? gClient.prefs.reasoningEffort : "(default)");
        ChatView_AddBubble(&gChatView, CHAT_ROLE_SYSTEM, msg);
        return true;
    }
    if (strcmp(verb, "/skill") == 0) {
        char sname[SKILL_NAME_MAX];
        char body[1024];
        const char *rest;
        short sn = 0;

        while (arg[sn] && arg[sn] != ' ' && arg[sn] != '\t' && sn < (short)sizeof(sname) - 1) {
            sname[sn] = arg[sn];
            sn++;
        }
        sname[sn] = '\0';
        rest = arg + sn;
        while (*rest == ' ' || *rest == '\t') rest++;

        if (!sname[0]) {
            ChatView_AddBubble(&gChatView, CHAT_ROLE_SYSTEM,
                               "Usage: /skill <name> [prompt]  (see /skills)");
            return true;
        }
        if (!Skills_LoadBody(sname, body, (short)sizeof(body))) {
            ChatView_AddBubble(&gChatView, CHAT_ROLE_ERROR, body);
            return true;
        }
        if (rest[0] && sendPromptOut && sendPromptCap > 1) {
            snprintf(sendPromptOut, (size_t)sendPromptCap, "%s\r\rUser request: %s", body, rest);
            return false; /* Let SendPrompt send this skill-enriched prompt! */
        }
        ChatView_AddBubble(&gChatView, CHAT_ROLE_TOOL, body);
        return true;
    }

    /* Direct /<skill-name> [prompt] shorthand! */
    {
        char body[1024];
        if (verb[1] && Skills_LoadBody(verb + 1, body, (short)sizeof(body))) {
            if (arg[0] && sendPromptOut && sendPromptCap > 1) {
                snprintf(sendPromptOut, (size_t)sendPromptCap, "%s\r\rUser request: %s", body, arg);
                return false;
            }
            ChatView_AddBubble(&gChatView, CHAT_ROLE_TOOL, body);
            return true;
        }
    }

    ChatView_AddBubble(&gChatView, CHAT_ROLE_SYSTEM,
                       "Unknown command. Type /help for available commands.");
    return true;
}

static void SendPrompt(void)
{
    char prompt[SCIM_MAX_MSG_LEN];
    char errBuf[160];
    long len;
    Handle hText;
    short start, end;
    GrafPtr savePort;

    if (gClient.state != SCIM_IDLE && gClient.activeOp != SCIM_OP_TITLE) {
        Scimitar_Abort(&gClient);
        return;
    }

    len = (*gInputTE)->teLength;
    if (len <= 0) return;
    if (len >= (long)sizeof(prompt)) len = (long)sizeof(prompt) - 1;

    hText = (*gInputTE)->hText;
    HLock(hText);
    memcpy(prompt, *hText, (size_t)len);
    HUnlock(hText);
    prompt[len] = '\0';

    start = 0;
    while (start < len && (prompt[start] == ' ' || prompt[start] == '\r' ||
                           prompt[start] == '\n' || prompt[start] == '\t')) {
        start++;
    }
    end = (short)len;
    while (end > start && (prompt[end - 1] == ' ' || prompt[end - 1] == '\r' ||
                           prompt[end - 1] == '\n' || prompt[end - 1] == '\t')) {
        end--;
    }
    if (end <= start) return;
    prompt[end] = '\0';

    /* Clear input box */
    GetPort(&savePort);
    SetPort(gWindow);
    TESetSelect(0, (*gInputTE)->teLength, gInputTE);
    TEDelete(gInputTE);
    (*gInputTE)->destRect = kInputView;
    TECalText(gInputTE);
    SetPort(savePort);

    /* Handle /slash commands locally (or expand /skill <name> <prompt>) */
    {
        static char expanded[SCIM_MAX_MSG_LEN];
        const char *wirePrompt = prompt + start;
        const char *displayPrompt = prompt + start;

        expanded[0] = '\0';
        if (prompt[start] == '/') {
            if (HandleSlashCommand(prompt + start, expanded, (short)sizeof(expanded))) {
                return;
            }
            if (expanded[0]) {
                wirePrompt = expanded;
            }
        }

        /* Record initial prompt for preview + LLM 5-8 word chat naming */
        if (!ChatStore_ActiveHasTitle(&gChatStore)) {
            ChatStore_RecordFirstPrompt(&gChatStore, displayPrompt);
            ChatStore_SyncSidebar(&gChatStore, &gChatView);
            UpdateWindowTitle();
        }

        /* Right-aligned user bubble + placeholder left-side assistant bubble */
        ChatView_AddBubble(&gChatView, CHAT_ROLE_USER, displayPrompt);
        ChatView_BeginAssistant(&gChatView);
        ChatStore_SaveActive(&gChatStore, &gClient, &gChatView);

        errBuf[0] = '\0';
        if (!Scimitar_StartChat(&gClient, wirePrompt, errBuf, sizeof(errBuf))) {
            ChatView_EndAssistant(&gChatView, false, errBuf);
            ChatView_SetState(&gChatView, SCIM_UI_ERROR, 0, errBuf);
            return;
        }
    }

    UpdateSendButton(true);
}

static void SetDlgText(DialogPtr dlg, short itemNo, const char *cstr)
{
    short iType;
    Handle hItem;
    Rect box;
    size_t len;

    if (!dlg || !cstr) return;
    GetDialogItem(dlg, itemNo, &iType, &hItem, &box);
    if (!hItem) return;

    len = strlen(cstr);
    if (len <= 255) {
        Str255 pstr;
        CToP(cstr, pstr);
        SetDialogItemText(hItem, pstr);
    } else {
        /* Bypass Classic Mac Str255 255-byte cap for long prompt EditText items */
        GrafPtr savePort;
        DialogPeek dp = (DialogPeek)dlg;
        SetHandleSize(hItem, (Size)len);
        if (MemError() == noErr) {
            HLock(hItem);
            memcpy(*hItem, cstr, len);
            HUnlock(hItem);
            if (dp->editField + 1 == itemNo && dp->textH) {
                TESetText((Ptr)cstr, (long)len, dp->textH);
            }
            GetPort(&savePort);
            SetPort((WindowPtr)dlg);
            InvalRect(&box);
            SetPort(savePort);
        } else {
            Str255 pstr;
            CToP(cstr, pstr);
            SetDialogItemText(hItem, pstr);
        }
    }
}

static void GetDlgText(DialogPtr dlg, short itemNo, char *dst, short dstSize)
{
    short iType;
    Handle hItem;
    Rect box;
    DialogPeek dp;
    long len = 0;

    if (!dst || dstSize <= 1) return;
    dst[0] = '\0';
    if (!dlg) return;

    GetDialogItem(dlg, itemNo, &iType, &hItem, &box);
    dp = (DialogPeek)dlg;

    /* Read active TextEdit directly if this item currently has focus */
    if (dp->editField + 1 == itemNo && dp->textH) {
        TEHandle te = dp->textH;
        Handle hTxt = (*te)->hText;
        len = (*te)->teLength;
        if (len >= dstSize) len = dstSize - 1;
        if (hTxt && len > 0) {
            HLock(hTxt);
            memcpy(dst, *hTxt, (size_t)len);
            HUnlock(hTxt);
        }
        dst[len] = '\0';
        return;
    }

    if (hItem) {
        len = GetHandleSize(hItem);
        if (len >= dstSize) len = dstSize - 1;
        if (len > 0) {
            HLock(hItem);
            memcpy(dst, *hItem, (size_t)len);
            HUnlock(hItem);
        }
        dst[len] = '\0';
    }
}

static void SetDlgCheck(DialogPtr dlg, short itemNo, Boolean checked)
{
    short iType;
    Handle hItem;
    Rect box;
    GetDialogItem(dlg, itemNo, &iType, &hItem, &box);
    if (hItem) SetControlValue((ControlHandle)hItem, checked ? 1 : 0);
}

static Boolean GetDlgCheck(DialogPtr dlg, short itemNo)
{
    short iType;
    Handle hItem;
    Rect box;
    GetDialogItem(dlg, itemNo, &iType, &hItem, &box);
    if (!hItem) return false;
    return (GetControlValue((ControlHandle)hItem) != 0);
}

/* Custom TextEdit state for long Harness Prompt inside Settings dialog (>255 chars) */
static TEHandle sHarnessTE = NULL;
static Rect     sHarnessBox;
static Rect     sHarnessView;
static Boolean  sHarnessActive = false;

static void DrawHarnessBox(DialogPtr dlg)
{
    GrafPtr savePort;
    Rect r;
    if (!dlg || !sHarnessTE) return;
    GetPort(&savePort);
    SetPort((WindowPtr)dlg);
    r = sHarnessBox;
    EraseRect(&r);
    FrameRect(&r);
    TEUpdate(&sHarnessView, sHarnessTE);
    SetPort(savePort);
}

static void ActivateHarnessTE(DialogPtr dlg, Boolean selectAll)
{
    GrafPtr savePort;
    DialogPeek dp = (DialogPeek)dlg;
    if (!dlg || !sHarnessTE) return;
    GetPort(&savePort);
    SetPort((WindowPtr)dlg);
    if (dp->textH) TEDeactivate(dp->textH);
    sHarnessActive = true;
    TEActivate(sHarnessTE);
    if (selectAll) {
        TESetSelect(0, (*sHarnessTE)->teLength, sHarnessTE);
    }
    SetPort(savePort);
}

static void DeactivateHarnessTE(DialogPtr dlg)
{
    GrafPtr savePort;
    if (!dlg || !sHarnessTE || !sHarnessActive) return;
    GetPort(&savePort);
    SetPort((WindowPtr)dlg);
    TEDeactivate(sHarnessTE);
    sHarnessActive = false;
    SetPort(savePort);
}

static pascal Boolean SettingsDlgFilter(DialogPtr dlg, EventRecord *evt, short *itemHit)
{
    if (!dlg || !evt || !itemHit) return false;

    if (evt->what == nullEvent) {
        if (sHarnessActive && sHarnessTE) {
            GrafPtr savePort;
            GetPort(&savePort);
            SetPort((WindowPtr)dlg);
            TEIdle(sHarnessTE);
            SetPort(savePort);
        }
        return false;
    }

    if (evt->what == updateEvt && (DialogPtr)evt->message == dlg) {
        /* Draw our UserItem TE after Dialog Manager updates standard items */
        GrafPtr savePort;
        GetPort(&savePort);
        SetPort((WindowPtr)dlg);
        BeginUpdate((WindowPtr)dlg);
        DrawDialog(dlg);
        DrawHarnessBox(dlg);
        EndUpdate((WindowPtr)dlg);
        SetPort(savePort);
        return true;
    }

    if (evt->what == mouseDown) {
        GrafPtr savePort;
        Point pt = evt->where;
        GetPort(&savePort);
        SetPort((WindowPtr)dlg);
        GlobalToLocal(&pt);
        if (sHarnessTE && PtInRect(pt, &sHarnessBox)) {
            if (!sHarnessActive) {
                ActivateHarnessTE(dlg, false);
            }
            TEClick(pt, (evt->modifiers & shiftKey) != 0, sHarnessTE);
            SetPort(savePort);
            *itemHit = kDlgHarness;
            return true;
        }
        SetPort(savePort);
        if (sHarnessActive) {
            DeactivateHarnessTE(dlg);
        }
        return false;
    }

    if (evt->what == keyDown || evt->what == autoKey) {
        char ch = (char)(evt->message & charCodeMask);
        if (ch == '\r' || ch == 0x03) {
            *itemHit = kDlgOK;
            return true;
        }
        if (ch == 0x1B) {
            *itemHit = kDlgCancel;
            return true;
        }
        if (ch == '\t') {
            DialogPeek dp = (DialogPeek)dlg;
            if (sHarnessActive) {
                DeactivateHarnessTE(dlg);
                SelectDialogItemText(dlg, kDlgMaxTurns, 0, 32767);
                return true;
            }
            if (dp->editField + 1 == kDlgSystem) {
                ActivateHarnessTE(dlg, true);
                return true;
            }
            return false;
        }
        if (sHarnessActive && sHarnessTE) {
            GrafPtr savePort;
            GetPort(&savePort);
            SetPort((WindowPtr)dlg);
            if (evt->modifiers & cmdKey) {
                if (ch == 'a' || ch == 'A') TESetSelect(0, (*sHarnessTE)->teLength, sHarnessTE);
                else if (ch == 'c' || ch == 'C') TECopy(sHarnessTE);
                else if (ch == 'x' || ch == 'X') TECut(sHarnessTE);
                else if (ch == 'v' || ch == 'V') {
                    TEPaste(sHarnessTE);
                    TESelView(sHarnessTE);
                }
            } else {
                if (ch == 0x08 || (ch >= 0x1C && ch <= 0x1F) ||
                    (*sHarnessTE)->teLength < PREFS_HARNESS_MAX - 1) {
                    TEKey(ch, sHarnessTE);
                    TESelView(sHarnessTE);
                } else {
                    SysBeep(4);
                }
            }
            SetPort(savePort);
            return true;
        }
    }

    return false;
}

static void SetDlgModeButtonTitle(DialogPtr dlg, uint8_t mode)
{
    short iType;
    Handle hItem;
    Rect box;
    Str255 pstr;
    GrafPtr savePort;
    RgnHandle saveClip;

    GetDialogItem(dlg, kDlgModeBtn, &iType, &hItem, &box);
    if (!hItem) return;
    CToP(Prefs_ModeDisplayName(mode), pstr);

    /* ModalDialog leaves the port/clip set for the active EditText; draw the
       button in the dialog's own port with a full-window clip so it isn't blanked. */
    GetPort(&savePort);
    SetPort((WindowPtr)dlg);
    saveClip = NewRgn();
    if (saveClip) {
        GetClip(saveClip);
        ClipRect(&((WindowPtr)dlg)->portRect);
    }
    SetControlTitle((ControlHandle)hItem, pstr);
    Draw1Control((ControlHandle)hItem);
    if (saveClip) {
        SetClip(saveClip);
        DisposeRgn(saveClip);
    }
    SetPort(savePort);
}

static void DoSettingsDialog(void)
{
    DialogPtr dlg;
    short itemHit = 0;
    static char tmp[PREFS_HARNESS_MAX];
    ModalFilterUPP filterUPP = NULL;
    GrafPtr savePort;
    short iType;
    Handle hItem;
    uint8_t oldDefaultMode = gClient.prefs.defaultMode;
    uint8_t dlgMode = oldDefaultMode;

    if (gClient.state != SCIM_IDLE) {
        SysBeep(10);
        return;
    }

    dlg = GetNewDialog(rSettingsDialog, NULL, (WindowPtr)-1);
    if (!dlg) return;

    SetDlgText(dlg, kDlgHost, gClient.prefs.host);
    snprintf(tmp, sizeof(tmp), "%u", (unsigned)gClient.prefs.port);
    SetDlgText(dlg, kDlgPort, tmp);
    SetDlgText(dlg, kDlgPath, gClient.prefs.path);
    SetDlgText(dlg, kDlgModel, gClient.prefs.model);
    SetDlgText(dlg, kDlgApiKey, gClient.prefs.apiKey);
    SetDlgText(dlg, kDlgReasoning, gClient.prefs.reasoningEffort);
    snprintf(tmp, sizeof(tmp), "%lu", (unsigned long)gClient.prefs.maxTokens);
    SetDlgText(dlg, kDlgMaxTokens, tmp);
    snprintf(tmp, sizeof(tmp), "%lu", (unsigned long)gClient.prefs.contextWindow);
    SetDlgText(dlg, kDlgCtxWindow, tmp);
    snprintf(tmp, sizeof(tmp), "%u", (unsigned)gClient.prefs.autoCompactPct);
    SetDlgText(dlg, kDlgCompactPct, tmp);
    SetDlgText(dlg, kDlgSystem, gClient.prefs.systemPrompt);
    SetDlgCheck(dlg, kDlgToolsChk, gClient.prefs.toolsEnabled);
    snprintf(tmp, sizeof(tmp), "%u", (unsigned)(gClient.prefs.maxAgentTurns ? gClient.prefs.maxAgentTurns : 6));
    SetDlgText(dlg, kDlgMaxTurns, tmp);
    SetDlgCheck(dlg, kDlgAutoApproveChk, gClient.prefs.autoApproveWrites);
    SetDlgCheck(dlg, kDlgMemoryChk, gClient.prefs.memoryEnabled);
    SetDlgCheck(dlg, kDlgEvidenceChk, gClient.prefs.evidenceTagsEnabled);
    if (dlgMode > SCIM_MODE_REFERENCE) dlgMode = SCIM_MODE_COACH;
    SetDlgModeButtonTitle(dlg, dlgMode);

    /* Create custom Geneva 10pt TEHandle for Harness Prompt (no 255-byte Str255 cap) */
    GetDialogItem(dlg, kDlgHarness, &iType, &hItem, &sHarnessBox);
    sHarnessView = sHarnessBox;
    InsetRect(&sHarnessView, 3, 3);
    GetPort(&savePort);
    SetPort((WindowPtr)dlg);
    TextFont(kFontGeneva);
    TextSize(10);
    sHarnessTE = TENew(&sHarnessView, &sHarnessView);
    if (sHarnessTE) {
        (*sHarnessTE)->crOnly = 0;
        TEAutoView(true, sHarnessTE);
        TESetText((Ptr)gClient.prefs.harnessPrompt,
                  (long)strlen(gClient.prefs.harnessPrompt), sHarnessTE);
        TECalText(sHarnessTE);
    }
    TextFont(kFontSystem);
    TextSize(12);
    SetPort(savePort);
    sHarnessActive = false;

    SelectDialogItemText(dlg, kDlgHost, 0, 32767);
    DrawDialog(dlg);
    DrawHarnessBox(dlg);

    filterUPP = NewModalFilterUPP(SettingsDlgFilter);
    do {
        ModalDialog(filterUPP, &itemHit);
        if (itemHit == kDlgToolsChk) {
            SetDlgCheck(dlg, kDlgToolsChk, !GetDlgCheck(dlg, kDlgToolsChk));
        } else if (itemHit == kDlgAutoApproveChk) {
            SetDlgCheck(dlg, kDlgAutoApproveChk, !GetDlgCheck(dlg, kDlgAutoApproveChk));
        } else if (itemHit == kDlgMemoryChk) {
            SetDlgCheck(dlg, kDlgMemoryChk, !GetDlgCheck(dlg, kDlgMemoryChk));
        } else if (itemHit == kDlgEvidenceChk) {
            SetDlgCheck(dlg, kDlgEvidenceChk, !GetDlgCheck(dlg, kDlgEvidenceChk));
        } else if (itemHit == kDlgModeBtn) {
            dlgMode = (uint8_t)((dlgMode + 1u) % 4u);
            SetDlgModeButtonTitle(dlg, dlgMode);
        }
    } while (itemHit != kDlgOK && itemHit != kDlgCancel);
    if (filterUPP) DisposeModalFilterUPP(filterUPP);

    if (itemHit == kDlgOK) {
        ip_addr testIP;
        long val;

        GetDlgText(dlg, kDlgHost, tmp, (short)sizeof(tmp));
        if (Scimitar_ParseIPv4(tmp, &testIP)) {
            strncpy(gClient.prefs.host, tmp, sizeof(gClient.prefs.host) - 1);
            gClient.prefs.host[sizeof(gClient.prefs.host) - 1] = '\0';
        }

        GetDlgText(dlg, kDlgPort, tmp, (short)sizeof(tmp));
        val = strtol(tmp, NULL, 10);
        if (val > 0 && val <= 65535) gClient.prefs.port = (uint16_t)val;

        GetDlgText(dlg, kDlgPath, tmp, (short)sizeof(tmp));
        if (tmp[0] == '/') {
            strncpy(gClient.prefs.path, tmp, sizeof(gClient.prefs.path) - 1);
            gClient.prefs.path[sizeof(gClient.prefs.path) - 1] = '\0';
        }

        GetDlgText(dlg, kDlgModel, tmp, (short)sizeof(tmp));
        if (tmp[0]) {
            strncpy(gClient.prefs.model, tmp, sizeof(gClient.prefs.model) - 1);
            gClient.prefs.model[sizeof(gClient.prefs.model) - 1] = '\0';
        }

        GetDlgText(dlg, kDlgApiKey, tmp, (short)sizeof(tmp));
        strncpy(gClient.prefs.apiKey, tmp, sizeof(gClient.prefs.apiKey) - 1);
        gClient.prefs.apiKey[sizeof(gClient.prefs.apiKey) - 1] = '\0';

        GetDlgText(dlg, kDlgReasoning, tmp, (short)sizeof(tmp));
        strncpy(gClient.prefs.reasoningEffort, tmp, sizeof(gClient.prefs.reasoningEffort) - 1);
        gClient.prefs.reasoningEffort[sizeof(gClient.prefs.reasoningEffort) - 1] = '\0';

        GetDlgText(dlg, kDlgMaxTokens, tmp, (short)sizeof(tmp));
        if (tmp[0] == '\0') {
            gClient.prefs.maxTokens = 0;
        } else {
            val = strtol(tmp, NULL, 10);
            if (val == 0 || (val >= 16 && val <= 1000000)) {
                gClient.prefs.maxTokens = (uint32_t)val;
            }
        }

        GetDlgText(dlg, kDlgCtxWindow, tmp, (short)sizeof(tmp));
        val = strtol(tmp, NULL, 10);
        if (val >= 256 && val <= 2000000) gClient.prefs.contextWindow = (uint32_t)val;

        GetDlgText(dlg, kDlgCompactPct, tmp, (short)sizeof(tmp));
        val = strtol(tmp, NULL, 10);
        if (val == 0 || (val >= 10 && val <= 95)) gClient.prefs.autoCompactPct = (uint8_t)val;

        GetDlgText(dlg, kDlgSystem, tmp, (short)sizeof(tmp));
        strncpy(gClient.prefs.systemPrompt, tmp, sizeof(gClient.prefs.systemPrompt) - 1);
        gClient.prefs.systemPrompt[sizeof(gClient.prefs.systemPrompt) - 1] = '\0';

        if (sHarnessTE) {
            long hlen = (*sHarnessTE)->teLength;
            Handle hTxt = (*sHarnessTE)->hText;
            if (hlen >= (long)sizeof(gClient.prefs.harnessPrompt)) {
                hlen = (long)sizeof(gClient.prefs.harnessPrompt) - 1;
            }
            if (hTxt && hlen > 0) {
                HLock(hTxt);
                memcpy(gClient.prefs.harnessPrompt, *hTxt, (size_t)hlen);
                HUnlock(hTxt);
            }
            gClient.prefs.harnessPrompt[hlen] = '\0';
        }

        gClient.prefs.toolsEnabled = GetDlgCheck(dlg, kDlgToolsChk);
        gClient.prefs.autoApproveWrites = GetDlgCheck(dlg, kDlgAutoApproveChk);
        gClient.prefs.memoryEnabled = GetDlgCheck(dlg, kDlgMemoryChk);
        gClient.prefs.evidenceTagsEnabled = GetDlgCheck(dlg, kDlgEvidenceChk);
        GetDlgText(dlg, kDlgMaxTurns, tmp, (short)sizeof(tmp));
        val = strtol(tmp, NULL, 10);
        if (val >= 1 && val <= 20) gClient.prefs.maxAgentTurns = (uint8_t)val;

        gClient.prefs.defaultMode = dlgMode;
        if (dlgMode != oldDefaultMode && gClient.historyCount == 0) {
            /* Unused chat: adopt the changed default immediately */
            gClient.activeMode = dlgMode;
            ChatStore_SaveActive(&gChatStore, &gClient, &gChatView);
            ChatStore_SaveToDisk(&gChatStore);
        }

        Prefs_Save(&gClient.prefs);
    }

    if (sHarnessTE) {
        TEDispose(sHarnessTE);
        sHarnessTE = NULL;
    }
    sHarnessActive = false;
    DisposeDialog(dlg);
    if (gWindow) SetPort(gWindow); /* ModalDialog left thePort on the freed dialog */

    /* Refresh the status bar only after the dialog is gone: the dialog overlaps it,
       and drawing earlier would be clipped out of gWindow's visRgn until next update. */
    if (itemHit == kDlgOK) {
        Scimitar_RefreshContextEstimate(&gClient);
        SyncContextMeter();
        FormatReadyStatus(tmp, sizeof(tmp));
        ChatView_SetState(&gChatView, SCIM_UI_READY, 0, tmp);
    }
}

/* ---- Archived Chats Browser Dialog (DLOG 131) ---- */

#define kArchRowH        23
#define kArchVisibleRows 7

static DialogPtr        sArchDlg           = NULL;
static Rect             sArchListBox;
static Rect             sArchPreviewBox;
static ControlHandle    sArchScrollBar     = NULL;
static ControlActionUPP sArchScrollUPP     = NULL;
static short            sArchSel           = 0;
static short            sArchScroll        = 0;
static unsigned long    sLastArchClickTick = 0;
static short            sLastArchClickRow  = -1;

static void ArchSetForeRGB(uint8_t r, uint8_t g, uint8_t b)
{
    RGBColor c;
    c.red   = (uint16_t)((uint16_t)r * 257u);
    c.green = (uint16_t)((uint16_t)g * 257u);
    c.blue  = (uint16_t)((uint16_t)b * 257u);
    RGBForeColor(&c);
}

static void ArchResetColors(void)
{
    RGBColor blk = { 0, 0, 0 };
    RGBColor wht = { 0xFFFFu, 0xFFFFu, 0xFFFFu };
    RGBForeColor(&blk);
    RGBBackColor(&wht);
}

static void SetDlgBtnEnabled(DialogPtr dlg, short itemNo, Boolean enabled)
{
    short iType;
    Handle hItem;
    Rect box;
    GetDialogItem(dlg, itemNo, &iType, &hItem, &box);
    if (hItem) {
        HiliteControl((ControlHandle)hItem, enabled ? 0 : 255);
    }
}

static void DrawDlgDefaultOutline(DialogPtr dlg, short itemNo)
{
    short iType;
    Handle hItem;
    Rect box;
    GrafPtr savePort;

    GetDialogItem(dlg, itemNo, &iType, &hItem, &box);
    GetPort(&savePort);
    SetPort((WindowPtr)dlg);
    InsetRect(&box, -4, -4);
    PenSize(3, 3);
    PenPat(&qd.black);
    FrameRoundRect(&box, 16, 16);
    PenNormal();
    SetPort(savePort);
}

static void DrawArchiveDefaultOutline(DialogPtr dlg)
{
    short count = ChatStore_ArchiveCount(&gChatStore);
    DrawDlgDefaultOutline(dlg, (count > 0) ? kArchUnarchive : kArchClose);
}

static void SyncArchiveDialogControls(DialogPtr dlg)
{
    short count = ChatStore_ArchiveCount(&gChatStore);
    short maxScroll = (count > kArchVisibleRows) ? (short)(count - kArchVisibleRows) : 0;

    if (count <= 0) {
        sArchSel = -1;
        sArchScroll = 0;
    } else {
        if (sArchSel < 0) sArchSel = 0;
        if (sArchSel >= count) sArchSel = (short)(count - 1);
        if (sArchScroll > maxScroll) sArchScroll = maxScroll;
        if (sArchScroll < 0) sArchScroll = 0;
        if (sArchSel < sArchScroll) sArchScroll = sArchSel;
        if (sArchSel >= sArchScroll + kArchVisibleRows) {
            sArchScroll = (short)(sArchSel - kArchVisibleRows + 1);
        }
    }

    if (sArchScrollBar) {
        SetControlMaximum(sArchScrollBar, maxScroll);
        SetControlValue(sArchScrollBar, sArchScroll);
    }

    SetDlgBtnEnabled(dlg, kArchUnarchive, count > 0);
    SetDlgBtnEnabled(dlg, kArchExport,    count > 0);
    SetDlgBtnEnabled(dlg, kArchDelete,    count > 0);
    DrawArchiveDefaultOutline(dlg);
}

static void DrawTruncatedText(const char *str, short x, short y, short maxW)
{
    short len;
    if (!str || !str[0] || maxW <= 8) return;
    len = (short)strlen(str);
    if (TextWidth((Ptr)str, 0, len) <= maxW) {
        MoveTo(x, y);
        DrawText((Ptr)str, 0, len);
    } else {
        char buf[80];
        short n = (len > 75) ? 75 : len;
        while (n > 1 && TextWidth((Ptr)str, 0, n) + 10 > maxW) {
            n--;
        }
        memcpy(buf, str, (size_t)n);
        buf[n] = '.';
        buf[n + 1] = '.';
        MoveTo(x, y);
        DrawText((Ptr)buf, 0, (short)(n + 2));
    }
}

static void DrawArchiveList(DialogPtr dlg)
{
    GrafPtr savePort;
    Rect inner = sArchListBox;
    short count = ChatStore_ArchiveCount(&gChatStore);
    short i;

    if (!dlg) return;
    GetPort(&savePort);
    SetPort((WindowPtr)dlg);

    ArchSetForeRGB(255, 255, 255);
    PaintRect(&inner);
    ArchResetColors();
    FrameRect(&inner);
    InsetRect(&inner, 1, 1);

    TextFont(kFontGeneva);
    TextSize(10);
    TextFace(0);

    if (count <= 0) {
        ArchSetForeRGB(120, 126, 140);
        MoveTo((short)(inner.left + 14), (short)(inner.top + 28));
        DrawString("\pNo archived chats yet.");
        MoveTo((short)(inner.left + 14), (short)(inner.top + 46));
        DrawString("\pUse Archive (Cmd-R) or /archive to move a chat here.");
        ArchResetColors();
        TextFont(kFontSystem);
        TextSize(12);
        SetPort(savePort);
        return;
    }

    for (i = 0; i < kArchVisibleRows; i++) {
        short idx = (short)(sArchScroll + i);
        const ChatArchiveMeta *m;
        Rect rowR;
        Boolean sel;
        char metaStr[40];
        Str255 metaP;
        short metaW;
        short titleMaxW;
        DateTimeRec dt;

        if (idx >= count) break;
        m = ChatStore_GetArchive(&gChatStore, idx);
        if (!m) break;

        sel = (idx == sArchSel);
        SetRect(&rowR, inner.left, (short)(inner.top + 1 + i * kArchRowH),
                inner.right, (short)(inner.top + 1 + (i + 1) * kArchRowH));
        if (rowR.bottom > inner.bottom) rowR.bottom = inner.bottom;

        if (sel) {
            ArchSetForeRGB(44, 112, 206);
            PaintRect(&rowR);
        } else {
            if (i & 1) {
                ArchSetForeRGB(247, 249, 252);
                PaintRect(&rowR);
            }
            ArchSetForeRGB(228, 232, 240);
            MoveTo(rowR.left, (short)(rowR.bottom - 1));
            LineTo(rowR.right, (short)(rowR.bottom - 1));
        }

        if (m->archivedAt > 0) {
            SecondsToDate(m->archivedAt, &dt);
            snprintf(metaStr, sizeof(metaStr), "%02d/%02d %02d:%02d  (%d)",
                     (int)dt.month, (int)dt.day, (int)dt.hour, (int)dt.minute,
                     (int)m->turnCount);
        } else {
            snprintf(metaStr, sizeof(metaStr), "(%d msgs)", (int)m->turnCount);
        }
        CToP(metaStr, metaP);

        TextFont(kFontGeneva);
        TextSize(9);
        TextFace(0);
        metaW = StringWidth(metaP);
        if (sel) {
            ArchSetForeRGB(224, 238, 255);
        } else {
            ArchSetForeRGB(112, 118, 134);
        }
        MoveTo((short)(rowR.right - metaW - 8), (short)(rowR.top + 15));
        DrawString(metaP);

        TextSize(10);
        TextFace(sel ? bold : 0);
        if (sel) {
            ArchSetForeRGB(255, 255, 255);
        } else {
            ArchSetForeRGB(32, 38, 52);
        }
        titleMaxW = (short)((rowR.right - rowR.left) - metaW - 22);
        DrawTruncatedText(m->title, (short)(rowR.left + 8), (short)(rowR.top + 15), titleMaxW);
    }

    ArchResetColors();
    TextFont(kFontSystem);
    TextSize(12);
    TextFace(0);
    SetPort(savePort);
}

static void DrawArchivePreview(DialogPtr dlg)
{
    GrafPtr savePort;
    Rect box = sArchPreviewBox;
    const ChatArchiveMeta *m = ChatStore_GetArchive(&gChatStore, sArchSel);

    if (!dlg) return;
    GetPort(&savePort);
    SetPort((WindowPtr)dlg);

    ArchSetForeRGB(246, 248, 252);
    PaintRect(&box);
    ArchSetForeRGB(172, 178, 192);
    FrameRect(&box);

    TextFont(kFontGeneva);
    TextSize(9);
    TextFace(bold);
    ArchSetForeRGB(56, 66, 86);
    MoveTo((short)(box.left + 8), (short)(box.top + 14));
    if (m) {
        char hdr[96];
        snprintf(hdr, sizeof(hdr), "Preview -- %s (%d msgs, %d bubbles):",
                 m->title, (int)m->turnCount, (int)m->bubbleCount);
        DrawTruncatedText(hdr, (short)(box.left + 8), (short)(box.top + 14),
                          (short)(box.right - box.left - 16));
        TextFace(0);
        ArchSetForeRGB(64, 70, 84);
        if (m->preview[0]) {
            short maxW = (short)(box.right - box.left - 16);
            short len = (short)strlen(m->preview);
            short pos = 0;
            short line = 0;
            while (pos < len && line < 2) {
                short lineStart = pos;
                short lastSpace = -1;
                short curLen = 0;
                while (pos < len) {
                    short cw = TextWidth((Ptr)m->preview, lineStart, (short)(curLen + 1));
                    if (cw > maxW && curLen > 0) {
                        if (line == 0 && lastSpace > lineStart) {
                            curLen = (short)(lastSpace - lineStart);
                            pos = (short)(lastSpace + 1);
                        }
                        break;
                    }
                    if (m->preview[pos] == ' ') lastSpace = pos;
                    curLen++;
                    pos++;
                }
                if (line == 1 && pos < len && curLen > 2) {
                    char tmp[96];
                    short n = (curLen > 90) ? 90 : curLen;
                    while (n > 1 && TextWidth((Ptr)m->preview, lineStart, n) + 10 > maxW) n--;
                    memcpy(tmp, m->preview + lineStart, (size_t)n);
                    tmp[n] = '.'; tmp[n + 1] = '.';
                    MoveTo((short)(box.left + 8), (short)(box.top + 28 + line * 13));
                    DrawText((Ptr)tmp, 0, (short)(n + 2));
                } else {
                    MoveTo((short)(box.left + 8), (short)(box.top + 28 + line * 13));
                    DrawText((Ptr)m->preview, lineStart, curLen);
                }
                while (pos < len && m->preview[pos] == ' ') pos++;
                line++;
            }
        } else {
            MoveTo((short)(box.left + 8), (short)(box.top + 30));
            DrawString("\pDouble-click or click Unarchive to restore this chat.");
        }
    } else {
        DrawString("\pArchived chats are stored in Preferences:ScimitarHarness Archive.");
    }

    ArchResetColors();
    TextFont(kFontSystem);
    TextSize(12);
    TextFace(0);
    SetPort(savePort);
}

static pascal void ArchiveScrollActionProc(ControlHandle ctl, short part)
{
    short maxVal = GetControlMaximum(ctl);
    short next = sArchScroll;

    switch (part) {
    case inUpButton:   next--; break;
    case inDownButton: next++; break;
    case inPageUp:     next = (short)(next - (kArchVisibleRows - 1)); break;
    case inPageDown:   next = (short)(next + (kArchVisibleRows - 1)); break;
    default: return;
    }
    if (next < 0) next = 0;
    if (next > maxVal) next = maxVal;
    if (next != sArchScroll) {
        sArchScroll = next;
        SetControlValue(ctl, sArchScroll);
        DrawArchiveList(sArchDlg);
    }
}

static pascal Boolean ArchiveDlgFilter(DialogPtr dlg, EventRecord *evt, short *itemHit)
{
    if (!dlg || !evt || !itemHit) return false;

    if (evt->what == updateEvt && (DialogPtr)evt->message == dlg) {
        GrafPtr savePort;
        GetPort(&savePort);
        SetPort((WindowPtr)dlg);
        BeginUpdate((WindowPtr)dlg);
        DrawDialog(dlg);
        DrawArchiveList(dlg);
        DrawArchivePreview(dlg);
        DrawArchiveDefaultOutline(dlg);
        EndUpdate((WindowPtr)dlg);
        SetPort(savePort);
        return true;
    }

    if (evt->what == mouseDown) {
        GrafPtr savePort;
        Point pt = evt->where;
        ControlHandle ctl = NULL;
        short part;

        GetPort(&savePort);
        SetPort((WindowPtr)dlg);
        GlobalToLocal(&pt);

        part = FindControl(pt, (WindowPtr)dlg, &ctl);
        if (part != 0 && ctl != NULL && ctl == sArchScrollBar) {
            if (part == inThumb) {
                if (TrackControl(ctl, pt, NULL) != 0) {
                    sArchScroll = GetControlValue(ctl);
                    DrawArchiveList(dlg);
                }
            } else {
                TrackControl(ctl, pt, sArchScrollUPP);
            }
            SetPort(savePort);
            *itemHit = kArchList;
            return true;
        }

        if (PtInRect(pt, &sArchListBox)) {
            short count = ChatStore_ArchiveCount(&gChatStore);
            short relY = (short)(pt.v - (sArchListBox.top + 2));
            short row = (relY >= 0) ? (short)(sArchScroll + relY / kArchRowH) : -1;
            if (row >= 0 && row < count) {
                Boolean isDouble = (row == sLastArchClickRow &&
                                    (evt->when - sLastArchClickTick) <= 30UL);
                sArchSel = row;
                sLastArchClickRow = row;
                sLastArchClickTick = evt->when;
                DrawArchiveList(dlg);
                DrawArchivePreview(dlg);
                SetPort(savePort);
                *itemHit = isDouble ? kArchUnarchive : kArchList;
                return true;
            }
        }
        SetPort(savePort);
        return false;
    }

    if (evt->what == keyDown || evt->what == autoKey) {
        char ch = (char)(evt->message & charCodeMask);
        short count = ChatStore_ArchiveCount(&gChatStore);
        if (ch == '\r' || ch == 0x03) {
            *itemHit = (count > 0) ? kArchUnarchive : kArchClose;
            return true;
        }
        if (ch == 0x1B || ((evt->modifiers & cmdKey) && ch == '.')) {
            *itemHit = kArchClose;
            return true;
        }
        if (ch == 0x1E && count > 0 && sArchSel > 0) { /* Up arrow */
            sArchSel--;
            SyncArchiveDialogControls(dlg);
            DrawArchiveList(dlg);
            DrawArchivePreview(dlg);
            *itemHit = kArchList;
            return true;
        }
        if (ch == 0x1F && count > 0 && sArchSel < count - 1) { /* Down arrow */
            sArchSel++;
            SyncArchiveDialogControls(dlg);
            DrawArchiveList(dlg);
            DrawArchivePreview(dlg);
            *itemHit = kArchList;
            return true;
        }
    }

    return false;
}

static void DoArchiveDialog(void)
{
    DialogPtr dlg;
    ModalFilterUPP filterUPP = NULL;
    short itemHit = 0;
    short iType;
    Handle hItem;
    Rect sbRect;
    char hdrBuf[96];
    Boolean wantUnarchive = false;
    short unarchiveIdx = -1;

    if (!EnsureIdleForChatSwitch()) return;

    ChatStore_ScanArchive(&gChatStore);
    ChatStore_SyncSidebar(&gChatStore, &gChatView);

    dlg = GetNewDialog(rArchiveDialog, NULL, (WindowPtr)-1);
    if (!dlg) return;

    sArchDlg = dlg;
    GetDialogItem(dlg, kArchList, &iType, &hItem, &sArchListBox);
    GetDialogItem(dlg, kArchPreview, &iType, &hItem, &sArchPreviewBox);

    sArchSel = (ChatStore_ArchiveCount(&gChatStore) > 0) ? 0 : -1;
    sArchScroll = 0;
    sLastArchClickTick = 0;
    sLastArchClickRow = -1;

    SetRect(&sbRect, sArchListBox.right, sArchListBox.top,
            (short)(sArchListBox.right + 16), sArchListBox.bottom);
    sArchScrollBar = NewControl((WindowPtr)dlg, &sbRect, "\p", true, 0, 0, 0, kScrollBarProc, 0);
    sArchScrollUPP = NewControlActionUPP(ArchiveScrollActionProc);

    snprintf(hdrBuf, sizeof(hdrBuf), "Archived Chats (%d) -- double-click or click Unarchive:",
             (int)ChatStore_ArchiveCount(&gChatStore));
    SetDlgText(dlg, kArchHeader, hdrBuf);

    DrawDialog(dlg);
    SyncArchiveDialogControls(dlg);
    DrawArchiveList(dlg);
    DrawArchivePreview(dlg);

    filterUPP = NewModalFilterUPP(ArchiveDlgFilter);
    do {
        ModalDialog(filterUPP, &itemHit);
        if (itemHit == kArchDelete) {
            if (sArchSel >= 0 && sArchSel < ChatStore_ArchiveCount(&gChatStore)) {
                Boolean wasLast = (ChatStore_ArchiveCount(&gChatStore) == 1);
                ChatStore_DeleteArchivedAt(&gChatStore, sArchSel, &gChatView);
                snprintf(hdrBuf, sizeof(hdrBuf),
                         "Archived Chats (%d) -- deleted archived chat.",
                         (int)ChatStore_ArchiveCount(&gChatStore));
                SetDlgText(dlg, kArchHeader, hdrBuf);
                SyncArchiveDialogControls(dlg);
                if (wasLast) {
                    GrafPtr savePort;
                    GetPort(&savePort);
                    SetPort((WindowPtr)dlg);
                    InvalRect(&dlg->portRect);
                    SetPort(savePort);
                } else {
                    DrawArchiveList(dlg);
                    DrawArchivePreview(dlg);
                }
            }
        } else if (itemHit == kArchExport) {
            if (sArchSel >= 0 && sArchSel < ChatStore_ArchiveCount(&gChatStore)) {
                char savedName[48];
                savedName[0] = '\0';
                if (ChatStore_ExportArchivedAt(&gChatStore, sArchSel,
                                               savedName, (short)sizeof(savedName))) {
                    snprintf(hdrBuf, sizeof(hdrBuf), "Exported to Desktop: %s", savedName);
                } else {
                    snprintf(hdrBuf, sizeof(hdrBuf), "Could not export archived chat.");
                }
                SetDlgText(dlg, kArchHeader, hdrBuf);
            }
        } else if (itemHit == kArchUnarchive) {
            if (sArchSel >= 0 && sArchSel < ChatStore_ArchiveCount(&gChatStore)) {
                wantUnarchive = true;
                unarchiveIdx = sArchSel;
                break;
            }
        }
    } while (itemHit != kArchClose);

    if (filterUPP) DisposeModalFilterUPP(filterUPP);
    if (sArchScrollUPP) {
        DisposeControlActionUPP(sArchScrollUPP);
        sArchScrollUPP = NULL;
    }
    sArchScrollBar = NULL;
    sArchDlg = NULL;
    DisposeDialog(dlg);

    if (wantUnarchive && unarchiveIdx >= 0) {
        UnarchiveChat(unarchiveIdx);
    }
}

static void DrawWindow(WindowPtr w)
{
    Rect r;

    SetPort(w);
    EraseRect(&w->portRect);

    ChatView_DrawSidebar(&gChatView);
    ChatView_Draw(&gChatView);

    r = kInputFrame;
    FrameRect(&r);
    if (gInputTE) {
        r = kInputView;
        TEUpdate(&r, gInputTE);
    }

    DrawControls(w);
    DrawDefaultButtonOutline(gClient.state == SCIM_IDLE || gClient.activeOp == SCIM_OP_TITLE);
    ChatView_DrawStatus(&gChatView);
}

static void DoMenuCommand(long menuResult)
{
    short menuID = HiWord(menuResult);
    short item   = LoWord(menuResult);

    switch (menuID) {
    case mApple:
        if (item == iAbout) {
            Alert(rAboutAlert, NULL);
        }
        break;

    case mFile:
        switch (item) {
        case iNewChat:       NewChat();          break;
        case iArchiveChat:   ArchiveChat();      break;
        case iArchivedChats: DoArchiveDialog();  break;
        case iClear:         ClearChat();        break;
        case iDeleteChat:    DeleteChat();       break;
        case iCompact:       CompactChatNow();   break;
        case iExport:        ExportChatNow();    break;
        case iSettings:      DoSettingsDialog(); break;
        case iQuit:          gDone = true;       break;
        }
        break;

    case mEdit:
        switch (item) {
        case iCut:
            TECut(gInputTE);
            break;
        case iCopy:
            if ((*gInputTE)->selStart != (*gInputTE)->selEnd) {
                TECopy(gInputTE);
            } else {
                ChatView_CopyLastReply(&gChatView);
            }
            break;
        case iPaste:
            TEPaste(gInputTE);
            break;
        case iSelectAll:
            TESetSelect(0, (*gInputTE)->teLength, gInputTE);
            break;
        }
        break;
    }

    HiliteMenu(0);
}

static void HandleContentClick(WindowPtr w, EventRecord *event)
{
    Point localPt;
    ControlHandle ctl;
    short part;
    Boolean extend = (event->modifiers & shiftKey) != 0;

    SetPort(w);
    localPt = event->where;
    GlobalToLocal(&localPt);

    part = FindControl(localPt, w, &ctl);
    if (part != 0 && ctl != NULL) {
        if (ctl == gSendBtn) {
            if (TrackControl(ctl, localPt, NULL) != 0) {
                SendPrompt();
            }
        } else if (ctl == gScrollBar) {
            if (part == inThumb) {
                if (TrackControl(ctl, localPt, NULL) != 0) {
                    ChatView_HandleScrollThumb(&gChatView);
                }
            } else {
                ControlActionUPP upp = NewControlActionUPP(ScrollActionProc);
                TrackControl(ctl, localPt, upp);
            }
        }
        return;
    }

    if (PtInRect(localPt, &kSidebarRect)) {
        short idx = -1;
        ChatSidebarHit hit = ChatView_SidebarHitTest(&gChatView, localPt, &idx);
        if (hit == CHAT_SIDEBAR_HIT_NEW) {
            NewChat();
        } else if (hit == CHAT_SIDEBAR_HIT_ARCHIVE) {
            ArchiveChat();
        } else if (hit == CHAT_SIDEBAR_HIT_BROWSE_ARCHIVE) {
            DoArchiveDialog();
        } else if (hit == CHAT_SIDEBAR_HIT_CHAT && idx >= 0) {
            SwitchChat(idx);
        }
        return;
    }

    if (PtInRect(localPt, &kInputFrame)) {
        TEClick(localPt, extend, gInputTE);
    }
}

static void HandleKey(EventRecord *event)
{
    char ch = (char)(event->message & charCodeMask);
    GrafPtr savePort;

    if (event->modifiers & cmdKey) {
        if (ch == '.') {
            if (gClient.state != SCIM_IDLE) {
                Scimitar_Abort(&gClient);
            }
            return;
        }
        DoMenuCommand(MenuKey(ch));
        return;
    }

    if (ch == '\r' || ch == 0x03) {
        if (gClient.state == SCIM_IDLE || gClient.activeOp == SCIM_OP_TITLE) {
            SendPrompt();
        }
        return;
    }

    GetPort(&savePort);
    SetPort(gWindow);
    TEKey(ch, gInputTE);
    TESelView(gInputTE);
    SetPort(savePort);
}

static void DoEvent(EventRecord *event)
{
    WindowPtr w;
    short part;

    switch (event->what) {
    case mouseDown:
        part = FindWindow(event->where, &w);
        switch (part) {
        case inMenuBar:
            DoMenuCommand(MenuSelect(event->where));
            break;
        case inSysWindow:
            SystemClick(event, w);
            break;
        case inContent:
            if (w != FrontWindow()) {
                SelectWindow(w);
            } else {
                HandleContentClick(w, event);
            }
            break;
        case inGoAway:
            if (TrackGoAway(w, event->where)) {
                gDone = true;
            }
            break;
        case inDrag:
            DragWindow(w, event->where, &qd.screenBits.bounds);
            break;
        }
        break;

    case keyDown:
    case autoKey:
        HandleKey(event);
        break;

    case updateEvt:
        w = (WindowPtr)event->message;
        BeginUpdate(w);
        DrawWindow(w);
        EndUpdate(w);
        break;

    case activateEvt:
        w = (WindowPtr)event->message;
        if (w == gWindow && gInputTE) {
            if (event->modifiers & activeFlag) {
                TEActivate(gInputTE);
            } else {
                TEDeactivate(gInputTE);
            }
        }
        break;
    }
}

/* Ensure Finder bundle flag & Desktop Database icon entries are registered
 * so the custom icon displays on Desktop even when decoded by IE 3.01. */
static void EnsureDesktopIconRegistered(void)
{
    static const struct {
        ResType resType;
        SignedByte iconType;
        long byteSize;
    } kIcons[6] = {
        { 'ICN#', 1, 256  },
        { 'icl4', 2, 512  },
        { 'icl8', 3, 1024 },
        { 'ics#', 4, 64   },
        { 'ics4', 5, 128  },
        { 'ics8', 6, 256  }
    };
    ProcessSerialNumber psn;
    ProcessInfoRec pinfo;
    FSSpec appSpec;
    FInfo finfo;
    DTPBRec dt;
    short i;

    if (GetCurrentProcess(&psn) != noErr) return;
    memset(&pinfo, 0, sizeof(pinfo));
    memset(&appSpec, 0, sizeof(appSpec));
    pinfo.processInfoLength = sizeof(pinfo);
    pinfo.processAppSpec = &appSpec;
    if (GetProcessInformation(&psn, &pinfo) != noErr) return;

    if (FSpGetFInfo(&appSpec, &finfo) == noErr) {
        if ((finfo.fdFlags & kHasBundle) == 0 || finfo.fdCreator != 'SCIM') {
            finfo.fdCreator = 'SCIM';
            finfo.fdFlags = (short)((finfo.fdFlags | kHasBundle) & ~kHasBeenInited);
            (void)FSpSetFInfo(&appSpec, &finfo);
        }
    }

    memset(&dt, 0, sizeof(dt));
    dt.ioVRefNum = appSpec.vRefNum;
    if (PBDTGetPath(&dt) != noErr) return;

    for (i = 0; i < 6; i++) {
        Handle h = Get1Resource(kIcons[i].resType, 128);
        if (h != NULL && GetHandleSize(h) >= kIcons[i].byteSize) {
            HLock(h);
            dt.ioDTBuffer = *h;
            dt.ioDTReqCount = kIcons[i].byteSize;
            dt.ioFileCreator = 'SCIM';
            dt.ioFileType = 'APPL';
            dt.ioIconType = kIcons[i].iconType;
            dt.ioTagInfo = 0;
            (void)PBDTAddIconSync(&dt);
            HUnlock(h);
        }
    }

    dt.ioFileCreator = 'SCIM';
    dt.ioDirID = appSpec.parID;
    dt.ioNamePtr = appSpec.name;
    dt.ioTagInfo = 0;
    (void)PBDTAddAPPLSync(&dt);
    (void)PBDTFlushSync(&dt);

    /* Bump parent folder modDate so Finder repaints the Desktop icon immediately */
    {
        CInfoPBRec cipb;
        memset(&cipb, 0, sizeof(cipb));
        cipb.dirInfo.ioVRefNum = appSpec.vRefNum;
        cipb.dirInfo.ioDrDirID = appSpec.parID;
        cipb.dirInfo.ioFDirIndex = -1;
        if (PBGetCatInfoSync(&cipb) == noErr) {
            cipb.dirInfo.ioDrMdDat += 1;
            cipb.dirInfo.ioDrDirID = appSpec.parID;
            (void)PBSetCatInfoSync(&cipb);
        }
    }
}

int main(void)
{
    EventRecord event;
    Handle menuBar;
    Rect rView, rDest;
    ScimitarPrefs prefs;
    Boolean loadedPrefs;
    char statusBuf[160];

    MaxApplZone();
    MoreMasters();
    MoreMasters();

    InitGraf(&qd.thePort);
    InitFonts();
    InitWindows();
    InitMenus();
    TEInit();
    InitDialogs(NULL);
    InitCursor();

    menuBar = GetNewMBar(rMenuBar);
    if (menuBar != NULL) {
        SetMenuBar(menuBar);
        DrawMenuBar();
    }

    FlushEvents(everyEvent, 0);
    EnsureDesktopIconRegistered();

    /* Color QuickDraw window for chat bubbles and animated indicators */
    gWindow = GetNewCWindow(rWindow, NULL, (WindowPtr)-1);
    if (!gWindow) return 1;
    SetPort(gWindow);

    /* Input TextEdit (Geneva 10pt) */
    TextFont(kFontGeneva);
    TextSize(10);
    rView = kInputView;
    rDest = kInputView;
    gInputTE = TENew(&rDest, &rView);
    if (gInputTE) {
        (*gInputTE)->crOnly = 0;
        TEAutoView(true, gInputTE);
        TEActivate(gInputTE);
    }

    /* Scrollbar and Send/Stop button */
    TextFont(kFontSystem);
    TextSize(12);
    gScrollBar = NewControl(gWindow, &kScrollRect, "\p", true, 0, 0, 0, kScrollBarProc, 0);
    gSendBtn   = NewControl(gWindow, &kButtonRect, "\pSend", true, 0, 0, 1, kPushButProc, 0);

    ChatView_Init(&gChatView, gWindow, &kLogFrame, &kSidebarRect, &kStatusRect, gScrollBar);

    loadedPrefs = Prefs_Load(&prefs);
    Memory_Load();
    Skills_Scan();
    Scimitar_Init(&gClient, &prefs, OnStateChange, OnToken, OnDone,
                  OnCompacted, OnTitle, OnToolCall, NULL);

    ChatView_AddBubble(&gChatView, CHAT_ROLE_SYSTEM,
                       loadedPrefs ? kWelcomeReady : kWelcomeFirst);
    ChatStore_Init(&gChatStore, &gClient, &gChatView);
    ChatStore_LoadFromDisk(&gChatStore, &gClient, &gChatView);
    ChatStore_ScanArchive(&gChatStore);
    ChatStore_SyncSidebar(&gChatStore, &gChatView);
    UpdateWindowTitle();

    SyncContextMeter();
    FormatReadyStatus(statusBuf, sizeof(statusBuf));
    ChatView_SetState(&gChatView, SCIM_UI_READY, 0, statusBuf);
    DrawWindow(gWindow);

    while (!gDone) {
        unsigned long sleepTicks = (gClient.state != SCIM_IDLE) ? 2 : 6;
        if (WaitNextEvent(everyEvent, &event, sleepTicks, NULL)) {
            DoEvent(&event);
        }
        Scimitar_Poll(&gClient);
        ChatView_TickAnim(&gChatView);
        if (gInputTE) {
            GrafPtr savePort;
            GetPort(&savePort);
            SetPort(gWindow);
            TEIdle(gInputTE);
            SetPort(savePort);
        }
    }

    ChatStore_SaveActive(&gChatStore, &gClient, &gChatView);
    ChatStore_SaveToDisk(&gChatStore);
    Scimitar_Shutdown(&gClient);
    ChatStore_Dispose(&gChatStore);
    ChatView_Dispose(&gChatView);
    if (gInputTE) TEDispose(gInputTE);
    if (gWindow) DisposeWindow(gWindow);
    return 0;
}
