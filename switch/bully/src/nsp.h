#ifndef NSP_H
#define NSP_H
#include <switch.h>
extern Result nsp_rc[4]; // why the process handle is missing
int nsp_has_romfs(void); // the game data is in the romfs
void nsp_init(void); // first thing in main
#endif
