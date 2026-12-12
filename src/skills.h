#ifndef SCIMITAR_SKILLS_H
#define SCIMITAR_SKILLS_H

#include <Types.h>

#define SKILLS_MAX      16
#define SKILL_NAME_MAX  32
#define SKILL_DESC_MAX  96

typedef struct {
    char name[SKILL_NAME_MAX];
    char desc[SKILL_DESC_MAX];
    char fileName[32];
} ScimitarSkillMeta;

/* Initialize & scan System Folder:Preferences:ScimitarHarness Skills (seeds defaults if empty) */
short       Skills_Scan(void);
short       Skills_Count(void);
const ScimitarSkillMeta *Skills_Get(short idx);

/* Build compact progressive-disclosure catalog for system prompt */
short       Skills_FormatCatalog(char *out, short outCap);

/* Load full skill instructions on demand by name (case-insensitive) */
Boolean     Skills_LoadBody(const char *name, char *out, short outCap);

#endif /* SCIMITAR_SKILLS_H */
