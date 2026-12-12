#include "tools.h"
#include "memory.h"
#include "skills.h"

#include <Files.h>
#include <Memory.h>
#include <OSUtils.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef fsRdPerm
#define fsRdPerm 1
#endif
#ifndef fsWrPerm
#define fsWrPerm 2
#endif
#ifndef fsFromLEOF
#define fsFromLEOF 2
#endif
#ifndef fsRtDirID
#define fsRtDirID 2
#endif
#ifndef smSystemScript
#define smSystemScript (-1)
#endif

static Boolean sApproveWriteFile = false;
static Boolean sApproveWriteClip = false;

static const char kToolsSchemaJSON[] =
    "["
    "{\"type\":\"function\",\"function\":{"
      "\"name\":\"get_mac_info\","
      "\"description\":\"Get current Macintosh local date/time, Mac OS version, free RAM, and mounted disk volumes.\","
      "\"parameters\":{\"type\":\"object\",\"properties\":{},\"required\":[]}"
    "}},"
    "{\"type\":\"function\",\"function\":{"
      "\"name\":\"list_files\","
      "\"description\":\"List mounted volumes (empty path) or files/folders at a classic Mac HFS path (colon-separated, e.g. 'MicroMac:', 'MicroMac:Desktop Folder', or 'Share:').\","
      "\"parameters\":{\"type\":\"object\",\"properties\":{"
        "\"path\":{\"type\":\"string\",\"description\":\"Classic Mac HFS folder path, or empty string for mounted volumes.\"}"
      "},\"required\":[]}"
    "}},"
    "{\"type\":\"function\",\"function\":{"
      "\"name\":\"read_file\","
      "\"description\":\"Read plain text from a file at a classic Mac HFS path (e.g. 'Share:notes.txt' or 'MicroMac:Desktop Folder:readme.txt').\","
      "\"parameters\":{\"type\":\"object\",\"properties\":{"
        "\"path\":{\"type\":\"string\",\"description\":\"Classic Mac HFS file path.\"}"
      "},\"required\":[\"path\"]}"
    "}},"
    "{\"type\":\"function\",\"function\":{"
      "\"name\":\"write_file\","
      "\"description\":\"Create or write a plain-text SimpleText file on the Macintosh disk (e.g. 'MicroMac:Desktop Folder:note.txt' or 'Share:out.txt').\","
      "\"parameters\":{\"type\":\"object\",\"properties\":{"
        "\"path\":{\"type\":\"string\",\"description\":\"Classic Mac HFS destination file path.\"},"
        "\"content\":{\"type\":\"string\",\"description\":\"Plain text content to write.\"},"
        "\"append\":{\"type\":\"boolean\",\"description\":\"If true, append instead of overwriting.\"}"
      "},\"required\":[\"path\",\"content\"]}"
    "}},"
    "{\"type\":\"function\",\"function\":{"
      "\"name\":\"read_clipboard\","
      "\"description\":\"Read plain text currently on the Macintosh Clipboard.\","
      "\"parameters\":{\"type\":\"object\",\"properties\":{},\"required\":[]}"
    "}},"
    "{\"type\":\"function\",\"function\":{"
      "\"name\":\"write_clipboard\","
      "\"description\":\"Copy plain text onto the Macintosh Clipboard.\","
      "\"parameters\":{\"type\":\"object\",\"properties\":{"
        "\"text\":{\"type\":\"string\",\"description\":\"Text to place on the Mac Clipboard.\"}"
      "},\"required\":[\"text\"]}"
    "}},"
    "{\"type\":\"function\",\"function\":{"
      "\"name\":\"memory\","
      "\"description\":\"Read or update ScimitarHarness persistent cross-chat long-term memory (remember user preferences, projects, or durable facts across chats and reboots).\","
      "\"parameters\":{\"type\":\"object\",\"properties\":{"
        "\"action\":{\"type\":\"string\",\"enum\":[\"read\",\"add\",\"replace\",\"clear\"],\"description\":\"Memory operation.\"},"
        "\"content\":{\"type\":\"string\",\"description\":\"Fact to add or full replacement text.\"}"
      "},\"required\":[\"action\"]}"
    "}},"
    "{\"type\":\"function\",\"function\":{"
      "\"name\":\"load_skill\","
      "\"description\":\"Load full instructions for an available skill from the ScimitarHarness Skills folder by name (progressive disclosure).\","
      "\"parameters\":{\"type\":\"object\",\"properties\":{"
        "\"name\":{\"type\":\"string\",\"description\":\"Skill name from Available Skills catalog.\"}"
      "},\"required\":[\"name\"]}"
    "}}"
    "]";

const char *Tools_GetOpenAISchemaJSON(void)
{
    return kToolsSchemaJSON;
}

Boolean Tools_RequiresApproval(const char *toolName)
{
    if (!toolName) return true;
    if (strcmp(toolName, "write_file") == 0) return true;
    if (strcmp(toolName, "write_clipboard") == 0) return true;
    return false;
}

Boolean Tools_IsSessionApproved(const char *toolName)
{
    if (!toolName) return false;
    if (strcmp(toolName, "write_file") == 0) return sApproveWriteFile;
    if (strcmp(toolName, "write_clipboard") == 0) return sApproveWriteClip;
    return true;
}

void Tools_ApproveForSession(const char *toolName)
{
    if (!toolName) return;
    if (strcmp(toolName, "write_file") == 0) sApproveWriteFile = true;
    else if (strcmp(toolName, "write_clipboard") == 0) sApproveWriteClip = true;
}

void Tools_ResetSessionApprovals(void)
{
    sApproveWriteFile = false;
    sApproveWriteClip = false;
}

/* ---- Minimal JSON argument extractor ---- */

static const char *FindArgValue(const char *json, const char *key)
{
    size_t klen;
    const char *p = json;
    Boolean inStr = false;
    if (!json || !key) return NULL;
    klen = strlen(key);

    while (*p) {
        if (*p == '"') {
            if (!inStr) {
                const char *q = p + 1;
                if (strncmp(q, key, klen) == 0 && q[klen] == '"') {
                    const char *after = q + klen + 1;
                    while (*after == ' ' || *after == '\t' || *after == '\r' || *after == '\n') after++;
                    if (*after == ':') {
                        after++;
                        while (*after == ' ' || *after == '\t' || *after == '\r' || *after == '\n') after++;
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

static int HexDigit(char ch)
{
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
    return -1;
}

static Boolean ExtractJSONString(const char *json, const char *key, char *out, short outCap)
{
    const char *v = FindArgValue(json, key);
    const char *p;
    short n = 0;

    if (!out || outCap <= 1) return false;
    out[0] = '\0';
    if (!v || *v != '"') return false;

    p = v + 1;
    while (*p && *p != '"' && n < outCap - 1) {
        if (*p == '\\' && p[1]) {
            p++;
            switch (*p) {
            case '"':  out[n++] = '"'; p++; break;
            case '\\': out[n++] = '\\'; p++; break;
            case '/':  out[n++] = '/'; p++; break;
            case 'n':  out[n++] = '\n'; p++; break;
            case 'r':  out[n++] = '\r'; p++; break;
            case 't':  out[n++] = '\t'; p++; break;
            case 'u':
                if (p[1] && p[2] && p[3] && p[4]) {
                    int h0 = HexDigit(p[1]), h1 = HexDigit(p[2]),
                        h2 = HexDigit(p[3]), h3 = HexDigit(p[4]);
                    if (h0 >= 0 && h1 >= 0 && h2 >= 0 && h3 >= 0) {
                        uint32_t cp = (uint32_t)((h0 << 12) | (h1 << 8) | (h2 << 4) | h3);
                        if (cp >= 0x20 && cp < 0x7F) out[n++] = (char)cp;
                        else if (cp == 0x2018 || cp == 0x2019) out[n++] = '\'';
                        else if (cp == 0x201C || cp == 0x201D) out[n++] = '"';
                        else if (cp == 0x2013 || cp == 0x2014) out[n++] = '-';
                        else out[n++] = ' ';
                    }
                    p += 5;
                } else {
                    p++;
                }
                break;
            default:
                out[n++] = *p++;
                break;
            }
        } else {
            out[n++] = *p++;
        }
    }
    out[n] = '\0';
    return true;
}

static Boolean ExtractJSONBool(const char *json, const char *key, Boolean defVal)
{
    const char *v = FindArgValue(json, key);
    if (!v) return defVal;
    if (strncmp(v, "true", 4) == 0) return true;
    if (strncmp(v, "false", 5) == 0) return false;
    return defVal;
}

static void CStrToPStr(const char *src, Str255 dst)
{
    size_t n = strlen(src);
    if (n > 255) n = 255;
    dst[0] = (unsigned char)n;
    memcpy(dst + 1, src, n);
}

static void PStrToCStr(ConstStr255Param src, char *dst, short cap)
{
    short n = src[0];
    if (n >= cap) n = cap - 1;
    memcpy(dst, src + 1, (size_t)n);
    dst[n] = '\0';
}

/* Normalize Unix-ish '/' separators if the model slips, preserving HFS colons */
static void NormalizeHFSPath(const char *in, char *out, short cap)
{
    short n = 0;
    const char *p = in;
    if (!in || !out || cap <= 1) return;
    while (*p == ' ' || *p == '\t') p++;
    if (*p == '/') p++;
    while (*p && n < cap - 1) {
        char ch = *p++;
        if (ch == '/') ch = ':';
        out[n++] = ch;
    }
    while (n > 0 && (out[n - 1] == ' ' || out[n - 1] == '\t')) n--;
    out[n] = '\0';
}

static Boolean FindVolumeByName(const char *volNameC, short *vRefOut)
{
    HParamBlockRec pb;
    Str255 name;
    short idx = 1;
    char cand[64];

    for (idx = 1; idx <= 32; idx++) {
        memset(&pb, 0, sizeof(pb));
        name[0] = 0;
        pb.volumeParam.ioNamePtr = name;
        pb.volumeParam.ioVolIndex = idx;
        if (PBHGetVInfoSync(&pb) != noErr) break;
        PStrToCStr(name, cand, (short)sizeof(cand));
        if (strcmp(cand, volNameC) == 0) {
            if (vRefOut) *vRefOut = pb.volumeParam.ioVRefNum;
            return true;
        }
    }
    return false;
}

/* ---- Tool implementations ---- */

static Boolean Tool_GetMacInfo(char *out, short cap)
{
    unsigned long secs = 0;
    DateTimeRec dt;
    long sysVer = 0;
    unsigned long appFreeKB, tempFreeKB;
    short pos = 0;
    HParamBlockRec pb;
    Str255 vname;
    short idx;

    GetDateTime(&secs);
    SecondsToDate(secs, &dt);
    if (Gestalt(gestaltSystemVersion, &sysVer) != noErr) {
        sysVer = 0x0810;
    }
    appFreeKB = (unsigned long)(FreeMem() / 1024L);
    tempFreeKB = (unsigned long)(TempFreeMem() / 1024L);

    pos = (short)snprintf(
        out, (size_t)cap,
        "Date/Time: %04d-%02d-%02d %02d:%02d:%02d\n"
        "Mac OS: %ld.%ld.%ld\n"
        "Free RAM: app %lu KB, temp %lu KB\n"
        "Volumes:",
        (int)dt.year, (int)dt.month, (int)dt.day,
        (int)dt.hour, (int)dt.minute, (int)dt.second,
        (sysVer >> 8) & 0xFFL, (sysVer >> 4) & 0x0FL, sysVer & 0x0FL,
        appFreeKB, tempFreeKB);

    for (idx = 1; idx <= 12 && pos < cap - 40; idx++) {
        char vn[64];
        unsigned long freeMB;
        memset(&pb, 0, sizeof(pb));
        vname[0] = 0;
        pb.volumeParam.ioNamePtr = vname;
        pb.volumeParam.ioVolIndex = idx;
        if (PBHGetVInfoSync(&pb) != noErr) break;
        PStrToCStr(vname, vn, (short)sizeof(vn));
        freeMB = ((unsigned long)(uint16_t)pb.volumeParam.ioVFrBlk *
                  (unsigned long)pb.volumeParam.ioVAlBlkSiz) / (1024UL * 1024UL);
        pos += (short)snprintf(out + pos, (size_t)(cap - pos),
                               " %s: (%lu MB free);", vn, freeMB);
    }
    return true;
}

static Boolean Tool_ListFiles(const char *argsJSON, char *out, short cap)
{
    char rawPath[256];
    char normPath[256];
    short pos = 0;

    rawPath[0] = '\0';
    ExtractJSONString(argsJSON, "path", rawPath, (short)sizeof(rawPath));
    NormalizeHFSPath(rawPath, normPath, (short)sizeof(normPath));

    /* Empty path -> list mounted volumes */
    if (normPath[0] == '\0' || strcmp(normPath, ":") == 0) {
        HParamBlockRec pb;
        Str255 vname;
        short idx;
        pos = (short)snprintf(out, (size_t)cap, "Mounted volumes:\n");
        for (idx = 1; idx <= 20 && pos < cap - 48; idx++) {
            char vn[64];
            unsigned long freeMB;
            memset(&pb, 0, sizeof(pb));
            vname[0] = 0;
            pb.volumeParam.ioNamePtr = vname;
            pb.volumeParam.ioVolIndex = idx;
            if (PBHGetVInfoSync(&pb) != noErr) break;
            PStrToCStr(vname, vn, (short)sizeof(vn));
            freeMB = ((unsigned long)(uint16_t)pb.volumeParam.ioVFrBlk *
                      (unsigned long)pb.volumeParam.ioVAlBlkSiz) / (1024UL * 1024UL);
            pos += (short)snprintf(out + pos, (size_t)(cap - pos),
                                   "- %s: (%lu MB free)\n", vn, freeMB);
        }
        return true;
    }

    /* Resolve target folder (volume root or subfolder) */
    {
        short vRef = 0;
        long dirID = fsRtDirID;
        size_t plen = strlen(normPath);
        const char *firstColon = strchr(normPath, ':');
        CInfoPBRec cpb;
        Str255 itemName;
        short idx;
        short count = 0;

        if (!firstColon || (firstColon == normPath + plen - 1)) {
            /* Volume root: "MicroMac" or "MicroMac:" */
            char volC[64];
            size_t vnLen = firstColon ? (size_t)(firstColon - normPath) : plen;
            if (vnLen >= sizeof(volC)) vnLen = sizeof(volC) - 1;
            memcpy(volC, normPath, vnLen);
            volC[vnLen] = '\0';
            if (!FindVolumeByName(volC, &vRef)) {
                snprintf(out, (size_t)cap, "Error: volume '%s' not found.", volC);
                return false;
            }
            dirID = fsRtDirID;
        } else {
            /* Subfolder path */
            FSSpec spec;
            Str255 pPath;
            OSErr err;
            /* Strip trailing colon for FSMakeFSSpec on folder name */
            if (plen > 1 && normPath[plen - 1] == ':') {
                normPath[plen - 1] = '\0';
            }
            CStrToPStr(normPath, pPath);
            err = FSMakeFSSpec(0, 0, pPath, &spec);
            if (err != noErr) {
                snprintf(out, (size_t)cap, "Error: path '%s' not found (err %d).", normPath, (int)err);
                return false;
            }
            memset(&cpb, 0, sizeof(cpb));
            cpb.dirInfo.ioNamePtr = spec.name;
            cpb.dirInfo.ioVRefNum = spec.vRefNum;
            cpb.dirInfo.ioFDirIndex = 0;
            cpb.dirInfo.ioDrDirID = spec.parID;
            err = PBGetCatInfoSync(&cpb);
            if (err != noErr || !(cpb.dirInfo.ioFlAttrib & 0x10)) {
                snprintf(out, (size_t)cap, "Error: '%s' is not a folder.", normPath);
                return false;
            }
            vRef = spec.vRefNum;
            dirID = cpb.dirInfo.ioDrDirID;
        }

        pos = (short)snprintf(out, (size_t)cap, "Contents of %s:\n", normPath);
        for (idx = 1; idx <= 64 && count < 40 && pos < cap - 56; idx++) {
            char nameC[64];
            memset(&cpb, 0, sizeof(cpb));
            itemName[0] = 0;
            cpb.hFileInfo.ioNamePtr = itemName;
            cpb.hFileInfo.ioVRefNum = vRef;
            cpb.hFileInfo.ioFDirIndex = idx;
            cpb.hFileInfo.ioDirID = dirID;
            if (PBGetCatInfoSync(&cpb) != noErr) break;
            PStrToCStr(itemName, nameC, (short)sizeof(nameC));
            if (cpb.hFileInfo.ioFlAttrib & 0x10) {
                pos += (short)snprintf(out + pos, (size_t)(cap - pos), "[DIR] %s\n", nameC);
            } else {
                long fsize = cpb.hFileInfo.ioFlLgLen;
                uint32_t ft = (uint32_t)cpb.hFileInfo.ioFlFndrInfo.fdType;
                char tstr[5];
                tstr[0] = (char)((ft >> 24) & 0xFF);
                tstr[1] = (char)((ft >> 16) & 0xFF);
                tstr[2] = (char)((ft >> 8) & 0xFF);
                tstr[3] = (char)(ft & 0xFF);
                tstr[4] = '\0';
                for (short k = 0; k < 4; k++) {
                    if ((unsigned char)tstr[k] < 0x20 || (unsigned char)tstr[k] >= 0x7F) tstr[k] = '?';
                }
                pos += (short)snprintf(out + pos, (size_t)(cap - pos),
                                       "%s (%ld B, %s)\n", nameC, fsize, tstr);
            }
            count++;
        }
        if (count == 0) {
            snprintf(out + pos, (size_t)(cap - pos), "(empty folder)\n");
        }
        return true;
    }
}

static Boolean Tool_ReadFile(const char *argsJSON, char *out, short cap)
{
    char rawPath[256], normPath[256];
    Str255 pPath;
    FSSpec spec;
    short refNum = 0;
    long eof = 0, toRead = 0;
    OSErr err;
    static char readBuf[960];
    short pos = 0;
    long i;

    if (!ExtractJSONString(argsJSON, "path", rawPath, (short)sizeof(rawPath)) || !rawPath[0]) {
        snprintf(out, (size_t)cap, "Error: missing required 'path' argument.");
        return false;
    }
    NormalizeHFSPath(rawPath, normPath, (short)sizeof(normPath));
    CStrToPStr(normPath, pPath);

    err = FSMakeFSSpec(0, 0, pPath, &spec);
    if (err != noErr) {
        snprintf(out, (size_t)cap, "Error: file '%s' not found (err %d).", normPath, (int)err);
        return false;
    }
    err = FSpOpenDF(&spec, fsRdPerm, &refNum);
    if (err != noErr) {
        snprintf(out, (size_t)cap, "Error: cannot open '%s' (err %d).", normPath, (int)err);
        return false;
    }
    GetEOF(refNum, &eof);
    toRead = eof;
    if (toRead > (long)sizeof(readBuf) - 1) toRead = (long)sizeof(readBuf) - 1;
    if (toRead > 0) {
        err = FSRead(refNum, &toRead, readBuf);
        if (err != noErr && err != eofErr) {
            FSClose(refNum);
            snprintf(out, (size_t)cap, "Error: read failed (err %d).", (int)err);
            return false;
        }
    }
    FSClose(refNum);

    pos = (short)snprintf(out, (size_t)cap, "File %s (%ld bytes):\n", normPath, eof);
    for (i = 0; i < toRead && pos < cap - 32; i++) {
        unsigned char ch = (unsigned char)readBuf[i];
        if (ch == '\r') out[pos++] = '\n';
        else if (ch == '\n' || ch == '\t' || (ch >= 0x20 && ch < 0x7F)) out[pos++] = (char)ch;
        else out[pos++] = ' ';
    }
    if (eof > toRead && pos < cap - 24) {
        pos += (short)snprintf(out + pos, (size_t)(cap - pos), "\n...(truncated)");
    }
    out[pos] = '\0';
    return true;
}

static Boolean Tool_WriteFile(const char *argsJSON, char *out, short cap)
{
    char rawPath[256], normPath[256];
    static char content[1024];
    Boolean append;
    Str255 pPath;
    FSSpec spec;
    short refNum = 0;
    long len;
    OSErr err;
    long i;

    if (!ExtractJSONString(argsJSON, "path", rawPath, (short)sizeof(rawPath)) || !rawPath[0]) {
        snprintf(out, (size_t)cap, "Error: missing required 'path' argument.");
        return false;
    }
    if (!ExtractJSONString(argsJSON, "content", content, (short)sizeof(content))) {
        snprintf(out, (size_t)cap, "Error: missing required 'content' argument.");
        return false;
    }
    append = ExtractJSONBool(argsJSON, "append", false);

    NormalizeHFSPath(rawPath, normPath, (short)sizeof(normPath));
    CStrToPStr(normPath, pPath);

    err = FSMakeFSSpec(0, 0, pPath, &spec);
    if (err != noErr && err != fnfErr) {
        snprintf(out, (size_t)cap, "Error: invalid destination path '%s' (err %d).", normPath, (int)err);
        return false;
    }
    if (err == fnfErr) {
        err = FSpCreate(&spec, 'ttxt', 'TEXT', smSystemScript);
        if (err != noErr) {
            snprintf(out, (size_t)cap, "Error: could not create '%s' (err %d).", normPath, (int)err);
            return false;
        }
    }

    err = FSpOpenDF(&spec, fsWrPerm, &refNum);
    if (err != noErr) {
        snprintf(out, (size_t)cap, "Error: cannot open '%s' for writing (err %d).", normPath, (int)err);
        return false;
    }

    /* Convert LF -> CR for native classic Mac SimpleText line endings */
    len = (long)strlen(content);
    for (i = 0; i < len; i++) {
        if (content[i] == '\n') content[i] = '\r';
    }

    if (append) {
        SetFPos(refNum, fsFromLEOF, 0);
    } else {
        SetEOF(refNum, 0);
    }
    err = FSWrite(refNum, &len, content);
    FSClose(refNum);
    if (err != noErr) {
        snprintf(out, (size_t)cap, "Error: write failed (err %d).", (int)err);
        return false;
    }

    snprintf(out, (size_t)cap, "%s %ld bytes to %s.",
             append ? "Appended" : "Wrote", len, normPath);
    return true;
}

static Boolean Tool_ReadClipboard(char *out, short cap)
{
    Handle h = NewHandle(0);
    long offset = 0;
    long len;
    short pos = 0;
    long i;

    if (!h) {
        snprintf(out, (size_t)cap, "Error: out of memory reading clipboard.");
        return false;
    }
    len = GetScrap(h, 'TEXT', &offset);
    if (len <= 0) {
        DisposeHandle(h);
        snprintf(out, (size_t)cap, "Clipboard is empty (no TEXT scrap).");
        return true;
    }

    HLock(h);
    pos = (short)snprintf(out, (size_t)cap, "Clipboard (%ld bytes):\n", len);
    for (i = 0; i < len && pos < cap - 24; i++) {
        unsigned char ch = (unsigned char)(*h)[i];
        if (ch == '\r') out[pos++] = '\n';
        else if (ch == '\n' || ch == '\t' || (ch >= 0x20 && ch < 0x7F)) out[pos++] = (char)ch;
        else out[pos++] = ' ';
    }
    if (i < len && pos < cap - 16) {
        pos += (short)snprintf(out + pos, (size_t)(cap - pos), "\n...(truncated)");
    }
    out[pos] = '\0';
    HUnlock(h);
    DisposeHandle(h);
    return true;
}

static Boolean Tool_WriteClipboard(const char *argsJSON, char *out, short cap)
{
    static char text[1024];
    long len, i;

    if (!ExtractJSONString(argsJSON, "text", text, (short)sizeof(text))) {
        snprintf(out, (size_t)cap, "Error: missing required 'text' argument.");
        return false;
    }
    len = (long)strlen(text);
    for (i = 0; i < len; i++) {
        if (text[i] == '\n') text[i] = '\r';
    }
    ZeroScrap();
    PutScrap(len, 'TEXT', text);
    snprintf(out, (size_t)cap, "Copied %ld bytes to the Macintosh Clipboard.", len);
    return true;
}

static Boolean Tool_Memory(const char *argsJSON, char *out, short cap)
{
    char action[24];
    static char content[1024];
    char errBuf[128];

    action[0] = '\0';
    content[0] = '\0';
    errBuf[0] = '\0';
    ExtractJSONString(argsJSON, "action", action, (short)sizeof(action));
    ExtractJSONString(argsJSON, "content", content, (short)sizeof(content));

    if (strcmp(action, "read") == 0 || !action[0]) {
        const char *m = Memory_GetText();
        if (m && m[0]) {
            snprintf(out, (size_t)cap, "Long-term memory:\n%s", m);
        } else {
            snprintf(out, (size_t)cap, "Long-term memory is currently empty.");
        }
        return true;
    }
    if (strcmp(action, "add") == 0) {
        if (!Memory_AddEntry(content, errBuf, (short)sizeof(errBuf))) {
            snprintf(out, (size_t)cap, "Error: %s", errBuf[0] ? errBuf : "could not save memory.");
            return false;
        }
        snprintf(out, (size_t)cap, "Saved to long-term memory: %s", content);
        return true;
    }
    if (strcmp(action, "replace") == 0) {
        if (!Memory_ReplaceText(content, errBuf, (short)sizeof(errBuf))) {
            snprintf(out, (size_t)cap, "Error: %s", errBuf[0] ? errBuf : "could not replace memory.");
            return false;
        }
        snprintf(out, (size_t)cap, "Replaced long-term memory (%lu bytes).",
                 (unsigned long)strlen(Memory_GetText()));
        return true;
    }
    if (strcmp(action, "clear") == 0) {
        Memory_Clear();
        snprintf(out, (size_t)cap, "Cleared long-term memory.");
        return true;
    }

    snprintf(out, (size_t)cap, "Error: unknown memory action '%s'.", action);
    return false;
}

static Boolean Tool_LoadSkill(const char *argsJSON, char *out, short cap)
{
    char name[SKILL_NAME_MAX];
    name[0] = '\0';
    if (!ExtractJSONString(argsJSON, "name", name, (short)sizeof(name)) || !name[0]) {
        snprintf(out, (size_t)cap, "Error: missing required 'name' argument.");
        return false;
    }
    return Skills_LoadBody(name, out, cap);
}

void Tools_FormatSummary(const char *toolName, const char *argsJSON,
                         char *out, short outCap)
{
    char arg[120];
    if (!out || outCap <= 1) return;
    if (!toolName) {
        out[0] = '\0';
        return;
    }
    if (strcmp(toolName, "load_skill") == 0) {
        if (ExtractJSONString(argsJSON, "name", arg, (short)sizeof(arg)) && arg[0]) {
            snprintf(out, (size_t)outCap, "load_skill(\"%s\")", arg);
            return;
        }
    }
    if (strcmp(toolName, "memory") == 0) {
        char act[24];
        act[0] = '\0';
        ExtractJSONString(argsJSON, "action", act, (short)sizeof(act));
        if (ExtractJSONString(argsJSON, "content", arg, (short)sizeof(arg)) && arg[0]) {
            if (strlen(arg) > 32) {
                arg[29] = '.'; arg[30] = '.'; arg[31] = '.'; arg[32] = '\0';
            }
            snprintf(out, (size_t)outCap, "memory(%s, \"%s\")", act[0] ? act : "read", arg);
        } else {
            snprintf(out, (size_t)outCap, "memory(%s)", act[0] ? act : "read");
        }
        return;
    }
    if (strcmp(toolName, "list_files") == 0 ||
        strcmp(toolName, "read_file") == 0 ||
        strcmp(toolName, "write_file") == 0) {
        if (ExtractJSONString(argsJSON, "path", arg, (short)sizeof(arg)) && arg[0]) {
            snprintf(out, (size_t)outCap, "%s(\"%s\")", toolName, arg);
            return;
        }
    } else if (strcmp(toolName, "write_clipboard") == 0) {
        if (ExtractJSONString(argsJSON, "text", arg, (short)sizeof(arg)) && arg[0]) {
            if (strlen(arg) > 36) {
                arg[33] = '.'; arg[34] = '.'; arg[35] = '.'; arg[36] = '\0';
            }
            snprintf(out, (size_t)outCap, "write_clipboard(\"%s\")", arg);
            return;
        }
    }
    snprintf(out, (size_t)outCap, "%s()", toolName);
}

Boolean Tools_Execute(const char *toolName, const char *argsJSON,
                      char *resultOut, short resultCap)
{
    if (!toolName || !resultOut || resultCap <= 1) return false;
    resultOut[0] = '\0';

    if (strcmp(toolName, "get_mac_info") == 0) {
        return Tool_GetMacInfo(resultOut, resultCap);
    }
    if (strcmp(toolName, "list_files") == 0) {
        return Tool_ListFiles(argsJSON, resultOut, resultCap);
    }
    if (strcmp(toolName, "read_file") == 0) {
        return Tool_ReadFile(argsJSON, resultOut, resultCap);
    }
    if (strcmp(toolName, "write_file") == 0) {
        return Tool_WriteFile(argsJSON, resultOut, resultCap);
    }
    if (strcmp(toolName, "read_clipboard") == 0) {
        return Tool_ReadClipboard(resultOut, resultCap);
    }
    if (strcmp(toolName, "write_clipboard") == 0) {
        return Tool_WriteClipboard(argsJSON, resultOut, resultCap);
    }
    if (strcmp(toolName, "memory") == 0) {
        return Tool_Memory(argsJSON, resultOut, resultCap);
    }
    if (strcmp(toolName, "load_skill") == 0) {
        return Tool_LoadSkill(argsJSON, resultOut, resultCap);
    }

    snprintf(resultOut, (size_t)resultCap, "Error: unknown tool '%s'.", toolName);
    return false;
}
