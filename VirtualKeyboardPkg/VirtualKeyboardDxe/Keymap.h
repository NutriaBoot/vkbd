/** @file
  Key map description for the on-screen keyboard. One table per layout;
  the active table is selected at build time (KeymapUs.c for US QWERTY).

  Copyright (c) 2026, edk2-virtual-keyboard contributors.
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#ifndef VK_KEYMAP_H_
#define VK_KEYMAP_H_

#include <Uefi.h>

typedef enum {
  VkKeyChar = 0,     ///< printable: Ch / ShiftCh
  VkKeyScan,         ///< scan code key (arrows, F-keys, Esc, Delete)
  VkKeyCtl,          ///< control character (Backspace, Tab, Enter)
  VkKeyShift,
  VkKeyCtrl,
  VkKeyAlt,
  VkKeyCaps,
  VkKeyFn,           ///< switches to the function layer for one key
  VkKeyHide          ///< hides the keyboard
} VK_KEY_KIND;

typedef struct {
  VK_KEY_KIND     Kind;
  UINT8           Width4;    ///< width in quarter key units
  CHAR16          Ch;        ///< VkKeyChar: normal; VkKeyCtl: control char
  CHAR16          ShiftCh;   ///< VkKeyChar: with Shift
  UINT16          Scan;      ///< VkKeyScan
  CONST CHAR16    *Label;    ///< NULL: use Ch
} VK_KEY;

#define VK_ROWS     5
#define VK_MAX_KEY  16

typedef struct {
  CONST CHAR16    *Name;
  UINTN           Count[VK_ROWS];
  VK_KEY          Keys[VK_ROWS][VK_MAX_KEY];      ///< main layer
  VK_KEY          FnRow[VK_MAX_KEY];              ///< replaces row 0 in the Fn layer
  UINTN           FnCount;
} VK_KEYMAP;

extern CONST VK_KEYMAP  gVkKeymap;

#endif
