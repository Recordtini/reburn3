#ifndef REBURN_MOVIE_HOOKS_X86_H
#define REBURN_MOVIE_HOOKS_X86_H

namespace reburn::b3::movies {

// Installs the checked NTSC-U 1.0 x86 bridge for the single finite movie ID
// selected by REBURN_NATIVE_MOVIE_ID. The IPC objects named by
// REBURN_MOVIE_IPC_BASE are opened here so none of the game-thread hooks need
// to allocate, touch the filesystem, or wait.
bool InstallNativeMovieHooks();

} // namespace reburn::b3::movies

#endif // REBURN_MOVIE_HOOKS_X86_H
