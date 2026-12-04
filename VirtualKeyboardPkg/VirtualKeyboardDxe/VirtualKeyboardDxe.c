/** @file
  VirtualKeyboardDxe - on-screen keyboard for touch devices.

  Produces EFI_SIMPLE_TEXT_INPUT_PROTOCOL and EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL
  on its own console input device (joined to the console splitter), so every
  UEFI application - Setup, Boot Menu, UEFI Shell, others - receives its keys
  next to a physical keyboard. Also produces GUI_INPUT_PANEL_PROTOCOL:

  - GUI applications attach: they read the touch screen, keep their drawing
    out of the panel area and forward touches inside the panel.
  - Otherwise the keyboard reads the touch screen itself, shows a small
    launcher button while hidden, repaints itself while shown (other
    applications may draw over it) and restores the screen when hidden.

  Typed characters are never logged.

  Copyright (c) 2026, edk2-virtual-keyboard contributors.
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Uefi.h>
#include <Guid/ConsoleInDevice.h>
#include <Protocol/SimpleTextIn.h>
#include <Protocol/SimpleTextInEx.h>
#include <Protocol/AbsolutePointer.h>
#include <Protocol/DevicePath.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>
#include <Library/DebugLib.h>
#include <Library/DevicePathLib.h>
#include <Library/PcdLib.h>
#include <Library/PrintLib.h>
#include <Library/GuiLib.h>
#include "Keymap.h"

#define POLL_MS        20
#define QUEUE_MAX      32
#define MAX_NOTIFY     32
#define LAUNCHER_W     72
#define LAUNCHER_H     48

typedef struct {
  EFI_KEY_DATA               Key;
  EFI_KEY_NOTIFY_FUNCTION    Fn;
  BOOLEAN                    Used;
} NOTIFY_ENTRY;

#pragma pack(1)
typedef struct {
  VENDOR_DEVICE_PATH          Vendor;
  EFI_DEVICE_PATH_PROTOCOL    End;
} VK_DEVICE_PATH;
#pragma pack()

STATIC VK_DEVICE_PATH  mDevicePath = {
  {
    { HARDWARE_DEVICE_PATH, HW_VENDOR_DP, { (UINT8)sizeof (VENDOR_DEVICE_PATH), 0 } },
    { 0x4d9c7a20, 0x63b1, 0x4e58, { 0x9f, 0x0a, 0x1e, 0x87, 0xc2, 0x45, 0xb9, 0x6d } }
  },
  { END_DEVICE_PATH_TYPE, END_ENTIRE_DEVICE_PATH_SUBTYPE, { END_DEVICE_PATH_LENGTH, 0 } }
};

typedef struct {
  // state
  BOOLEAN                          Visible;
  BOOLEAN                          Attached;
  BOOLEAN                          Joined;
  BOOLEAN                          Shift;
  BOOLEAN                          Caps;
  BOOLEAN                          Ctrl;
  BOOLEAN                          Alt;
  BOOLEAN                          Fn;
  INT32                            PressedRow;
  INT32                            PressedKey;
  BOOLEAN                          LauncherDown;
  BOOLEAN                          PtrDown;
  BOOLEAN                          Standalone;   ///< may read the touch screen itself
  UINTN                            Ticks;
  // geometry: ScreenW/H physical (GOP); Panel / Launcher on the rotated
  // (logical) screen, which is what the user sees upright
  INT32                            ScreenW;
  INT32                            ScreenH;
  UINT32                           Rotation;
  GUI_RECT                         Panel;
  GUI_RECT                         Launcher;
  // drawing
  GUI_SCREEN                       Surface;
  EFI_GRAPHICS_OUTPUT_BLT_PIXEL    *Saved;
  EFI_GRAPHICS_OUTPUT_PROTOCOL     *Gop;
  // input
  EFI_KEY_DATA                     Queue[QUEUE_MAX];
  UINTN                            QueueCount;
  NOTIFY_ENTRY                     Notify[MAX_NOTIFY];
} VK;

STATIC VK          mVk;
STATIC EFI_HANDLE  mHandle;
STATIC EFI_EVENT   mPoll;

/** Logical rectangle -> physical GOP rectangle. */
STATIC
GUI_RECT
ToPhys (
  IN GUI_RECT  R
  )
{
  return GuiLogicalToPhysicalRect (mVk.Rotation, mVk.ScreenW, mVk.ScreenH, R);
}

/** Physical point (touch) -> logical point. */
STATIC
VOID
ToLogical (
  IN OUT INT32  *X,
  IN OUT INT32  *Y
  )
{
  INT32  Lx;
  INT32  Ly;

  GuiPhysicalToLogicalPoint (mVk.Rotation, mVk.ScreenW, mVk.ScreenH, *X, *Y, &Lx, &Ly);
  *X = Lx;
  *Y = Ly;
}

//
// ------------------------------------------------------------ geometry
//
STATIC
CONST VK_KEY *
KeyAt (
  IN  UINTN   Row,
  IN  UINTN   Index,
  OUT UINTN   *Count
  )
{
  if ((Row == 0) && mVk.Fn) {
    *Count = gVkKeymap.FnCount;
    return (Index < gVkKeymap.FnCount) ? &gVkKeymap.FnRow[Index] : NULL;
  }

  *Count = gVkKeymap.Count[Row];
  return (Index < gVkKeymap.Count[Row]) ? &gVkKeymap.Keys[Row][Index] : NULL;
}

/** Key rectangle relative to the panel. */
STATIC
GUI_RECT
KeyRect (
  IN UINTN  Row,
  IN UINTN  Index
  )
{
  GUI_RECT      R;
  UINTN         Count;
  UINTN         I;
  INT32         Unit4;
  INT32         X;
  INT32         Pad;
  INT32         RowH;
  CONST VK_KEY  *K;

  Pad   = 6;
  RowH  = (mVk.Panel.H - Pad) / VK_ROWS;
  Unit4 = (mVk.Panel.W - Pad) * 4 / 60;     // 15 units of 4 quarters per row
  X     = Pad;
  for (I = 0; I < Index; I++) {
    K  = KeyAt (Row, I, &Count);
    X += (K != NULL) ? K->Width4 * Unit4 / 4 : 0;
  }

  K   = KeyAt (Row, Index, &Count);
  R.X = X;
  R.Y = Pad + (INT32)Row * RowH;
  R.W = ((K != NULL) ? K->Width4 * Unit4 / 4 : Unit4) - Pad;
  R.H = RowH - Pad;
  return R;
}

STATIC
VOID
UpdateGeometry (
  VOID
  )
{
  INT32  Pct;
  INT32  Lw;
  INT32  Lh;

  if (mVk.Gop == NULL) {
    gBS->LocateProtocol (&gEfiGraphicsOutputProtocolGuid, NULL, (VOID **)&mVk.Gop);
  }

  if (mVk.Gop == NULL) {
    return;
  }

  if ((mVk.ScreenW == (INT32)mVk.Gop->Mode->Info->HorizontalResolution) &&
      (mVk.ScreenH == (INT32)mVk.Gop->Mode->Info->VerticalResolution) && (mVk.Surface.Back != NULL))
  {
    return;
  }

  mVk.ScreenW  = (INT32)mVk.Gop->Mode->Info->HorizontalResolution;
  mVk.ScreenH  = (INT32)mVk.Gop->Mode->Info->VerticalResolution;
  mVk.Rotation = ((PcdGet32 (PcdGuiRotation) % 360) / 90) * 90;
  Lw           = ((mVk.Rotation == 90) || (mVk.Rotation == 270)) ? mVk.ScreenH : mVk.ScreenW;
  Lh           = ((mVk.Rotation == 90) || (mVk.Rotation == 270)) ? mVk.ScreenW : mVk.ScreenH;
  Pct          = (INT32)PcdGet32 (PcdVkHeightPercent);
  mVk.Panel.W  = Lw;
  mVk.Panel.H  = Lh * Pct / 100;
  mVk.Panel.X  = 0;
  mVk.Panel.Y  = Lh - mVk.Panel.H;
  mVk.Launcher.W = LAUNCHER_W;
  mVk.Launcher.H = LAUNCHER_H;
  mVk.Launcher.X = Lw - LAUNCHER_W - 8;
  mVk.Launcher.Y = Lh - LAUNCHER_H - 8;
  if (mVk.Surface.Back != NULL) {
    GuiSurfaceFini (&mVk.Surface);
  }

  if (mVk.Saved != NULL) {
    FreePool (mVk.Saved);
    mVk.Saved = NULL;
  }

  GuiSurfaceInit (&mVk.Surface, mVk.Panel.W, mVk.Panel.H);
  mVk.Surface.Rotation                      = mVk.Rotation;
  mVk.Surface.Theme.Color[GuiColBackground] = GUI_RGB (0x20, 0x20, 0x20);
}

//
// ------------------------------------------------------------ drawing
//
STATIC
VOID
LogLayout (
  VOID
  )
{
  UINTN         Row;
  UINTN         I;
  UINTN         Count;
  CONST VK_KEY  *K;
  GUI_RECT      R;
  CHAR8         Txt[24];
  GUI_RECT      P;

  if (!FixedPcdGetBool (PcdVkLayoutLog)) {
    return;
  }

  // Physical (GOP) coordinates, where touches land.
  P = ToPhys (mVk.Panel);
  DEBUG ((DEBUG_ERROR, "VKLAYOUT BEGIN %d %d %d %d %d\n", P.X, P.Y, P.W, P.H, mVk.Fn));
  for (Row = 0; Row < VK_ROWS; Row++) {
    for (I = 0; ; I++) {
      K = KeyAt (Row, I, &Count);
      if (K == NULL) {
        break;
      }

      R = KeyRect (Row, I);
      if ((K->Label != NULL) && (K->Label[0] > 0x7E)) {
        AsciiSPrint (Txt, sizeof (Txt), "\\u%04x", K->Label[0]);
      } else if (K->Label != NULL) {
        UnicodeStrToAsciiStrS (K->Label, Txt, sizeof (Txt));
      } else if (K->Ch == L' ') {
        AsciiStrCpyS (Txt, sizeof (Txt), "Space");
      } else {
        Txt[0] = (CHAR8)K->Ch;
        Txt[1] = 0;
      }

      R.X += mVk.Panel.X;
      R.Y += mVk.Panel.Y;
      R    = ToPhys (R);
      DEBUG ((DEBUG_ERROR, "VKLAYOUT %d %d %d %d %a\n", R.X, R.Y, R.W, R.H, Txt));
    }
  }

  DEBUG ((DEBUG_ERROR, "VKLAYOUT END\n"));
}

STATIC
VOID
PaintPanel (
  VOID
  )
{
  GUI_SCREEN    *S;
  GUI_RECT      Full;
  GUI_RECT      R;
  UINTN         Row;
  UINTN         I;
  UINTN         Count;
  CONST VK_KEY  *K;
  BOOLEAN       Active;
  GUI_COLOR     Bg;
  CHAR16        Lbl[2];
  CONST CHAR16  *Text;
  INT32         Th;
  INT32         Tw;
  BOOLEAN       Upper;

  S = &mVk.Surface;
  if (S->Back == NULL) {
    return;
  }

  Full.X  = 0;
  Full.Y  = 0;
  Full.W  = S->W;
  Full.H  = S->H;
  S->Clip = Full;
  GuiFillRect (S, Full, GUI_RGB (0x20, 0x20, 0x20));
  Th = GuiTextHeight (GuiFontNormal);
  for (Row = 0; Row < VK_ROWS; Row++) {
    for (I = 0; ; I++) {
      K = KeyAt (Row, I, &Count);
      if (K == NULL) {
        break;
      }

      R      = KeyRect (Row, I);
      Active = (BOOLEAN)(((K->Kind == VkKeyShift) && mVk.Shift) || ((K->Kind == VkKeyCaps) && mVk.Caps) ||
                         ((K->Kind == VkKeyCtrl) && mVk.Ctrl) || ((K->Kind == VkKeyAlt) && mVk.Alt) ||
                         ((K->Kind == VkKeyFn) && mVk.Fn));
      if ((mVk.PressedRow == (INT32)Row) && (mVk.PressedKey == (INT32)I)) {
        Bg = GUI_RGB (0x00, 0x67, 0xC0);
      } else if (Active) {
        Bg = GUI_RGB (0x00, 0x4E, 0x92);
      } else {
        Bg = (K->Kind == VkKeyChar) ? GUI_RGB (0x44, 0x44, 0x44) : GUI_RGB (0x33, 0x33, 0x33);
      }

      GuiFillRoundRect (S, R, 6, Bg);
      if (K->Label != NULL) {
        Text = K->Label;
      } else {
        Upper  = (BOOLEAN)(mVk.Shift != (mVk.Caps && (K->Ch >= L'a') && (K->Ch <= L'z')));
        Lbl[0] = (mVk.Shift || (mVk.Caps && (K->Ch >= L'a') && (K->Ch <= L'z'))) ? K->ShiftCh : K->Ch;
        if (mVk.Shift && mVk.Caps && (K->Ch >= L'a') && (K->Ch <= L'z')) {
          Lbl[0] = K->Ch;
        }

        (VOID)Upper;
        Lbl[1] = 0;
        Text   = Lbl;
      }

      Tw = GuiTextWidth (GuiFontNormal, Text);
      GuiDrawText (S, R.X + (R.W - Tw) / 2, R.Y + (R.H - Th) / 2, R.W - 4, GuiFontNormal, Text, GUI_RGB (0xF0, 0xF0, 0xF0));
    }
  }

  GuiSurfaceBlt (S, mVk.Panel.X, mVk.Panel.Y);
}

STATIC
VOID
PaintLauncher (
  VOID
  )
{
  EFI_GRAPHICS_OUTPUT_BLT_PIXEL  Px[LAUNCHER_W * LAUNCHER_H];
  INT32                          X;
  INT32                          Y;
  INT32                          Lx;
  INT32                          Ly;
  BOOLEAN                        Key;
  GUI_RECT                       P;

  if (mVk.Gop == NULL) {
    return;
  }

  // Dark box with a 3x4 grid of "keys", drawn upright on the rotated screen.
  P = ToPhys (mVk.Launcher);
  for (Y = 0; Y < P.H; Y++) {
    for (X = 0; X < P.W; X++) {
      Lx = X + P.X;
      Ly = Y + P.Y;
      ToLogical (&Lx, &Ly);
      Lx -= mVk.Launcher.X;
      Ly -= mVk.Launcher.Y;
      Key = (BOOLEAN)(((Lx - 10) % 18 < 12) && (Lx >= 10) && (Lx < LAUNCHER_W - 6) && ((Ly - 8) % 12 < 8) && (Ly >= 8) && (Ly < LAUNCHER_H - 6));
      Px[Y * P.W + X].Red      = mVk.LauncherDown ? 0x00 : (Key ? 0xE0 : 0x30);
      Px[Y * P.W + X].Green    = mVk.LauncherDown ? 0x67 : (Key ? 0xE0 : 0x30);
      Px[Y * P.W + X].Blue     = mVk.LauncherDown ? 0xC0 : (Key ? 0xE0 : 0x30);
      Px[Y * P.W + X].Reserved = 0;
    }
  }

  mVk.Gop->Blt (mVk.Gop, Px, EfiBltBufferToVideo, 0, 0, P.X, P.Y, P.W, P.H, 0);
}

//
// ------------------------------------------------------------ show / hide
//
STATIC
EFI_STATUS
EFIAPI
PanelShow (
  IN GUI_INPUT_PANEL_PROTOCOL  *This
  )
{
  UpdateGeometry ();
  if ((mVk.Gop == NULL) || (mVk.Surface.Back == NULL)) {
    return EFI_DEVICE_ERROR;
  }

  if (!mVk.Visible) {
    // Save what is under the panel to restore it when hidden.
    GUI_RECT  P = ToPhys (mVk.Panel);
    mVk.Saved = AllocatePool ((UINTN)P.W * P.H * sizeof (EFI_GRAPHICS_OUTPUT_BLT_PIXEL));
    if (mVk.Saved != NULL) {
      mVk.Gop->Blt (mVk.Gop, mVk.Saved, EfiBltVideoToBltBuffer, P.X, P.Y, 0, 0, P.W, P.H, 0);
    }
  }

  mVk.Visible    = TRUE;
  mVk.PressedRow = -1;
  mVk.PressedKey = -1;
  PaintPanel ();
  LogLayout ();
  DEBUG ((DEBUG_ERROR, "VK shown\n"));
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
PanelHide (
  IN GUI_INPUT_PANEL_PROTOCOL  *This
  )
{
  if (!mVk.Visible) {
    return EFI_SUCCESS;
  }

  mVk.Visible = FALSE;
  if ((mVk.Saved != NULL) && (mVk.Gop != NULL)) {
    GUI_RECT  P = ToPhys (mVk.Panel);
    mVk.Gop->Blt (mVk.Gop, mVk.Saved, EfiBltBufferToVideo, 0, 0, P.X, P.Y, P.W, P.H, 0);
  }

  if (mVk.Saved != NULL) {
    FreePool (mVk.Saved);
    mVk.Saved = NULL;
  }

  DEBUG ((DEBUG_ERROR, "VK hidden\n"));
  return EFI_SUCCESS;
}

STATIC
BOOLEAN
EFIAPI
PanelIsVisible (
  IN GUI_INPUT_PANEL_PROTOCOL  *This
  )
{
  return mVk.Visible;
}

STATIC
EFI_STATUS
EFIAPI
PanelGetRect (
  IN  GUI_INPUT_PANEL_PROTOCOL  *This,
  OUT GUI_RECT                  *Rect
  )
{
  UpdateGeometry ();
  *Rect = ToPhys (mVk.Panel);       // physical, as the protocol defines
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
PanelAttach (
  IN GUI_INPUT_PANEL_PROTOCOL  *This,
  IN BOOLEAN                   AppDrivesInput
  )
{
  mVk.Attached = AppDrivesInput;
  mVk.PtrDown  = FALSE;
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
PanelRedraw (
  IN GUI_INPUT_PANEL_PROTOCOL  *This
  )
{
  if (mVk.Visible) {
    PaintPanel ();
  }

  return EFI_SUCCESS;
}

//
// ------------------------------------------------------------ key output
//
STATIC
VOID
Emit (
  IN UINT16  Scan,
  IN CHAR16  Ch
  )
{
  EFI_KEY_DATA  K;
  UINTN         I;

  ZeroMem (&K, sizeof (K));
  K.Key.ScanCode               = Scan;
  K.Key.UnicodeChar            = Ch;
  K.KeyState.KeyShiftState     = EFI_SHIFT_STATE_VALID;
  K.KeyState.KeyToggleState    = EFI_TOGGLE_STATE_VALID | (mVk.Caps ? EFI_CAPS_LOCK_ACTIVE : 0);
  if (mVk.Shift) {
    K.KeyState.KeyShiftState |= EFI_LEFT_SHIFT_PRESSED;
  }

  if (mVk.Ctrl) {
    K.KeyState.KeyShiftState |= EFI_LEFT_CONTROL_PRESSED;
    if (((Ch | 0x20) >= L'a') && ((Ch | 0x20) <= L'z')) {
      K.Key.UnicodeChar = (CHAR16)((Ch | 0x20) - L'a' + 1);    // control character
    }
  }

  if (mVk.Alt) {
    K.KeyState.KeyShiftState |= EFI_LEFT_ALT_PRESSED;
  }

  if (mVk.QueueCount < QUEUE_MAX) {
    mVk.Queue[mVk.QueueCount++] = K;
  }

  for (I = 0; I < MAX_NOTIFY; I++) {
    if (mVk.Notify[I].Used &&
        (mVk.Notify[I].Key.Key.ScanCode == K.Key.ScanCode) && (mVk.Notify[I].Key.Key.UnicodeChar == K.Key.UnicodeChar))
    {
      mVk.Notify[I].Fn (&K);
    }
  }

  if (FixedPcdGetBool (PcdVkLayoutLog)) {
    DEBUG ((DEBUG_ERROR, "VK key\n"));    // never the character itself
  }
}

STATIC
VOID
PressKey (
  IN CONST VK_KEY  *K
  )
{
  CHAR16  Ch;

  switch (K->Kind) {
    case VkKeyShift:
      mVk.Shift = (BOOLEAN) !mVk.Shift;
      return;
    case VkKeyCaps:
      mVk.Caps = (BOOLEAN) !mVk.Caps;
      return;
    case VkKeyCtrl:
      mVk.Ctrl = (BOOLEAN) !mVk.Ctrl;
      return;
    case VkKeyAlt:
      mVk.Alt = (BOOLEAN) !mVk.Alt;
      return;
    case VkKeyFn:
      mVk.Fn = (BOOLEAN) !mVk.Fn;
      LogLayout ();
      return;
    case VkKeyHide:
      PanelHide (NULL);
      return;
    case VkKeyScan:
      Emit (K->Scan, CHAR_NULL);
      break;
    case VkKeyCtl:
      Emit (SCAN_NULL, K->Ch);
      break;
    default:
      Ch = K->Ch;
      if ((Ch >= L'a') && (Ch <= L'z')) {
        Ch = (mVk.Shift != mVk.Caps) ? K->ShiftCh : K->Ch;
      } else if (mVk.Shift) {
        Ch = K->ShiftCh;
      }

      Emit (SCAN_NULL, Ch);
      break;
  }

  // One-shot modifiers apply to a single key.
  mVk.Shift = FALSE;
  mVk.Ctrl  = FALSE;
  mVk.Alt   = FALSE;
  if (mVk.Fn) {
    mVk.Fn = FALSE;
    LogLayout ();
  }
}

STATIC
BOOLEAN
HitKey (
  IN  INT32  X,
  IN  INT32  Y,
  OUT INT32  *Row,
  OUT INT32  *Index
  )
{
  UINTN         R;
  UINTN         I;
  UINTN         Count;
  GUI_RECT      Rc;
  CONST VK_KEY  *K;

  X -= mVk.Panel.X;
  Y -= mVk.Panel.Y;
  for (R = 0; R < VK_ROWS; R++) {
    for (I = 0; ; I++) {
      K = KeyAt (R, I, &Count);
      if (K == NULL) {
        break;
      }

      Rc = KeyRect (R, I);
      if ((X >= Rc.X - 3) && (X < Rc.X + Rc.W + 3) && (Y >= Rc.Y - 3) && (Y < Rc.Y + Rc.H + 3)) {
        *Row   = (INT32)R;
        *Index = (INT32)I;
        return TRUE;
      }
    }
  }

  return FALSE;
}

STATIC
EFI_STATUS
EFIAPI
PanelPointerEvent (
  IN GUI_INPUT_PANEL_PROTOCOL  *This,
  IN INT32                     X,
  IN INT32                     Y,
  IN BOOLEAN                   Down
  )
{
  INT32         Row;
  INT32         Index;
  UINTN         Count;
  CONST VK_KEY  *K;

  if (!mVk.Visible) {
    return EFI_NOT_READY;
  }

  ToLogical (&X, &Y);
  if (Down && !mVk.PtrDown) {
    if (HitKey (X, Y, &Row, &Index)) {
      mVk.PressedRow = Row;
      mVk.PressedKey = Index;
      PaintPanel ();
    }
  } else if (!Down && mVk.PtrDown) {
    if ((mVk.PressedRow >= 0) && HitKey (X, Y, &Row, &Index) && (Row == mVk.PressedRow) && (Index == mVk.PressedKey)) {
      K              = KeyAt ((UINTN)Row, (UINTN)Index, &Count);
      mVk.PressedRow = -1;
      mVk.PressedKey = -1;
      if (K != NULL) {
        PressKey (K);
      }
    } else {
      mVk.PressedRow = -1;
      mVk.PressedKey = -1;
    }

    if (mVk.Visible) {
      PaintPanel ();
    }
  }

  mVk.PtrDown = Down;
  return EFI_SUCCESS;
}

STATIC GUI_INPUT_PANEL_PROTOCOL  mPanel = {
  1,
  PanelShow,
  PanelHide,
  PanelIsVisible,
  PanelGetRect,
  PanelAttach,
  PanelPointerEvent,
  PanelRedraw
};

//
// ------------------------------------------------------------ standalone mode
//
STATIC
BOOLEAN
InLauncher (
  IN INT32  X,
  IN INT32  Y
  )
{
  ToLogical (&X, &Y);
  return (BOOLEAN)(X >= mVk.Launcher.X && Y >= mVk.Launcher.Y && X < mVk.Launcher.X + mVk.Launcher.W && Y < mVk.Launcher.Y + mVk.Launcher.H);
}

//
STATIC
VOID
EFIAPI
Poll (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  EFI_ABSOLUTE_POINTER_PROTOCOL  *Ap;
  EFI_ABSOLUTE_POINTER_STATE     St;
  EFI_ABSOLUTE_POINTER_MODE      *M;
  INT32                          X;
  INT32                          Y;
  BOOLEAN                        Down;

  mVk.Ticks++;
  if (!mVk.Joined && (gST != NULL) && (gST->ConsoleInHandle != NULL)) {
    mVk.Joined = (BOOLEAN) !EFI_ERROR (gBS->ConnectController (mHandle, NULL, NULL, FALSE));
  }

  if (mVk.Attached || !mVk.Standalone || (gST == NULL) || (gST->ConsoleInHandle == NULL)) {
    return;
  }

  UpdateGeometry ();
  if (mVk.Gop == NULL) {
    return;
  }

  // Keep the keyboard / launcher on top of applications that draw over it.
  if (mVk.Visible && ((mVk.Ticks % 15) == 0)) {
    PaintPanel ();
  } else if (!mVk.Visible && PcdGetBool (PcdVkShowLauncher) && ((mVk.Ticks % 25) == 0)) {
    PaintLauncher ();
  }

  if (EFI_ERROR (gBS->HandleProtocol (gST->ConsoleInHandle, &gEfiAbsolutePointerProtocolGuid, (VOID **)&Ap)) ||
      EFI_ERROR (Ap->GetState (Ap, &St)))
  {
    return;
  }

  M    = Ap->Mode;
  X    = (M->AbsoluteMaxX > M->AbsoluteMinX) ? (INT32)DivU64x64Remainder (MultU64x32 (St.CurrentX - M->AbsoluteMinX, (UINT32)mVk.ScreenW), M->AbsoluteMaxX - M->AbsoluteMinX + 1, NULL) : 0;
  Y    = (M->AbsoluteMaxY > M->AbsoluteMinY) ? (INT32)DivU64x64Remainder (MultU64x32 (St.CurrentY - M->AbsoluteMinY, (UINT32)mVk.ScreenH), M->AbsoluteMaxY - M->AbsoluteMinY + 1, NULL) : 0;
  Down = (BOOLEAN)((St.ActiveButtons & EFI_ABSP_TouchActive) != 0);
  if (mVk.Visible) {
    PanelPointerEvent (&mPanel, X, Y, Down);
    return;
  }

  if (!PcdGetBool (PcdVkShowLauncher)) {
    return;
  }

  // Launcher: tap toggles the keyboard.
  if (Down && !mVk.PtrDown && InLauncher (X, Y)) {
    mVk.LauncherDown = TRUE;
    PaintLauncher ();
  } else if (!Down && mVk.PtrDown && mVk.LauncherDown) {
    mVk.LauncherDown = FALSE;
    if (InLauncher (X, Y)) {
      PanelShow (&mPanel);
    } else {
      PaintLauncher ();
    }
  }

  mVk.PtrDown = Down;
}

//
// ------------------------------------------------------------ text input
//
STATIC
EFI_STATUS
Pop (
  OUT EFI_KEY_DATA  *Key
  )
{
  EFI_TPL  Old;

  Old = gBS->RaiseTPL (TPL_NOTIFY);
  if (mVk.QueueCount == 0) {
    gBS->RestoreTPL (Old);
    return EFI_NOT_READY;
  }

  *Key = mVk.Queue[0];
  CopyMem (&mVk.Queue[0], &mVk.Queue[1], (--mVk.QueueCount) * sizeof (EFI_KEY_DATA));
  gBS->RestoreTPL (Old);
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
ResetEx (
  IN EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL  *This,
  IN BOOLEAN                            Ext
  )
{
  mVk.QueueCount = 0;
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
ReadEx (
  IN  EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL  *This,
  OUT EFI_KEY_DATA                       *Key
  )
{
  if (Key == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  return Pop (Key);
}

STATIC
EFI_STATUS
EFIAPI
SetState (
  IN EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL  *This,
  IN EFI_KEY_TOGGLE_STATE               *State
  )
{
  if (State == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  if ((*State & EFI_TOGGLE_STATE_VALID) != 0) {
    mVk.Caps = (BOOLEAN)((*State & EFI_CAPS_LOCK_ACTIVE) != 0);
  }

  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
RegisterNotify (
  IN  EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL  *This,
  IN  EFI_KEY_DATA                       *KeyData,
  IN  EFI_KEY_NOTIFY_FUNCTION            Fn,
  OUT VOID                               **Handle
  )
{
  UINTN  I;

  if ((KeyData == NULL) || (Fn == NULL) || (Handle == NULL)) {
    return EFI_INVALID_PARAMETER;
  }

  for (I = 0; I < MAX_NOTIFY; I++) {
    if (mVk.Notify[I].Used && (mVk.Notify[I].Fn == Fn) &&
        (mVk.Notify[I].Key.Key.ScanCode == KeyData->Key.ScanCode) && (mVk.Notify[I].Key.Key.UnicodeChar == KeyData->Key.UnicodeChar))
    {
      *Handle = &mVk.Notify[I];
      return EFI_SUCCESS;
    }
  }

  for (I = 0; I < MAX_NOTIFY; I++) {
    if (!mVk.Notify[I].Used) {
      mVk.Notify[I].Used = TRUE;
      mVk.Notify[I].Key  = *KeyData;
      mVk.Notify[I].Fn   = Fn;
      *Handle            = &mVk.Notify[I];
      return EFI_SUCCESS;
    }
  }

  return EFI_OUT_OF_RESOURCES;
}

STATIC
EFI_STATUS
EFIAPI
UnregisterNotify (
  IN EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL  *This,
  IN VOID                               *Handle
  )
{
  NOTIFY_ENTRY  *N;

  N = (NOTIFY_ENTRY *)Handle;
  if ((N < &mVk.Notify[0]) || (N >= &mVk.Notify[MAX_NOTIFY]) || !N->Used) {
    return EFI_INVALID_PARAMETER;
  }

  N->Used = FALSE;
  return EFI_SUCCESS;
}

STATIC
VOID
EFIAPI
WaitForKey (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  if (mVk.QueueCount > 0) {
    gBS->SignalEvent (Event);
  }
}

STATIC
EFI_STATUS
EFIAPI
Reset (
  IN EFI_SIMPLE_TEXT_INPUT_PROTOCOL  *This,
  IN BOOLEAN                         Ext
  )
{
  mVk.QueueCount = 0;
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
Read (
  IN  EFI_SIMPLE_TEXT_INPUT_PROTOCOL  *This,
  OUT EFI_INPUT_KEY                   *Key
  )
{
  EFI_KEY_DATA  K;
  EFI_STATUS    Status;

  if (Key == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  Status = Pop (&K);
  if (!EFI_ERROR (Status)) {
    *Key = K.Key;
  }

  return Status;
}

STATIC EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL  mInEx = { ResetEx, ReadEx, NULL, SetState, RegisterNotify, UnregisterNotify };
STATIC EFI_SIMPLE_TEXT_INPUT_PROTOCOL     mIn   = { Reset, Read, NULL };

STATIC
VOID
EFIAPI
OnReadyToBoot (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  mVk.Standalone = TRUE;
}

EFI_STATUS
EFIAPI
VirtualKeyboardDxeEntry (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_STATUS  Status;

  EFI_EVENT   ReadyToBoot;

  mVk.PressedRow = -1;
  mVk.PressedKey = -1;
  mVk.Standalone = (BOOLEAN) !PcdGetBool (PcdVkStandaloneAfterReadyToBoot);
  if (!mVk.Standalone) {
    EfiCreateEventReadyToBootEx (TPL_CALLBACK, OnReadyToBoot, NULL, &ReadyToBoot);
  }

  Status = gBS->CreateEvent (EVT_NOTIFY_WAIT, TPL_NOTIFY, WaitForKey, NULL, &mInEx.WaitForKeyEx);
  if (!EFI_ERROR (Status)) {
    Status = gBS->CreateEvent (EVT_NOTIFY_WAIT, TPL_NOTIFY, WaitForKey, NULL, &mIn.WaitForKey);
  }

  if (!EFI_ERROR (Status)) {
    Status = gBS->CreateEvent (EVT_TIMER | EVT_NOTIFY_SIGNAL, TPL_CALLBACK, Poll, NULL, &mPoll);
  }

  if (EFI_ERROR (Status)) {
    return Status;
  }

  gBS->SetTimer (mPoll, TimerPeriodic, POLL_MS * 10000);
  mHandle = NULL;
  return gBS->InstallMultipleProtocolInterfaces (
                &mHandle,
                &gEfiDevicePathProtocolGuid,
                &mDevicePath,
                &gEfiSimpleTextInputExProtocolGuid,
                &mInEx,
                &gEfiSimpleTextInProtocolGuid,
                &mIn,
                &gGuiInputPanelProtocolGuid,
                &mPanel,
                &gEfiConsoleInDeviceGuid,
                NULL,
                NULL
                );
}
