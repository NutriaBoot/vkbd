# NutriaBoot virtual keyboard

<img src="docs/images/logo.svg" width="96" alt="NutriaBoot logo">

VirtualKeyboardPkg is an on-screen keyboard for UEFI on touch devices. It is
a DXE driver that installs its own console input device, so every UEFI
application receives its keys: the setup utility, the boot menu, the UEFI
Shell and others. Physical keyboards keep working at the same time.
[NutriaBoot Setup](https://github.com/NutriaBoot/setup) adds it to its
tablet build; PC builds do not include it.

## Screenshots

The keyboard under the UEFI Shell.

![On-screen keyboard](docs/images/keyboard.png)

## Overview

The driver produces `EFI_SIMPLE_TEXT_INPUT_PROTOCOL` and
`EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL`, including modifier state (Shift, Ctrl,
Alt, Caps Lock), `SetState` and `RegisterKeyNotify`. The keyboard has
letters, digits, symbols, Enter, Backspace, Tab, Esc, arrow keys, Delete and
F1 to F12. Key layouts are tables in `VirtualKeyboardDxe/Keymap*.c`; a US
QWERTY layout is included.

Drawing uses [NutriaBoot GUI](https://github.com/NutriaBoot/gui) (GuiPkg).
Applications built on GuiPkg control the keyboard through
`GUI_INPUT_PANEL_PROTOCOL`. For other applications, such as the UEFI Shell, a
small launcher button opens the keyboard; the driver draws over the
application and restores the screen when the keyboard is closed. Such an
application may still draw text under the keyboard; that text is visible
again once the keyboard is closed.

The keyboard follows the screen rotation of GuiPkg (`PcdGuiRotation`) and
stays at the bottom of the rotated screen.

Before ReadyToBoot, the driver does not read the touch screen by itself
(`PcdVkStandaloneAfterReadyToBoot`), because boot-time touch triggers need
it and a touch can only be read once. Firmware applications that use the
keyboard during that time attach through `GUI_INPUT_PANEL_PROTOCOL`.

Other settings: `PcdVkHeightPercent`, `PcdVkShowLauncher`. Typed characters
are never written to the debug log.

## Building

VirtualKeyboardPkg builds with the scripts of NutriaBoot Setup. With the
`edk2-setup` and `edk2-gui` checkouts next to this one (see the setup
README):

    ../edk2-setup/scripts/build.sh VirtualKeyboardPkg/VirtualKeyboardPkg.dsc X64 DEBUG

Platforms include it with `VirtualKeyboardPkg/VirtualKeyboardPkgLibs.dsc.inc`
and `VirtualKeyboardDxe/VirtualKeyboardDxe.inf`.

## Testing

`tests/m6_vk.py` loads the driver in the UEFI Shell on QEMU (virtio-tablet)
and checks the launcher, typing, a physical keyboard at the same time, Shift,
key notification (`VirtualKeyboardPkg/Test/VkTestApp`), Esc, hiding and
screen restore. It uses the QEMU harness in `edk2-setup/scripts`.

## License

BSD-2-Clause-Patent. See [License.txt](License.txt).
