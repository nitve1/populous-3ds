#pragma once
enum { SET_AUTO, SET_SAVER, SET_BOTTOM, NSET };
extern int g_set[NSET]; extern volatile int g_bat, g_bat_low, g_charging, g_autosave;
void set_next(int i);
