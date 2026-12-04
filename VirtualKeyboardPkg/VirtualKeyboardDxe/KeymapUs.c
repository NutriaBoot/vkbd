/** @file
  US QWERTY layout for the on-screen keyboard. Every row is 15 key units.

  Copyright (c) 2026, edk2-virtual-keyboard contributors.
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include "Keymap.h"

#define C(n, s)        { VkKeyChar, 4, n, s, SCAN_NULL, NULL }
#define CW(n, s, w)    { VkKeyChar, w, n, s, SCAN_NULL, NULL }
#define SC(sc, l, w)   { VkKeyScan, w, 0, 0, sc, l }
#define CT(ch, l, w)   { VkKeyCtl, w, ch, 0, SCAN_NULL, l }
#define MOD(k, l, w)   { k, w, 0, 0, SCAN_NULL, l }

CONST VK_KEYMAP  gVkKeymap = {
  L"US",
  { 14, 14, 13, 13, 9 },
  {
    {
      C (L'`', L'~'), C (L'1', L'!'), C (L'2', L'@'), C (L'3', L'#'), C (L'4', L'$'), C (L'5', L'%'),
      C (L'6', L'^'), C (L'7', L'&'), C (L'8', L'*'), C (L'9', L'('), C (L'0', L')'), C (L'-', L'_'),
      C (L'=', L'+'), CT (CHAR_BACKSPACE, L"\x232B", 8)
    },
    {
      CT (CHAR_TAB, L"Tab", 6), C (L'q', L'Q'), C (L'w', L'W'), C (L'e', L'E'), C (L'r', L'R'), C (L't', L'T'),
      C (L'y', L'Y'), C (L'u', L'U'), C (L'i', L'I'), C (L'o', L'O'), C (L'p', L'P'), C (L'[', L'{'),
      C (L']', L'}'), CW (L'\\', L'|', 6)
    },
    {
      MOD (VkKeyCaps, L"Caps", 7), C (L'a', L'A'), C (L's', L'S'), C (L'd', L'D'), C (L'f', L'F'), C (L'g', L'G'),
      C (L'h', L'H'), C (L'j', L'J'), C (L'k', L'K'), C (L'l', L'L'), C (L';', L':'), C (L'\'', L'"'),
      CT (CHAR_CARRIAGE_RETURN, L"Enter", 9)
    },
    {
      MOD (VkKeyShift, L"Shift", 9), C (L'z', L'Z'), C (L'x', L'X'), C (L'c', L'C'), C (L'v', L'V'), C (L'b', L'B'),
      C (L'n', L'N'), C (L'm', L'M'), C (L',', L'<'), C (L'.', L'>'), C (L'/', L'?'), SC (SCAN_UP, L"\x2191", 4),
      MOD (VkKeyShift, L"Shift", 7)
    },
    {
      MOD (VkKeyCtrl, L"Ctrl", 6), MOD (VkKeyAlt, L"Alt", 6), MOD (VkKeyFn, L"Fn", 6), CW (L' ', L' ', 22),
      SC (SCAN_LEFT, L"\x2190", 4), SC (SCAN_DOWN, L"\x2193", 4), SC (SCAN_RIGHT, L"\x2192", 4),
      SC (SCAN_ESC, L"Esc", 4), MOD (VkKeyHide, L"\x25BC", 4)
    }
  },
  {
    SC (SCAN_ESC, L"Esc", 4), SC (SCAN_F1, L"F1", 4), SC (SCAN_F2, L"F2", 4), SC (SCAN_F3, L"F3", 4),
    SC (SCAN_F4, L"F4", 4), SC (SCAN_F5, L"F5", 4), SC (SCAN_F6, L"F6", 4), SC (SCAN_F7, L"F7", 4),
    SC (SCAN_F8, L"F8", 4), SC (SCAN_F9, L"F9", 4), SC (SCAN_F10, L"F10", 4), SC (SCAN_F11, L"F11", 4),
    SC (SCAN_F12, L"F12", 4), SC (SCAN_DELETE, L"Del", 8)
  },
  14
};
