#ifndef LINEEDIT_H
#define LINEEDIT_H
#include <stddef.h>
int read_line(const char *prompt, char *out, size_t cap);
int complete_candidates(const char *prefix, int command_position, char out[][256], int max);
const char *line_hint(const char *command);
#endif
