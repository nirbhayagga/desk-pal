// The pals that the one who's out lives with (pet.h petMates), up to two: they come along from room
// to room and from board to board, wander by themselves, eat and play when the other one does, sleep
// in beds next to it, and now and then two of them do something together. They can be petted like
// any pal.
#pragma once
#include <TFT_eSPI.h>
#include "skins.h"

void mateUpdate(uint32_t now);                 // every loop, after the pet's and the friends'
void mateDraw(TFT_eSprite &band, uint32_t now);        // behind the main pet
void mateDrawBubble(TFT_eSprite &band, uint32_t now);  // after everything else

constexpr int MATE_MAX = 2;
int mateCount();          // how many are here with the pet
int mateSkin(int k = 0);  // who the k-th one is, left to right, or -1
int mateX(int k = 0);     // its left edge on screen (-1000: nobody)
bool mateIs(int skin);    // that pal is here with the pet (or on its way in or out)
bool mateAt(int x, int y);  // is that on one of them, and not on the pet in front of it?
bool mateTouch(bool down, int x, int y, uint32_t now);  // like petTouch; true: this finger is the partner's
void mateSay(const char *s, uint32_t now, uint32_t ms = 4500, uint32_t delay = 0);
void mateHush();
bool mateTalking(uint32_t now);
void mateStand(int k, int x, uint32_t now);  // the k-th one goes there and stays while friends are over
void mateTogether(int what, uint32_t now);  // something together now (-1: anything), as they do by themselves

// On a computer, some of them can go out on the desktop with the pet (desktop/roam.h): they leave the room.
void mateSetOut(int n);               // how many go along, at most
int mateOutList(int out[MATE_MAX]);   // who's out there with it now

// What the pet does, it does too (pet.cpp).
int mateMiddle();                             // where the pet stands for things in the middle: with room for everyone
void mateJoin(Act a, uint32_t now);           // the same animation, a moment later
void mateMeal(Act first, Act after, uint32_t now);  // to the middle, next to the pet, and eats or drinks
void mateEnter(int side, bool back, uint32_t now);  // walks in behind it; back: it was out, so if this one stayed home it's here already
void mateLeave(bool right, uint32_t now);     // walks out with it
bool mateOffstage();                          // all the way out (or nobody)
