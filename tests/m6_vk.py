"""M6 acceptance: VirtualKeyboardDxe as a standard console input device.

On the tablet test platform, in the UEFI Shell (an application that knows
nothing about the keyboard):
- the launcher shows the keyboard; touches type into the Shell
- physical keys keep working at the same time
- Shift produces upper case
- RegisterKeyNotify on ConIn fires for on-screen keys (VkTestApp)
- hiding restores the screen area under the keyboard

Usage: python tests/m6_vk.py <fw dir of the GUI --test platform build (with VkTestApp.efi)>
"""
import re
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
sys.path.insert(0, str(ROOT / "edk2-setup" / "scripts"))
from qemu_harness import Qemu, QemuConfig, find_qemu, make_esp  # noqa: E402

fw = Path(sys.argv[1])
out = Path(__file__).resolve().parent.parent / "out" / "m6"
log = out / "debug.log"
out.mkdir(parents=True, exist_ok=True)
if log.exists():
    log.unlink()


def expect(c, msg):
    if not c:
        raise AssertionError(msg)
    print("  ok:", msg)


def vk_layout():
    keys, cur = None, None
    for ln in log.read_text(encoding="utf-8", errors="replace").splitlines():
        if ln.startswith("VKLAYOUT BEGIN"):
            cur = {}
        elif ln.startswith("VKLAYOUT END"):
            keys = cur
        elif ln.startswith("VKLAYOUT ") and cur is not None:
            m = re.match(r"VKLAYOUT (\d+) (\d+) (\d+) (\d+) (.+)$", ln)
            if m:
                x, y, w, h, lbl = m.groups()
                lbl = re.sub(r"\\u([0-9a-fA-F]{4})", lambda mm: chr(int(mm.group(1), 16)), lbl)
                cur.setdefault(lbl, (int(x) + int(w) // 2, int(y) + int(h) // 2))
    return keys


def tap(q, x, y, hold=0.08):
    ax, ay = int(x * 32767 / 1279), int(y * 32767 / 799)
    ev = [{"type": "abs", "data": {"axis": "x", "value": ax}}, {"type": "abs", "data": {"axis": "y", "value": ay}}]
    q.qmp_cmd("input-send-event", events=ev + [{"type": "btn", "data": {"down": True, "button": "left"}}])
    time.sleep(hold)
    q.qmp_cmd("input-send-event", events=ev + [{"type": "btn", "data": {"down": False, "button": "left"}}])
    time.sleep(0.15)


def type_vk(q, text):
    for ch in text:
        lay = vk_layout()
        key = {" ": "Space", "\r": "Enter"}.get(ch, ch)
        if key not in lay:
            raise KeyError(key)
        tap(q, *lay[key])


esp = make_esp(out / "esp", fw / "Shell.efi", "X64", {"VkTestApp.efi": fw / "VkTestApp.efi"})
cfg = QemuConfig(qemu=find_qemu("X64"), code_fd=fw / "OVMF_CODE.fd", vars_fd=fw / "OVMF_VARS.fd", workdir=out, esp_dir=esp,
                 extra=["-device", "virtio-tablet-pci", "-debugcon", "file:" + str(log), "-global", "isa-debugcon.iobase=0x402"])
with Qemu(cfg) as q:
    q.wait_for("Shell>", timeout=90)
    time.sleep(1.5)
    before = q.screenshot(out / "01-before.png")
    tap(q, 1236, 768)                               # launcher (bottom right)
    t0 = time.time()
    while vk_layout() is None and time.time() - t0 < 10:
        time.sleep(0.2)
    expect(vk_layout() is not None, "launcher shows the keyboard")
    time.sleep(0.5)
    q.screenshot(out / "02-shown.png")

    q.clear()
    type_vk(q, "echo vkok\r")
    expect(q.wait_for("vkok", timeout=10) is not None and "echo vkok" in q.plain(), "on-screen keys type into the Shell")
    q.clear()
    for k in ["e", "c", "h", "o", "spc", "p", "h", "y", "s", "ret"]:
        q.key(k)
        time.sleep(0.05)
    q.wait_for("phys", timeout=10)
    print("  ok: physical keyboard works next to it")
    q.clear()
    type_vk(q, "echo ")
    lay = vk_layout()
    tap(q, *lay["Shift"])
    type_vk(q, "a")
    q.key("b")                                      # mixed: physical key
    type_vk(q, "\r")
    expect(q.wait_for(r"\bAb\b", timeout=10, regex=True) >= 0, "Shift + mixed physical/on-screen input")

    # Key notification through the console splitter.
    q.clear()
    for k in ["f", "s", "0", "shift-semicolon", "backslash", "v", "k", "t", "e", "s", "t", "a", "p", "p", "dot", "e", "f", "i", "ret"]:
        q.key(k)
        time.sleep(0.05)
    q.wait_for("VKTEST ready notify=Success", timeout=15)
    type_vk(q, "x")
    type_vk(q, "y")
    q.wait_for("VKTEST notify x count=1", timeout=10)
    print("  ok: RegisterKeyNotify fires for on-screen keys")
    lay = vk_layout()
    tap(q, *lay["Esc"])
    q.wait_for("VKTEST end", timeout=10)
    print("  ok: on-screen Esc (scan code) delivered")

    # Hide: the screen under the keyboard is restored.
    q.wait_for("Shell>", timeout=10)
    q.key("ret")
    time.sleep(0.3)
    lay = vk_layout()
    shown = q.screenshot(out / "03-before-hide.png")
    tap(q, *lay["▼"])
    time.sleep(0.8)
    after = q.screenshot(out / "04-hidden.png")
    expect("VK hidden" in log.read_text(encoding="utf-8", errors="replace"), "hide key hides the keyboard")
    try:
        from PIL import Image, ImageChops
        a = Image.open(after).convert("RGB")
        top = a.crop((0, 480, 1280, 800))
        dark = sum(1 for p in top.getdata() if sum(p) > 600)
        # The keyboard is light-gray-on-dark; after hiding the area holds Shell
        # text or black, not the key grid.
        expect(dark < 20000, "keyboard area no longer shows the keyboard (%d bright px)" % dark)
    except ImportError:
        print("  (PIL not available: skipped pixel check)")
print("PASS m6_vk")
