// Drawing of the fluid, walls and anything else in the tank. No physics here.
#ifndef RENDER_H
#define RENDER_H

#include "fluid.h"

#define WIN_W 1280
#define WIN_H 720
#define PPM   (WIN_W / TANK_W)            // pixels per metre

typedef enum { VIEW_DOTS, VIEW_WATER, VIEW_COUNT } View;

void render_init(void);                   // call after the window is open
void render_fluid(const Fluid *f, View view, bool by_pressure);
void render_shutdown(void);

#endif
