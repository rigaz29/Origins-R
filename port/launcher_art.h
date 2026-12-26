#ifndef ORIGINS_LAUNCHER_ART_H
#define ORIGINS_LAUNCHER_ART_H
/* The launcher's pictures (launcher_art.cpp): the sun over the ships off Attica for Chains of Olympus, the storm over
 * drowned Atlantis for Ghost of Sparta, and the chain between them. All of it is this port's own, drawn from paths. */
#include <d2d1.h>

static const float ART_W = 1120, ART_H = 720;   /* the window's inside, in units */

/* After the render target is made, and before it is released. */
bool art_make(ID2D1Factory* d2d, ID2D1RenderTarget* rt);
void art_release(void);
bool art_ready(void);
/* Both worlds over the whole window. at: 0 with Chains of Olympus chosen and the wider, 1 with Ghost of Sparta. */
void art_worlds(float at);
/* Where the chain is at a height. */
float art_seam(float at, float y);
/* A strip of one of them, for the settings' sides. */
void art_strip(int which, D2D1_RECT_F r);

#endif
