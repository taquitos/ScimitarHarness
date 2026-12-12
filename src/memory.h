#ifndef SCIMITAR_MEMORY_H
#define SCIMITAR_MEMORY_H

#include <Types.h>

#define SCIM_MEMORY_MAX 1536

/* Load/save persistent cross-chat memory (System Folder:Preferences:ScimitarHarness Memory) */
Boolean     Memory_Load(void);
Boolean     Memory_Save(void);

const char *Memory_GetText(void);
Boolean     Memory_AddEntry(const char *entry, char *errOut, short errCap);
Boolean     Memory_ReplaceText(const char *newText, char *errOut, short errCap);
void        Memory_Clear(void);

#endif /* SCIMITAR_MEMORY_H */
