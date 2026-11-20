#ifndef LINEEDIT_H
#define LINEEDIT_H
#include <stddef.h>
/* Return: >=0 byte length; -1 EOF (Ctrl+D on empty input); -2 interrupted (Ctrl+C). */
int read_line(const char *prompt, char *out, size_t cap);
/* Returns candidate count; copies up to max candidates into out. */
int complete_candidates(const char *prefix, int command_position, char out[][256], int max);
const char *line_hint(const char *command);
#endif
