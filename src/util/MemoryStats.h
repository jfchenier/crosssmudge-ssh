#pragma once

// Log heap (and PSRAM, when the board has it) use at INFO level, tagged with
// phase. Defined in main.cpp; main also calls it every 10 s while a serial
// monitor is attached.
void logMemoryStats(const char* phase);
