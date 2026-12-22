#pragma once

/* Covers the screen with the project name while a shot curve draws, then removes itself. Tap to skip. */
void ui_splash_show(void);

/* The same screen, but it stays until tapped or closed. */
void ui_splash_open(void);
void ui_splash_close(void);
