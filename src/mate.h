// The pal that the one who's out lives with (pet.h petMate): it comes along from room to room and
// from board to board, wanders by itself, eats and plays when the other one does, sleeps in a bed
// next to it, and now and then the two do something together. It can be petted like any pal.
#pragma once
#include <TFT_eSPI.h>
#include "skins.h"

void mateUpdate(uint32_t now);                 // every loop, after the pet's and the friends'
void mateDraw(TFT_eSprite &band, uint32_t now);        // behind the main pet
void mateDrawBubble(TFT_eSprite &band, uint32_t now);  // after everything else

int mateSkin();  // who it is, or -1 when nobody's here with the pet
int mateX();     // left edge on screen (-1000: nobody)
bool mateAt(int x, int y);  // is that on it, and not on the pet in front of it?
bool mateTouch(bool down, int x, int y, uint32_t now);  // like petTouch; true: this finger is the partner's
void mateSay(const char *s, uint32_t now, uint32_t ms = 4500, uint32_t delay = 0);
void mateHush();
bool mateTalking(uint32_t now);
void mateStand(int x, uint32_t now);  // goes there and stays while friends are over
void mateTogether(int what, uint32_t now);  // something together now (-1: anything), as it does by itself

// What the pet does, it does too (pet.cpp).
int mateMiddle();                             // where the pet stands for things in the middle: left or right of it, with room for both
void mateJoin(Act a, uint32_t now);           // the same animation, a moment later
void mateMeal(Act first, Act after, uint32_t now);  // to the middle, next to the pet, and eats or drinks
void mateEnter(int side, bool back, uint32_t now);  // walks in behind it; back: it was out, so if this one stayed home it's here already
void mateLeave(bool right, uint32_t now);     // walks out with it
bool mateOffstage();                          // all the way out (or nobody)
