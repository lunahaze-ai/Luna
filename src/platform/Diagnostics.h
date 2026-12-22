#pragma once
// Development-only log next to the recordings; compiled out of the release build.

namespace luna::diagnostics {

#ifdef LUNA_DIAGNOSTICS
void log(const wchar_t* format, ...);
// Logs current private memory, to attribute costs to initialization steps.
void memory(const wchar_t* step);
#else
inline void log(const wchar_t*, ...) {}
inline void memory(const wchar_t*) {}
#endif

}  // namespace luna::diagnostics
