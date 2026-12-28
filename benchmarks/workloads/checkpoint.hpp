#pragma once

#include <csignal>

// Pauses this process so that MemScope can measure it. MemScope then ends it, so nothing after
// this call runs during a measurement.
inline void pause_for_measurement() { std::raise(SIGSTOP); }
