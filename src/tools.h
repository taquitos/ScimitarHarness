#ifndef SCIMITAR_TOOLS_H
#define SCIMITAR_TOOLS_H

#include <Types.h>
#include <stdint.h>

/* Compact OpenAI-compatible JSON array for the "tools" request parameter */
const char *Tools_GetOpenAISchemaJSON(void);

/* Returns true for mutating tools (write_file, write_clipboard) that prompt approval */
Boolean Tools_RequiresApproval(const char *toolName);

/* Per-session approval cache ("Allow Session" in Tool Approval dialog) */
Boolean Tools_IsSessionApproved(const char *toolName);
void    Tools_ApproveForSession(const char *toolName);
void    Tools_ResetSessionApprovals(void);

/* Format a human-readable one-line summary of tool + args for cards / dialogs */
void    Tools_FormatSummary(const char *toolName, const char *argsJSON,
                            char *out, short outCap);

/* Execute a classic Macintosh tool; writes plain-text result into resultOut */
Boolean Tools_Execute(const char *toolName, const char *argsJSON,
                      char *resultOut, short resultCap);

#endif /* SCIMITAR_TOOLS_H */
