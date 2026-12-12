#include "skills.h"

#include <Files.h>
#include <stdio.h>
#include <string.h>

static const unsigned char kSkillsFolderName[] = "\pScimitarHarness Skills";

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

static ScimitarSkillMeta sSkills[SKILLS_MAX];
static short sSkillCount = 0;
static int16_t sSkillsVRef = 0;
static int32_t sSkillsDirID = 0;

static char LowerCh(char ch)
{
    if (ch >= 'A' && ch <= 'Z') return (char)(ch + 32);
    return ch;
}

static Boolean StrCaseEq(const char *a, const char *b)
{
    if (!a || !b) return false;
    while (*a && *b) {
        if (LowerCh(*a) != LowerCh(*b)) return false;
        a++;
        b++;
    }
    return (*a == '\0' && *b == '\0');
}

static void PToCStr(ConstStr255Param src, char *dst, short cap)
{
    short n = src[0];
    if (n >= cap) n = cap - 1;
    memcpy(dst, src + 1, (size_t)n);
    dst[n] = '\0';
}

static void CToPStr(const char *src, Str255 dst)
{
    size_t n = strlen(src);
    if (n > 255) n = 255;
    dst[0] = (unsigned char)n;
    memcpy(dst + 1, src, n);
}

static Boolean EnsureSkillsFolder(int16_t *vRefOut, int32_t *dirIDOut)
{
    int16_t prefVRef = 0;
    int32_t prefDirID = 0;
    CInfoPBRec cpb;
    Str255 name;
    long createdID = 0;
    OSErr err;

    if (FindFolder(kOnSystemDisk, kPreferencesFolderType, true, &prefVRef, &prefDirID) != noErr) {
        return false;
    }

    memcpy(name, kSkillsFolderName, kSkillsFolderName[0] + 1);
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

    {
        HParamBlockRec hpb;
        memset(&hpb, 0, sizeof(hpb));
        hpb.fileParam.ioNamePtr = name;
        hpb.fileParam.ioVRefNum = prefVRef;
        hpb.fileParam.ioDirID = prefDirID;
        err = PBDirCreateSync(&hpb);
        if (err != noErr) return false;
        createdID = hpb.fileParam.ioDirID;
    }
    *vRefOut = prefVRef;
    *dirIDOut = createdID;
    return true;
}

static void WriteStarterSkill(int16_t vRef, int32_t dirID,
                              const char *fileName, const char *content)
{
    Str255 pName;
    short refNum = 0;
    long len;
    OSErr err;

    CToPStr(fileName, pName);
    HCreate(vRef, dirID, pName, 'ttxt', 'TEXT');
    err = HOpen(vRef, dirID, pName, fsWrPerm, &refNum);
    if (err != noErr) return;

    len = (long)strlen(content);
    SetEOF(refNum, 0);
    FSWrite(refNum, &len, content);
    FSClose(refNum);
}

static void SeedDefaultSkills(int16_t vRef, int32_t dirID)
{
    WriteStarterSkill(
        vRef, dirID, "mac-organizer.txt",
        "---\r"
        "name: mac-organizer\r"
        "description: Inspect and summarize files on the Mac Desktop or Share volume.\r"
        "---\r"
        "When helping organize or inspect Macintosh files:\r"
        "1. Use list_files with classic colon-separated HFS paths (e.g. MicroMac:Desktop Folder or Share:).\r"
        "2. Use read_file only on relevant plain-text files.\r"
        "3. Present a clean, concise plain-text inventory grouped by folders, apps, and documents.\r"
        "4. Always ask or use write_file only when the user explicitly requests creating a summary note.\r");

    WriteStarterSkill(
        vRef, dirID, "retro-coder.txt",
        "---\r"
        "name: retro-coder\r"
        "description: Classic 68k C, Retro68, MacTCP, and Color QuickDraw coding helper.\r"
        "---\r"
        "When answering classic Macintosh 68k programming questions:\r"
        "1. Keep heap and .bss footprint tight; prefer TempNewHandle/useTempMem for large buffers.\r"
        "2. Use Multiversal Interfaces / Universal Interfaces Toolbox conventions (Pascal strings, HLock/HUnlock).\r"
        "3. Remember 68k big-endian byte order and Mac OS 8.1 Open Transport MacTCP quirks.\r"
        "4. Keep code snippets compact and plain text without markdown code fences.\r");

    WriteStarterSkill(
        vRef, dirID, "note-taker.txt",
        "---\r"
        "name: note-taker\r"
        "description: Turn ideas into crisp SimpleText notes on Desktop or Clipboard.\r"
        "---\r"
        "When taking notes or drafting documents:\r"
        "1. Structure the note with a clear plain-text title, date (via get_mac_info if helpful), and short bullet points.\r"
        "2. Offer or write directly to MicroMac:Desktop Folder:<Name>.txt via write_file when asked to save.\r"
        "3. Use write_clipboard when the user wants to paste into ClarisWorks or SimpleText.\r");
}

static void TrimInPlace(char *s)
{
    short len, start = 0;
    if (!s) return;
    while (s[start] == ' ' || s[start] == '\t' || s[start] == '"' || s[start] == '\'') start++;
    if (start > 0) memmove(s, s + start, strlen(s + start) + 1);
    len = (short)strlen(s);
    while (len > 0 && (s[len - 1] == ' ' || s[len - 1] == '\t' ||
                       s[len - 1] == '\r' || s[len - 1] == '\n' ||
                       s[len - 1] == '"' || s[len - 1] == '\'')) {
        s[--len] = '\0';
    }
}

static void StripExtension(const char *fileName, char *out, short cap)
{
    const char *dot;
    size_t len;
    dot = strrchr(fileName, '.');
    len = dot ? (size_t)(dot - fileName) : strlen(fileName);
    if (len >= (size_t)cap) len = (size_t)(cap - 1);
    memcpy(out, fileName, len);
    out[len] = '\0';
}

static void ParseSkillHeader(const char *fileName, const char *buf, ScimitarSkillMeta *meta)
{
    const char *p = buf;
    Boolean inFront = false;
    short lineNo = 0;

    memset(meta, 0, sizeof(*meta));
    strncpy(meta->fileName, fileName, sizeof(meta->fileName) - 1);
    StripExtension(fileName, meta->name, (short)sizeof(meta->name));

    while (*p && lineNo < 12) {
        char line[160];
        short n = 0;
        while (*p && *p != '\r' && *p != '\n' && n < (short)sizeof(line) - 1) {
            line[n++] = *p++;
        }
        line[n] = '\0';
        while (*p == '\r' || *p == '\n') p++;
        lineNo++;

        if (lineNo == 1 && strncmp(line, "---", 3) == 0) {
            inFront = true;
            continue;
        }
        if (inFront && strncmp(line, "---", 3) == 0) {
            break;
        }
        if (strncmp(line, "name:", 5) == 0 || strncmp(line, "Name:", 5) == 0) {
            strncpy(meta->name, line + 5, sizeof(meta->name) - 1);
            TrimInPlace(meta->name);
        } else if (strncmp(line, "description:", 12) == 0 ||
                   strncmp(line, "Description:", 12) == 0) {
            strncpy(meta->desc, line + 12, sizeof(meta->desc) - 1);
            TrimInPlace(meta->desc);
        } else if (!inFront && !meta->desc[0] && line[0] && line[0] != '#') {
            strncpy(meta->desc, line, sizeof(meta->desc) - 1);
            TrimInPlace(meta->desc);
            break;
        }
    }

    if (!meta->desc[0]) {
        strncpy(meta->desc, "Custom Macintosh skill instructions.", sizeof(meta->desc) - 1);
    }
}

static short ScanPass(int16_t vRef, int32_t dirID)
{
    CInfoPBRec cpb;
    Str255 itemName;
    short idx;
    short found = 0;
    static char headBuf[384];

    for (idx = 1; idx <= 48 && found < SKILLS_MAX; idx++) {
        char fn[32];
        short refNum = 0;
        long toRead;

        memset(&cpb, 0, sizeof(cpb));
        itemName[0] = 0;
        cpb.hFileInfo.ioNamePtr = itemName;
        cpb.hFileInfo.ioVRefNum = vRef;
        cpb.hFileInfo.ioFDirIndex = idx;
        cpb.hFileInfo.ioDirID = dirID;
        if (PBGetCatInfoSync(&cpb) != noErr) break;
        if (cpb.hFileInfo.ioFlAttrib & 0x10) continue; /* Skip folders */

        PToCStr(itemName, fn, (short)sizeof(fn));
        if (fn[0] == '.') continue;

        if (HOpen(vRef, dirID, itemName, fsRdPerm, &refNum) != noErr) continue;
        toRead = (long)sizeof(headBuf) - 1;
        FSRead(refNum, &toRead, headBuf);
        FSClose(refNum);
        if (toRead < 0) toRead = 0;
        headBuf[toRead] = '\0';

        ParseSkillHeader(fn, headBuf, &sSkills[found]);
        found++;
    }
    return found;
}

short Skills_Scan(void)
{
    sSkillCount = 0;
    if (!EnsureSkillsFolder(&sSkillsVRef, &sSkillsDirID)) {
        return 0;
    }
    sSkillCount = ScanPass(sSkillsVRef, sSkillsDirID);
    if (sSkillCount == 0) {
        SeedDefaultSkills(sSkillsVRef, sSkillsDirID);
        sSkillCount = ScanPass(sSkillsVRef, sSkillsDirID);
    }
    return sSkillCount;
}

short Skills_Count(void)
{
    return sSkillCount;
}

const ScimitarSkillMeta *Skills_Get(short idx)
{
    if (idx < 0 || idx >= sSkillCount) return NULL;
    return &sSkills[idx];
}

short Skills_FormatCatalog(char *out, short outCap)
{
    short pos = 0;
    short i;
    if (!out || outCap <= 1) return 0;
    out[0] = '\0';
    if (sSkillCount <= 0) return 0;

    pos = (short)snprintf(out, (size_t)outCap,
                          "[Available Skills - call load_skill(name) when relevant]");
    for (i = 0; i < sSkillCount && pos < outCap - 40; i++) {
        pos += (short)snprintf(out + pos, (size_t)(outCap - pos),
                               "\n- %s: %s", sSkills[i].name, sSkills[i].desc);
    }
    return pos;
}

Boolean Skills_LoadBody(const char *name, char *out, short outCap)
{
    short i;
    short match = -1;
    Str255 pName;
    short refNum = 0;
    long eof = 0, toRead = 0;
    static char raw[1200];
    const char *body = raw;
    short pos = 0;
    OSErr err;

    if (!name || !name[0] || !out || outCap <= 1) return false;
    out[0] = '\0';

    if (sSkillCount == 0) Skills_Scan();
    for (i = 0; i < sSkillCount; i++) {
        if (StrCaseEq(sSkills[i].name, name) || StrCaseEq(sSkills[i].fileName, name)) {
            match = i;
            break;
        }
    }
    if (match < 0) {
        snprintf(out, (size_t)outCap, "Skill '%s' not found.", name);
        return false;
    }

    CToPStr(sSkills[match].fileName, pName);
    err = HOpen(sSkillsVRef, sSkillsDirID, pName, fsRdPerm, &refNum);
    if (err != noErr) {
        snprintf(out, (size_t)outCap, "Could not open skill '%s' (err %d).", name, (int)err);
        return false;
    }
    GetEOF(refNum, &eof);
    toRead = eof;
    if (toRead >= (long)sizeof(raw)) toRead = (long)sizeof(raw) - 1;
    if (toRead > 0) FSRead(refNum, &toRead, raw);
    FSClose(refNum);
    raw[toRead] = '\0';

    /* Normalize CR -> LF */
    for (i = 0; i < (short)toRead; i++) {
        if (raw[i] == '\r') raw[i] = '\n';
    }

    /* Skip YAML frontmatter block if present */
    if (strncmp(body, "---\n", 4) == 0) {
        const char *endFront = strstr(body + 4, "\n---");
        if (endFront) {
            body = endFront + 4;
            while (*body == '\n' || *body == '\r') body++;
        }
    }

    pos = (short)snprintf(out, (size_t)outCap, "[Skill: %s]\n", sSkills[match].name);
    while (*body && pos < outCap - 1) {
        out[pos++] = *body++;
    }
    out[pos] = '\0';
    return true;
}
