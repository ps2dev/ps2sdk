# LoadExecPS2 from IOP

This module calls `LoadExecPS2` on the EE from the IOP. The first argument is
the boot filename, and subsequent arguments are also copied.

This module will malfunction in environments where `KERNEL` is not loaded, such
as `SBIOS` and Linux.

## Configurations

There are multiple configurations of this library, allowing the choice of
balancing between size, speed, and features.

*   `execeefromiop` -> The recommended version.

## How to use this module in your program

In order to use this module in your program, use `LoadModule` or \
`LoadModuleBuffer` with arguments.
