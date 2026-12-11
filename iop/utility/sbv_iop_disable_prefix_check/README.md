# IOP-side patch for executable device check

This module patches `IsIllegalBootDevice` to always succeed, allowing loading
ELF and IRX files from unlisted devices.

This is a port of `sbv_patch_disable_prefix_check` from `libpatches`.

## Configurations

There are multiple configurations of this library, allowing the choice of
balancing between size, speed, and features.

*   `sbv_iop_disable_prefix_check` -> The recommended version.

## How to use this module in your program

In order to use this module in your program, use `LoadModule` or \
`LoadModuleBuffer` with no arguments.
