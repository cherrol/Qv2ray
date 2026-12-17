# Vendored libsemver

This directory contains the C++ library from
[emcrisostomo/semver-utils](https://github.com/emcrisostomo/semver-utils),
release `2.0.0`, commit `6ee489282f82789867d9e6a20f1ff494264c7d54`.
The upstream source files are `src/libsemver/c++/version.{hpp,cpp}` and the
adjacent gettext headers. The project is licensed under GPL-3.0-or-later; see
`COPYING` and the source headers.

Qv2ray compiles the two version files into `qv2ray_baselib` through
`cmake/libsemver.cmake`; it does not run the upstream build system. The
upstream C bindings and CLI are not vendored.

Local corrections carried on top of `2.0.0`:

- The five-string constructor now parses its prerelease argument, so
  prerelease ordering works for versions constructed component-wise.
- Version comparison no longer relies on parsing a deliberately empty
  prerelease component.
- Regression coverage lives in `test/src/components/update/TestSemver.cpp`.
