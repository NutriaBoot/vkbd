## @file
#  Settings for VirtualKeyboardPkg. Include from a platform DSC after the
#  GuiPkg library mappings.
#
#  Copyright (c) 2026, edk2-virtual-keyboard contributors.
#  SPDX-License-Identifier: BSD-2-Clause-Patent
##

!ifdef SETUP_UI_TEST
!if $(SETUP_UI_TEST) == TRUE
[PcdsFixedAtBuild]
  gVirtualKeyboardPkgTokenSpaceGuid.PcdVkLayoutLog|TRUE
!endif
!endif
