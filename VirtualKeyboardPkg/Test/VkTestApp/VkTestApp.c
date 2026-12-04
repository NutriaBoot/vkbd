/** @file
  VkTestApp - checks console input from any keyboard (physical or on-screen):
  registers a key notification for 'x' on ConIn and echoes received keys.
  Esc ends the program.

  Copyright (c) 2026, edk2-virtual-keyboard contributors.
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Uefi.h>
#include <Protocol/SimpleTextInEx.h>
#include <Library/UefiLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/BaseMemoryLib.h>

STATIC volatile UINTN  mNotified;

STATIC
EFI_STATUS
EFIAPI
OnX (
  IN EFI_KEY_DATA  *Key
  )
{
  mNotified++;
  return EFI_SUCCESS;
}

EFI_STATUS
EFIAPI
VkTestAppMain (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL  *InEx;
  EFI_KEY_DATA                       Want;
  EFI_KEY_DATA                       K;
  VOID                               *Handle;
  UINTN                              Index;
  UINTN                              Seen;
  EFI_STATUS                         Status;

  Status = gBS->HandleProtocol (gST->ConsoleInHandle, &gEfiSimpleTextInputExProtocolGuid, (VOID **)&InEx);
  if (EFI_ERROR (Status)) {
    Print (L"VKTEST no ConIn Ex\n");
    return Status;
  }

  ZeroMem (&Want, sizeof (Want));
  Want.Key.UnicodeChar = L'x';
  Status               = InEx->RegisterKeyNotify (InEx, &Want, OnX, &Handle);
  Print (L"VKTEST ready notify=%r\n", Status);
  Seen = 0;
  for ( ; ;) {
    gBS->WaitForEvent (1, &InEx->WaitForKeyEx, &Index);
    if (EFI_ERROR (InEx->ReadKeyStrokeEx (InEx, &K))) {
      continue;
    }

    if ((K.Key.ScanCode == SCAN_NULL) && (K.Key.UnicodeChar == CHAR_NULL)) {
      continue;
    }

    if (mNotified != Seen) {
      Seen = mNotified;
      Print (L"VKTEST notify x count=%d\n", Seen);
    }

    if (K.Key.ScanCode == SCAN_ESC) {
      break;
    }

    Print (L"VKTEST key char=%04x scan=%04x shift=%08x\n", K.Key.UnicodeChar, K.Key.ScanCode, K.KeyState.KeyShiftState);
  }

  InEx->UnregisterKeyNotify (InEx, Handle);
  Print (L"VKTEST end\n");
  return EFI_SUCCESS;
}
