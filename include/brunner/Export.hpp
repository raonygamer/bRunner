#pragma once

// What bRunner's library exports to the runtime and mods: its classes and functions that
// are defined out of line. Everything else in it stays hidden.
#if defined(_WIN32)
#if defined(BRUNNER_BUILDING)
#define BRUNNER_API __declspec(dllexport)
#else
#define BRUNNER_API __declspec(dllimport)
#endif
#else
#define BRUNNER_API __attribute__((visibility("default")))
#endif
