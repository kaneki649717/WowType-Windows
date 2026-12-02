#!/usr/bin/env python3
import argparse
import hashlib
import re
import struct
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

SYSTEM_DLLS = {
    "advapi32.dll", "api-ms-win-core-synch-l1-2-0.dll", "avrt.dll", "bcrypt.dll",
    "bcryptprimitives.dll", "combase.dll", "comctl32.dll", "comdlg32.dll", "crypt32.dll",
    "d2d1.dll", "dbghelp.dll", "dwmapi.dll", "dwrite.dll", "gdi32.dll", "imm32.dll", "iphlpapi.dll", "kernel32.dll",
    "msvcrt.dll", "netapi32.dll", "normaliz.dll", "ntdll.dll", "ole32.dll", "oleaut32.dll",
    "powrprof.dll", "propsys.dll", "psapi.dll", "rpcrt4.dll", "secur32.dll", "setupapi.dll",
    "shcore.dll", "shell32.dll", "shlwapi.dll", "ucrtbase.dll", "urlmon.dll", "user32.dll",
    "userenv.dll", "uxtheme.dll", "version.dll", "winhttp.dll", "wininet.dll", "winmm.dll",
    "winspool.drv", "wintrust.dll", "ws2_32.dll", "wtsapi32.dll",
}
COM_EXPORTS = {"DllCanUnloadNow", "DllGetClassObject", "DllRegisterServer", "DllUnregisterServer"}


class PE:
    def __init__(self, path):
        self.path = Path(path)
        self.data = self.path.read_bytes()
        if self.data[:2] != b"MZ":
            raise ValueError("missing MZ")
        pe = self.u32(60)
        if self.take(pe, 4) != b"PE\0\0":
            raise ValueError("missing PE signature")
        self.machine, sections = self.unpack("<HH", pe + 4)
        opt_size, self.flags = self.unpack("<HH", pe + 20)
        opt = pe + 24
        self.magic = self.u16(opt)
        if self.magic != 0x20B:
            raise ValueError("expected PE32+ native 64-bit binary")
        if opt_size < 112:
            raise ValueError("short optional header")
        self.image_base = self.unpack("<Q", opt + 24)[0]
        self.headers = self.u32(opt + 60)
        self.subsystem = self.u16(opt + 68)
        count = self.u32(opt + 108)
        if count > 16 or 112 + count * 8 > opt_size:
            raise ValueError("invalid data directories")
        self.directories = [self.unpack("<II", opt + 112 + n * 8) for n in range(count)]
        self.sections = []
        for n in range(sections):
            s = pe + 24 + opt_size + n * 40
            virtual_size, rva, raw_size, raw = self.unpack("<IIII", s + 8)
            self.take(raw, raw_size)
            self.sections.append((rva, virtual_size, raw, raw_size))

    def take(self, offset, length):
        if offset < 0 or length < 0 or offset > len(self.data) or length > len(self.data) - offset:
            raise ValueError("out-of-bounds PE data")
        return self.data[offset:offset + length]

    def unpack(self, fmt, offset):
        return struct.unpack(fmt, self.take(offset, struct.calcsize(fmt)))

    def u16(self, offset):
        return self.unpack("<H", offset)[0]

    def u32(self, offset):
        return self.unpack("<I", offset)[0]

    def offset(self, rva, length=1):
        if rva < self.headers and rva + length <= self.headers:
            self.take(rva, length)
            return rva
        for base, virtual, raw, size in self.sections:
            if rva >= base and rva - base <= size and length <= size - (rva - base):
                offset = raw + rva - base
                self.take(offset, length)
                return offset
        raise ValueError(f"unmapped RVA {rva:#x}")

    def directory(self, n):
        return self.directories[n] if n < len(self.directories) else (0, 0)

    def string(self, rva):
        out = bytearray()
        for i in range(4096):
            c = self.take(self.offset(rva + i), 1)[0]
            if not c:
                return out.decode("ascii")
            out.append(c)
        raise ValueError("unterminated PE name")

    def imports(self, delayed=False):
        rva, size = self.directory(13 if delayed else 1)
        if not rva and not size:
            return []
        if not rva or not size:
            raise ValueError("inconsistent import directory")
        stride = 32 if delayed else 20
        names = []
        for i in range(min(size // stride, 8192)):
            descriptor = self.unpack("<" + "I" * (stride // 4), self.offset(rva + i * stride, stride))
            if not any(descriptor):
                return sorted(set(names))
            name = descriptor[1 if delayed else 3]
            if delayed and not descriptor[0] & 1:
                name -= self.image_base
            names.append(self.string(name).lower())
        raise ValueError("unterminated import descriptors")

    def exports(self):
        rva, size = self.directory(0)
        if not rva and not size:
            return []
        e = self.offset(rva, 40)
        count, names = self.u32(e + 24), self.u32(e + 32)
        if count > 100000:
            raise ValueError("export count exceeds bound")
        result = [self.string(self.u32(self.offset(names + i * 4, 4))) for i in range(count)]
        if len(result) != len(set(result)):
            raise ValueError("duplicate export name")
        return sorted(result)

    def resources(self):
        rva, size = self.directory(2)
        if not rva and not size:
            return {}
        root = self.offset(rva, size)
        result = {}
        visited = set()

        def resource_bytes(offset, length):
            if offset < 0 or length < 0 or offset + length > size:
                raise ValueError("out-of-bounds resource tree")
            return self.take(root + offset, length)

        def walk(relative, path):
            if relative in visited or len(path) > 3:
                raise ValueError("recursive resource tree")
            visited.add(relative)
            head = resource_bytes(relative, 16)
            named, ids = struct.unpack_from("<HH", head, 12)
            if named + ids > 65535:
                raise ValueError("resource count exceeds bound")
            for n in range(named + ids):
                name, entry = struct.unpack("<II", resource_bytes(relative + 16 + n * 8, 8))
                if name & 0x80000000:
                    pos = name & 0x7FFFFFFF
                    length = struct.unpack("<H", resource_bytes(pos, 2))[0]
                    name = resource_bytes(pos + 2, length * 2).decode("utf-16-le")
                if entry & 0x80000000:
                    walk(entry & 0x7FFFFFFF, path + (name,))
                else:
                    data, length, _, _ = struct.unpack("<IIII", resource_bytes(entry, 16))
                    key = path + (name,)
                    if key in result:
                        raise ValueError("duplicate resource key")
                    result[key] = self.take(self.offset(data, length), length)
            visited.remove(relative)

        walk(0, ())
        return result


def check(path, package_names, allow_bundled, require_settings_manifest):
    pe = PE(path)
    if pe.machine != 0x8664:
        raise ValueError(f"machine is {pe.machine:#x}, expected AMD64")
    expected_dll = path.suffix.lower() == ".dll"
    if bool(pe.flags & 0x2000) != expected_dll:
        raise ValueError("file suffix and DLL characteristic disagree")
    if pe.subsystem not in (2, 3):
        raise ValueError(f"unexpected subsystem {pe.subsystem}")
    imports, delayed = pe.imports(), pe.imports(True)
    unexpected = set(imports + delayed) - SYSTEM_DLLS
    if allow_bundled:
        unexpected -= package_names
    if unexpected:
        raise ValueError("non-system imports: " + ", ".join(sorted(unexpected)))
    exports = pe.exports()
    resources = pe.resources()
    if path.name == "wowtype.dll":
        if set(exports) != COM_EXPORTS:
            raise ValueError("TSF COM exports differ from the four-entry contract")
        versions = [data for key, data in resources.items() if key[0] == 16]
        if not any("WowType 输入法".encode("utf-16-le") in data for data in versions):
            raise ValueError("TSF Unicode version resource is missing or damaged")
        if not any(key[0] == 14 for key in resources):
            raise ValueError("TSF icon group is missing")
    if path.name == "wowtype_core.dll":
        header = Path(__file__).resolve().parents[1] / "core/include/wowtype_core.h"
        declarations = re.sub(r"/\*.*?\*/|//[^\n]*", "", header.read_text(encoding="utf-8"), flags=re.S)
        required = set(re.findall(r"\b(wowtype_[a-zA-Z0-9_]+)\s*\(", declarations))
        learning = {"wowtype_engine_start_learning", "wowtype_engine_save_learning_async",
                    "wowtype_engine_poll_learning", "wowtype_engine_save_learning"}
        if len(required) != 154 or not learning <= required or set(exports) != required:
            missing = ", ".join(sorted(required - set(exports))) or "<none>"
            extra = ", ".join(sorted(set(exports) - required)) or "<none>"
            raise ValueError(f"ABI 1.22 core export contract is incomplete: missing={missing}; extra={extra}")
    if path.name == "wowtype-settings.exe" and require_settings_manifest:
        manifests = [value for key, value in resources.items() if key[0] == 24 and key[1] == 1]
        if not manifests:
            raise ValueError("settings RT_MANIFEST 1 is missing")
        for data in manifests:
            xml = ET.fromstring(data.rstrip(b"\0"))
            dpi = xml.find(".//{http://schemas.microsoft.com/SMI/2016/WindowsSettings}dpiAwareness")
            if dpi is None or dpi.text != "PerMonitorV2,PerMonitor":
                raise ValueError("settings PerMonitorV2 manifest is missing")
            controls = xml.find(".//{urn:schemas-microsoft-com:asm.v1}dependentAssembly/{urn:schemas-microsoft-com:asm.v1}assemblyIdentity")
            if controls is None or controls.get("name") != "Microsoft.Windows.Common-Controls" or controls.get("version") != "6.0.0.0":
                raise ValueError("settings Common Controls v6 manifest is missing")
    print(f"PASS {path} bytes={len(pe.data)} machine=AMD64 subsystem={pe.subsystem} sha256={hashlib.sha256(pe.data).hexdigest()}")
    print(f"  imports={','.join(imports)} delay={','.join(delayed) or '<none>'} exports={len(exports)} resources={len(resources)}")
    return set(imports + delayed)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("paths", nargs="+", type=Path)
    parser.add_argument("--allow-bundled", action="store_true")
    parser.add_argument("--baseline", action="store_true")
    args = parser.parse_args()
    paths = []
    for path in args.paths:
        paths.extend(sorted(p for p in path.rglob("*") if p.is_file() and p.suffix.lower() in (".exe", ".dll")) if path.is_dir() else [path])
    paths = sorted(set(paths))
    if not paths:
        raise ValueError("no Windows PE artifacts found")
    names = {path.name.lower() for path in paths}
    imported = set()
    for path in paths:
        imported |= check(path, names, args.allow_bundled, not args.baseline)
    print(f"PE_GATE_PASS files={len(paths)} imports={','.join(sorted(imported))}")
    print("Static import/resource validation does not execute Windows, COM, WASAPI, TSF or dynamically loaded optional components.")


if __name__ == "__main__":
    try:
        main()
    except (ValueError, OSError, struct.error, ET.ParseError) as error:
        print(f"PE_GATE_FAIL {error}", file=sys.stderr)
        sys.exit(1)
