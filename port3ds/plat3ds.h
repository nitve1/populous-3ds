// No <3ds.h> here: its Handle type collides with the one in runtime/handles.h.
#pragma once
__attribute__((noreturn)) void plat_quit(int code);
void plat_error(const char *msg);
