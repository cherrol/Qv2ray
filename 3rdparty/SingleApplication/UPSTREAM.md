# Vendored SingleApplication

This directory contains the minimal source set Qv2ray builds against from
[itay-grudev/SingleApplication](https://github.com/itay-grudev/SingleApplication),
tag `v3.5.6`, commit
`a218603d76a55dddb65b84f2b49ecaa8efc074ea` (MIT; see `LICENSE`).

The sources are vendored rather than consumed from a mutable submodule so the
project version stays traceable and local fixes can be reviewed with Qv2ray.
Only the library sources, root build metadata, README and changelog are kept;
examples and repository automation are omitted.

Local corrections:

- `CMakeLists.txt` declares version `3.5.6`, matching the upstream release tag,
  instead of the prematurely bumped `3.6.0`.
- The top `CHANGELOG.md` section is labeled `Unreleased` rather than `3.6.0`
  for the same reason.

Qv2ray builds `singleapplication.cpp` and `singleapplication_p.cpp` through
`cmake/singleapplication.cmake`; the root `SingleApplication` forwarding header
is used by `src/ui/Qv2rayPlatformApplication.hpp`.
