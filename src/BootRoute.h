#pragma once

// Ordinary boots and wakes end on Home or in the open book. With a Device PIN set,
// setup() puts the PIN prompt there first and keeps where it would have gone; the right
// PIN calls finishBootRoute() to go there. Defined in main.cpp, like silentRestart().
void finishBootRoute();
