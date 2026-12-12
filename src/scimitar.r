#include "Types.r"

resource 'MENU' (128) {
    128, textMenuProc, allEnabled, enabled, "\0x14",
    {
        "About ScimitarHarness...", noIcon, noKey, noMark, plain
    }
};

resource 'MENU' (129) {
    129, textMenuProc, allEnabled, enabled, "File",
    {
        "New Chat",          noIcon, "N", noMark, plain;
        "Archive Chat",      noIcon, "R", noMark, plain;
        "Archived Chats...", noIcon, "L", noMark, plain;
        "Clear Chat",        noIcon, "K", noMark, plain;
        "Delete Chat",       noIcon, "D", noMark, plain;
        "-",                 noIcon, noKey, noMark, plain;
        "Compact Context",   noIcon, "M", noMark, plain;
        "Export Chat...",    noIcon, "E", noMark, plain;
        "-",                 noIcon, noKey, noMark, plain;
        "Settings...",       noIcon, ",", noMark, plain;
        "-",                 noIcon, noKey, noMark, plain;
        "Quit",              noIcon, "Q", noMark, plain
    }
};

resource 'MENU' (130) {
    130, textMenuProc, allEnabled, enabled, "Edit",
    {
        "Cut",        noIcon, "X", noMark, plain;
        "Copy",       noIcon, "C", noMark, plain;
        "Paste",      noIcon, "V", noMark, plain;
        "-",          noIcon, noKey, noMark, plain;
        "Select All", noIcon, "A", noMark, plain
    }
};

resource 'MBAR' (128) {
    { 128, 129, 130 }
};

/* Main chat window: fits cleanly inside 640x360 below menu bar */
resource 'WIND' (128) {
    { 42, 16, 356, 624 },
    noGrowDocProc, visible, goAway, 0, "ScimitarHarness",
    noAutoCenter
};

/* About alert (480x146, fits cleanly inside 640x360) */
resource 'ALRT' (128) {
    { 66, 80, 212, 560 },
    128,
    { OK, visible, silent; OK, visible, silent; OK, visible, silent; OK, visible, silent },
    noAutoCenter
};

/* Empty alert color table -> full Color QuickDraw CGrafPort for cicn 128 */
data 'actb' (128) {
    $"0000 0000 0000 FFFF"
};

resource 'DITL' (128) {
    {
        { 112, 386, 132, 464 },
        Button { enabled, "OK" };

        { 12, 62, 102, 464 },
        StaticText { disabled,
            "ScimitarHarness 1.1\r"
            "Classic 68k MacTCP OpenAI-compatible AI harness.\r"
            "Return: send | Cmd-.: stop | Cmd-M: compact | Cmd-,: Settings\r"
            "Prefs: System Folder:Preferences:ScimitarHarness Prefs"
        };

        { 16, 16, 48, 48 },
        Icon { disabled, 128 }
    }
};

/* Unified Settings dialog: all configurable options in one place (560x324) */
resource 'DLOG' (129) {
    { 26, 40, 350, 600 },
    dBoxProc, visible, noGoAway, 0, 129, "Settings",
    noAutoCenter
};

resource 'DITL' (129) {
    {
        /* 1: Save */
        { 290, 468, 310, 546 },
        Button { enabled, "Save" };

        /* 2: Cancel */
        { 290, 378, 310, 456 },
        Button { enabled, "Cancel" };

        /* 3-4: Host IP */
        { 14, 12, 30, 72 },
        StaticText { disabled, "Host IP:" };
        { 12, 76, 30, 210 },
        EditText { enabled, "192.168.1.100" };

        /* 5-6: Port */
        { 14, 220, 30, 256 },
        StaticText { disabled, "Port:" };
        { 12, 260, 30, 314 },
        EditText { enabled, "18006" };

        /* 7-8: Endpoint Path */
        { 14, 322, 30, 360 },
        StaticText { disabled, "Path:" };
        { 12, 364, 30, 546 },
        EditText { enabled, "/v1/chat/completions" };

        /* 9-10: Model */
        { 42, 12, 58, 72 },
        StaticText { disabled, "Model:" };
        { 40, 76, 58, 298 },
        EditText { enabled, "local-model" };

        /* 11-12: Optional API Key */
        { 42, 306, 58, 368 },
        StaticText { disabled, "API Key:" };
        { 40, 372, 58, 546 },
        EditText { enabled, "" };

        /* 13-14: Optional Reasoning Effort */
        { 70, 12, 86, 86 },
        StaticText { disabled, "Reasoning:" };
        { 68, 90, 86, 144 },
        EditText { enabled, "" };

        /* 15-16: Max Tokens (0 = omit / server default) */
        { 70, 152, 86, 212 },
        StaticText { disabled, "Max tok:" };
        { 68, 216, 86, 278 },
        EditText { enabled, "512" };

        /* 17-18: Context Window */
        { 70, 286, 86, 344 },
        StaticText { disabled, "Ctx win:" };
        { 68, 348, 86, 418 },
        EditText { enabled, "32768" };

        /* 19-20: Auto-compact threshold % */
        { 70, 426, 86, 506 },
        StaticText { disabled, "Compact %:" };
        { 68, 510, 86, 546 },
        EditText { enabled, "75" };

        /* 21-22: System Prompt */
        { 138, 12, 154, 546 },
        StaticText { disabled, "System Prompt (leave blank to omit):" };
        { 156, 12, 196, 546 },
        EditText { enabled, "" };

        /* 23-24: Harness Prompt (custom TEHandle UserItem -> supports up to 1024 chars) */
        { 202, 12, 218, 546 },
        StaticText { disabled, "Harness Prompt (1st msg & after compaction):" };
        { 220, 12, 282, 546 },
        UserItem { enabled };

        /* 25: Hint */
        { 292, 12, 308, 368 },
        StaticText { disabled, "Max tok: 0=auto | Compact %: 0=off, 10-95=auto." };

        /* 26-30: Tool calling & memory settings row */
        { 94, 12, 110, 124 },
        CheckBox { enabled, "Mac Tools" };

        { 94, 130, 110, 178 },
        StaticText { disabled, "Turns:" };
        { 92, 182, 110, 214 },
        EditText { enabled, "6" };

        { 94, 224, 110, 392 },
        CheckBox { enabled, "Auto-approve writes" };

        { 94, 402, 110, 546 },
        CheckBox { enabled, "Long-term memory" };

        /* 31-32: Default coaching mode (click-to-cycle; item 33 sits at x = 182..326) */
        { 116, 12, 132, 56 },
        StaticText { disabled, "Mode:" };
        { 113, 60, 133, 166 },
        Button { enabled, "Coach" };

        /* 33: Evidence tags toggle (x = 336..546 free for future options) */
        { 115, 182, 131, 326 },
        CheckBox { enabled, "Evidence tags" }
    }
};

/* Tool Approval modal dialog for mutating tools (424x184) */
resource 'DLOG' (130) {
    { 76, 108, 260, 532 },
    dBoxProc, visible, noGoAway, 0, 130, "Tool Approval",
    noAutoCenter
};

resource 'DITL' (130) {
    {
        /* 1: Allow Once (default) */
        { 150, 314, 170, 412 },
        Button { enabled, "Allow Once" };

        /* 2: Deny */
        { 150, 12, 170, 92 },
        Button { enabled, "Deny" };

        /* 3: Allow Session */
        { 150, 188, 170, 302 },
        Button { enabled, "Allow Session" };

        /* 4: Header */
        { 12, 14, 30, 410 },
        StaticText { disabled, "Allow ScimitarHarness to run this Mac tool?" };

        /* 5: Tool summary */
        { 36, 14, 58, 410 },
        StaticText { disabled, "" };

        /* 6: Arguments / preview */
        { 64, 14, 138, 410 },
        StaticText { disabled, "" }
    }
};

/* Archived Chats browser dialog (500x296, fits cleanly inside 640x360) */
resource 'DLOG' (131) {
    { 42, 70, 338, 570 },
    dBoxProc, visible, noGoAway, 0, 131, "Archived Chats",
    noAutoCenter
};

/* Empty dialog color table (ctSeed=0, ctFlags=0, ctSize=-1) -> full Color QuickDraw CGrafPort */
data 'dctb' (131) {
    $"0000 0000 0000 FFFF"
};

resource 'DITL' (131) {
    {
        /* 1: Unarchive (default) */
        { 264, 404, 284, 488 },
        Button { enabled, "Unarchive" };

        /* 2: Close */
        { 264, 12, 284, 88 },
        Button { enabled, "Close" };

        /* 3: Export... */
        { 264, 294, 284, 392 },
        Button { enabled, "Export..." };

        /* 4: Delete */
        { 264, 100, 284, 184 },
        Button { enabled, "Delete" };

        /* 5: Header / status text */
        { 10, 12, 26, 488 },
        StaticText { disabled, "Archived Chats:" };

        /* 6: Custom listbox UserItem (460x166, 7 rows x 23px + scrollbar at 472..488) */
        { 30, 12, 196, 472 },
        UserItem { enabled };

        /* 7: Selected chat preview box */
        { 204, 12, 254, 488 },
        UserItem { disabled }
    }
};

resource 'SIZE' (-1) {
    dontSaveScreen,
    ignoreSuspendResumeEvents,
    reserved,
    cannotBackground,
    needsActivateOnFGSwitch,
    backgroundAndForeground,
    dontGetFrontClicks,
    ignoreChildDiedEvents,
    is32BitCompatible,
    notHighLevelEventAware,
    onlyLocalHLEvents,
    notStationeryAware,
    dontUseTextEditServices,
    reserved,
    reserved,
    reserved,
    2048 * 1024,
    1536 * 1024
};
