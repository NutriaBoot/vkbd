# NutriaBoot virtual keyboard (VirtualKeyboardPkg)

On-screen keyboard DXE driver for touch devices. Not tied to Setup: any UEFI
application (Setup, Boot Menu, UEFI Shell, others) receives its keys.

- Produces `EFI_SIMPLE_TEXT_INPUT_PROTOCOL` and
  `EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL` on its own console input device and
  joins the console splitter: physical keyboards keep working alongside;
  `ReadKeyStroke(Ex)`, `WaitForKey(Ex)`, `Reset`, `SetState`, modifier
  state (Shift, Ctrl, Alt, Caps) and `RegisterKeyNotify` are supported
- Keys: characters, digits, symbols, Shift, Ctrl, Alt, Caps, Enter,
  Backspace, Tab, Esc, arrows, F1-F12 and Delete (Fn layer)
- Layout tables in `VirtualKeyboardDxe/Keymap*.c`; US QWERTY included
- Drawing uses GuiPkg (`GuiSurface*`); implements
  `GUI_INPUT_PANEL_PROTOCOL` (from GuiPkg) so GUI applications can show it,
  share the touch input and keep their drawing out of its area
- Applications that know nothing about it (e.g. UEFI Shell): a launcher
  button opens it, it repaints itself on top while shown and restores the
  screen area when hidden. Limitation: such applications may still draw
  text under the keyboard, which stays hidden until the keyboard is closed
- Follows `PcdGuiRotation` (GuiPkg): the keyboard sits upright at the
  bottom of the rotated screen; `GetRect` and touches stay in GOP
  coordinates as the protocol defines
- `PcdVkStandaloneAfterReadyToBoot` (default TRUE): the keyboard reads the
  touch screen itself (launcher, standalone panel) only from ReadyToBoot on.
  Before that, boot-time touch triggers own the touch screen and firmware
  UIs attach through `GUI_INPUT_PANEL_PROTOCOL` (pointer states are
  consumed when read, so two readers would lose touches)
- PCDs: `PcdVkHeightPercent`, `PcdVkShowLauncher`, `PcdVkLayoutLog` (tests)
- Typed characters are never written to logs
- Not included in PC (TUI) builds

## Tests

`tests/m6_vk.py`: in the UEFI Shell on QEMU (virtio-tablet): launcher,
typing, physical keyboard alongside, Shift, key notification
(`Test/VkTestApp`), Esc, hide and screen restore.

## License

BSD-2-Clause-Patent.
