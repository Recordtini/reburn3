#ifndef REBURN_MOVIE_REDIRECT_H
#define REBURN_MOVIE_REDIRECT_H

namespace reburn::b3::movies {

enum class RedirectMode {
  Original,
  Short,
  Native
};

RedirectMode RequestedRedirectMode();
bool InstallShortMovieRedirect();

} // namespace reburn::b3::movies

#endif // REBURN_MOVIE_REDIRECT_H
