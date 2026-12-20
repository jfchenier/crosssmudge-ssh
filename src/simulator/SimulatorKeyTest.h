#pragma once

#ifdef SIMULATOR
// Simulator-only end-to-end check of the keyboard path: opens a Lua app,
// types a script of raw serial bytes through the same decoder the USB serial
// port uses, then writes the screen to a PGM image and exits.
//
//   CROSSSMUDGE_SIMULATOR_KEYTEST_APP=/.crosssmudge/applications/keytest
//   CROSSSMUDGE_SIMULATOR_KEYTEST_OUT=/tmp/keytest.pgm
void runSimulatorKeyTestTick();
#endif
