/* nx_build.h - per-build identity salt.
 *
 * The build scripts generate a random NX_SALT per build and pass it with
 * /DNX_SALT=<decimal>u. Everything that would otherwise be a stable, public
 * name (config file, window class, mutex, staged overlay) derives from it, so
 * a signature recorded from one public build does not match the next.
 *
 * When NX_SALT is not defined (dev builds, the render harness) it falls back
 * to 0 and names are simply the legacy defaults.
 */
#ifndef NX_BUILD_H
#define NX_BUILD_H

#ifndef NX_SALT
#define NX_SALT 0u
#endif

#endif /* NX_BUILD_H */
