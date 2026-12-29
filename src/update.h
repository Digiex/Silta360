// Whether a newer release than this build exists.
#ifndef SILTA_UPDATE_H
#define SILTA_UPDATE_H

// This build's version: the release's tag is this with a "v" before it.
#define SILTA_VERSION "1.0.1"
// The page of the newest release: it redirects to .../releases/tag/<tag>.
#define SILTA_UPDATE_URL "https://github.com/Digiex/Silta360/releases/latest"

// Whether |location|, where the page redirected to, names a release newer than |own| ("1.2.3"). A tag is "v" and up
// to four numbers with dots between them; anything else (no release yet, a sign-in page) is not newer. The tag's
// version without the "v" into |latest| (16 bytes) when it is newer.
int update_newer(const char *location, const char *own, char *latest);
// Asks the page. 1 a newer release exists (its version into |latest|), 0 none, -1 the page could not be asked.
int update_check(const char *url, const char *own, char *latest);
#endif
