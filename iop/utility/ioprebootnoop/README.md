# Fake IOP reboot enabler

This module overwrites the IOP reboot handler and will consume the reboot
packets when inside of `EELOAD` (called as part of `LoadExecPS2`, `ExecOSD`, or
`KExit`), allowing loading of executables stored in devices not in `EELOADCNF`.

Currently, this module will not behave correctly in environments where
`rom0:EELOADCNF` is not available.

## Configurations

There are multiple configurations of this library, allowing the choice of
balancing between size, speed, and features.

*   `ioprebootnoop` -> The recommended version.

## How to use this module in your program

In order to use this module in your program, use `LoadModule` or \
`LoadModuleBuffer` with no arguments.
