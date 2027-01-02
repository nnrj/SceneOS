#!/usr/bin/env python3
"""SceneOS build orchestration.

This tool deliberately avoids system-wide changes. Downloads and generated
files are confined to .scene-sdk/ and build/ under the repository root.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import time
import urllib.request
import zipfile

if __package__:
    from . import newc
    from . import (abi_check, audio_check, console_check, data_disk, desktop_check, link_check, virgl_display,
                   network_check, package as scene_package, package_check, pci_check, qemu_monitor, text_assets, toolchain_check)
else:
    import abi_check, audio_check, console_check, data_disk, desktop_check, link_check, network_check, newc, virgl_display
    import package as scene_package, package_check, pci_check, qemu_monitor, text_assets, toolchain_check


ROOT = Path(__file__).resolve().parent.parent
BUILD_ROOT = ROOT / "build"
SDK_ROOT = ROOT / ".scene-sdk"
LOCK_FILE = ROOT / "tools" / "toolchain.lock.json"

HOST_TOOLS = {
    "cmake": ("SCENEOS_CMAKE", ("cmake", "cmake.exe")),
    "ninja": ("SCENEOS_NINJA", ("ninja", "ninja.exe")),
    "clang": ("SCENEOS_CLANG", ("clang", "clang.exe")),
    "lld": ("SCENEOS_LLD", ("ld.lld", "ld.lld.exe")),
    "nasm": ("SCENEOS_NASM", ("nasm", "nasm.exe")),
    "xorriso": ("SCENEOS_XORRISO", ("xorriso", "xorriso.exe")),
    "oscdimg": ("SCENEOS_OSCDIMG", ("oscdimg", "oscdimg.exe")),
    "qemu": (
        "SCENEOS_QEMU",
        ("qemu-system-x86_64", "qemu-system-x86_64.exe"),
    ),
    "bochs": ("SCENEOS_BOCHS", ("bochs", "bochs.exe")),
}

WINDOWS_TOOL_HINTS = {
    "cmake": (Path("C:/Program Files/CMake/bin/cmake.exe"),),
    "clang": (Path("C:/Program Files/LLVM/bin/clang.exe"),),
    "lld": (Path("C:/Program Files/LLVM/bin/ld.lld.exe"),),
    "qemu": (Path("C:/Program Files/qemu/qemu-system-x86_64.exe"),),
    "oscdimg": (
        Path(
            "C:/Program Files (x86)/Windows Kits/10/"
            "Assessment and Deployment Kit/Deployment Tools/"
            "amd64/Oscdimg/oscdimg.exe"
        ),
        Path(
            "C:/Program Files (x86)/Windows Kits/10/"
            "Assessment and Deployment Kit/Deployment Tools/"
            "x86/Oscdimg/oscdimg.exe"
        ),
    ),
}


class SceneCtlError(RuntimeError):
    pass


def load_lock() -> dict:
    with LOCK_FILE.open("r", encoding="utf-8") as stream:
        return json.load(stream)


def find_tool(name: str) -> str | None:
    environment_name, candidates = HOST_TOOLS[name]
    configured = os.environ.get(environment_name)
    if configured:
        path = Path(configured).expanduser().resolve()
        if path.is_file():
            return str(path)

    for candidate in candidates:
        result = shutil.which(candidate)
        if result:
            return result

    if os.name == "nt":
        local_app_data = os.environ.get("LOCALAPPDATA")
        if local_app_data:
            winget_link = Path(local_app_data) / "Microsoft/WinGet/Links"
            for candidate in candidates:
                path = winget_link / candidate
                if path.is_file():
                    return str(path.resolve())
        for path in WINDOWS_TOOL_HINTS.get(name, ()):
            if path.is_file():
                return str(path.resolve())
    return None


def run(
    command: list[str],
    *,
    cwd: Path = ROOT,
    environment: dict[str, str] | None = None,
) -> None:
    print("+", " ".join(command))
    completed = subprocess.run(
        command,
        cwd=cwd,
        check=False,
        env=environment,
    )
    if completed.returncode != 0:
        raise SceneCtlError(
            f"command failed with exit code {completed.returncode}: {command[0]}"
        )


def version_line(executable: str) -> str:
    for argument in ("--version", "-version"):
        try:
            completed = subprocess.run(
                [executable, argument],
                check=False,
                capture_output=True,
                text=True,
                timeout=5,
            )
        except (OSError, subprocess.TimeoutExpired):
            continue
        output = (completed.stdout or completed.stderr).strip()
        if output:
            return output.splitlines()[0]
    return "version unavailable"


def command_doctor(_: argparse.Namespace) -> None:
    required = ("cmake", "ninja", "clang", "lld", "nasm", "qemu")
    image_tools = ("xorriso",)
    optional = ("bochs",) + image_tools
    missing: list[str] = []

    print("SceneOS host tool diagnosis")
    print(f"Repository: {ROOT}")
    print(f"Python: {sys.executable} ({sys.version.split()[0]})")

    for name in required + optional:
        executable = find_tool(name)
        status = "required" if name in required else "optional"
        if executable:
            print(f"[ok]      {name:8} {executable}")
            print(f"          {version_line(executable)}")
        else:
            print(f"[missing] {name:8} ({status})")
            if name in required:
                missing.append(name)

    if not any(find_tool(name) for name in image_tools):
        expected = " or ".join(image_tools)
        if os.name == "nt":
            print(
                f"[optional] image tool ({expected}); "
                "QEMU UEFI directory media remains available"
            )
        else:
            print(f"[missing] image tool ({expected})")
            missing.append(expected)

    if os.name == "nt" and find_tool("oscdimg") is not None:
        print(
            "[ignored] oscdimg  installed, but its executable restricts use "
            "to Microsoft-authorized content"
        )

    lock = load_lock()
    version = lock["limine_binary"]["version"]
    limine_root = SDK_ROOT / "limine" / version
    if (limine_root / ".sceneos-install.json").is_file():
        print(f"[ok]      limine   {limine_root}")
    else:
        print("[missing] limine   run bootstrap.ps1 or ./bootstrap.sh")
        missing.append("limine")

    if missing:
        raise SceneCtlError("missing required tools: " + ", ".join(missing))


def confirm_download(yes: bool, version: str, size: int) -> bool:
    print("Bootstrap plan:")
    print(f"  Download Limine {version} ({size} bytes)")
    print(f"  Install only under: {SDK_ROOT}")
    print("  No administrator access or global configuration changes.")

    if yes:
        return True
    if not sys.stdin.isatty():
        return False
    answer = input("Continue? [y/N] ").strip().lower()
    return answer in ("y", "yes")


def sha256_file(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        while block := stream.read(1024 * 1024):
            digest.update(block)
    return digest.hexdigest()


def safe_extract(archive: Path, destination: Path) -> None:
    destination_resolved = destination.resolve()
    with zipfile.ZipFile(archive) as package:
        for member in package.infolist():
            output = (destination / member.filename).resolve()
            if not output.is_relative_to(destination_resolved):
                raise SceneCtlError(f"unsafe archive member: {member.filename}")
        package.extractall(destination)


def command_bootstrap(arguments: argparse.Namespace) -> None:
    lock = load_lock()["limine_binary"]
    version = lock["version"]
    target = SDK_ROOT / "limine" / version
    marker = target / ".sceneos-install.json"
    if marker.is_file():
        print(f"Limine {version} is already present at {target}")
        return
    if target.exists():
        raise SceneCtlError(
            f"incomplete bootstrap target exists; inspect and remove it: {target}"
        )

    if not confirm_download(arguments.yes, version, int(lock["size"])):
        raise SceneCtlError("bootstrap cancelled; no files were changed")

    downloads = SDK_ROOT / "downloads"
    downloads.mkdir(parents=True, exist_ok=True)
    archive = downloads / f"limine-binary-{version}.zip"
    partial = archive.with_suffix(".zip.part")

    request = urllib.request.Request(
        lock["url"],
        headers={"User-Agent": "SceneOS-bootstrap/1"},
    )
    print(f"Downloading {lock['url']}")
    with urllib.request.urlopen(request, timeout=60) as response:
        with partial.open("wb") as stream:
            shutil.copyfileobj(response, stream)

    actual_size = partial.stat().st_size
    actual_hash = sha256_file(partial)
    if actual_size != int(lock["size"]) or actual_hash != lock["sha256"]:
        partial.unlink(missing_ok=True)
        raise SceneCtlError(
            "download verification failed; partial archive was removed"
        )
    partial.replace(archive)

    extraction = SDK_ROOT / "extract" / f"limine-{version}"
    if extraction.exists():
        if not extraction.resolve().is_relative_to(SDK_ROOT.resolve()):
            raise SceneCtlError("refusing to clean an extraction path outside .scene-sdk")
        shutil.rmtree(extraction)
    extraction.mkdir(parents=True)
    safe_extract(archive, extraction)

    candidates = list(extraction.rglob("limine-bios.sys"))
    if len(candidates) != 1:
        raise SceneCtlError("unexpected Limine archive layout")
    package_root = candidates[0].parent
    target.parent.mkdir(parents=True, exist_ok=True)
    installing = target.with_name(target.name + ".installing")
    if installing.exists():
        if not installing.resolve().is_relative_to(SDK_ROOT.resolve()):
            raise SceneCtlError("refusing to clean a path outside .scene-sdk")
        shutil.rmtree(installing)
    shutil.copytree(package_root, installing)
    (installing / ".sceneos-install.json").write_text(
        json.dumps(
            {
                "component": "limine-binary",
                "version": version,
                "archive_sha256": lock["sha256"],
            },
            indent=2,
        )
        + "\n",
        encoding="utf-8",
    )
    installing.rename(target)
    shutil.rmtree(extraction)
    print(f"Installed Limine {version} at {target}")
    print("Run `python tools/scenectl.py doctor` to check remaining host tools.")


def command_configure(arguments: argparse.Namespace) -> None:
    cmake = find_tool("cmake")
    if cmake is None:
        raise SceneCtlError("CMake was not found; run doctor for details")
    clang = find_tool("clang")
    lld = find_tool("lld")
    nasm = find_tool("nasm")
    ninja = find_tool("ninja")
    if clang is None or lld is None or nasm is None or ninja is None:
        raise SceneCtlError("compiler or build tool is missing; run doctor")

    environment = os.environ.copy()
    environment["SCENEOS_CLANG"] = clang
    environment["SCENEOS_LLD"] = lld
    environment["SCENEOS_NASM"] = nasm
    environment["PATH"] = os.pathsep.join([
        str(Path(ninja).parent),
        str(Path(clang).parent),
        environment.get("PATH", ""),
    ])
    self_test = "ON" if getattr(arguments, "exception", False) else "OFF"
    page_fault_test = (
        "ON" if getattr(arguments, "page_fault", False) else "OFF"
    )
    keyboard_test = (
        "ON" if getattr(arguments, "keyboard", False) else "OFF"
    )
    text_input_test = "ON" if getattr(arguments, "text_input", False) else "OFF"
    mouse_test = "ON" if getattr(arguments, "mouse", False) else "OFF"
    mouse_protocol_test = "ON" if (
        getattr(arguments, "mouse_wheel", False) or getattr(arguments, "mouse_basic", False)
        or getattr(arguments, "mouse_explorer", False)
    ) else "OFF"
    force_basic_mouse = "ON" if getattr(arguments, "mouse_basic", False) else "OFF"
    force_wheel_mouse = "ON" if getattr(arguments, "mouse_wheel", False) else "OFF"
    thread_test = "ON" if getattr(arguments, "threads", False) else "OFF"
    thread_guard_test = "ON" if getattr(arguments, "thread_guard", False) else "OFF"
    thread_wait_test = "ON" if getattr(arguments, "thread_wait", False) else "OFF"
    thread_idle_test = "ON" if getattr(arguments, "thread_idle", False) else "OFF"
    thread_preempt_test = "ON" if getattr(arguments, "thread_preempt", False) else "OFF"
    ring3_test = "ON" if getattr(arguments, "ring3", False) else "OFF"
    physical_test = "ON" if getattr(arguments, "physical", False) else "OFF"
    heap_test = "ON" if getattr(arguments, "heap", False) else "OFF"
    pci_test = "ON" if getattr(arguments, "pci", False) else "OFF"
    smp_test = "ON" if getattr(arguments, "smp", False) else "OFF"
    space_test = "ON" if getattr(arguments, "address_space", False) else "OFF"
    process_test = "ON" if getattr(arguments, "process", False) else "OFF"
    ipc_test = "ON" if getattr(arguments, "ipc", False) else "OFF"
    program_test = "ON" if getattr(arguments, "programs", False) else "OFF"
    block_test = "ON" if getattr(arguments, "block", False) else "OFF"
    files_test = "ON" if getattr(arguments, "files", False) else "OFF"
    network_test = "ON" if getattr(arguments, "network", False) else "OFF"
    audio_test = "ON" if audio_smoke(arguments) else "OFF"
    toolchain_test = "ON" if getattr(arguments, "toolchain", False) else "OFF"
    package_test = "ON" if getattr(arguments, "packages", False) else "OFF"
    shell_test = "ON" if getattr(arguments, "shell", False) else "OFF"
    force_tsc_clock = (
        "ON" if getattr(arguments, "tsc_clock", False) else "OFF"
    )
    clock_test = "ON" if getattr(arguments, "clock_check", False) else "OFF"
    local_timer_test = "ON" if getattr(arguments, "lapic_timer", False) else "OFF"
    lapic_scheduler = "ON" if getattr(arguments, "lapic_scheduler", False) else "OFF"
    force_pic = "ON" if getattr(arguments, "pic", False) else "OFF"
    configure_options = []
    if getattr(arguments, "fresh", False):
        # Validate the destination before CMake removes its generated cache.
        checked_build_directory(arguments.preset)
        configure_options.append("--fresh")
    run(
        [
            cmake,
            *configure_options,
            "--preset", arguments.preset,
            f"-DSCENEOS_PYTHON={sys.executable}",
            f"-DSCENEOS_EXCEPTION_SELF_TEST={self_test}",
            f"-DSCENEOS_PAGE_FAULT_SELF_TEST={page_fault_test}",
            f"-DSCENEOS_KEYBOARD_SELF_TEST={keyboard_test}",
            f"-DSCENEOS_TEXT_INPUT_SELF_TEST={text_input_test}",
            f"-DSCENEOS_MOUSE_SELF_TEST={mouse_test}",
            f"-DSCENEOS_MOUSE_PROTOCOL_SELF_TEST={mouse_protocol_test}",
            f"-DSCENEOS_FORCE_BASIC_MOUSE={force_basic_mouse}",
            f"-DSCENEOS_FORCE_WHEEL_MOUSE={force_wheel_mouse}",
            f"-DSCENEOS_THREAD_SELF_TEST={thread_test}",
            f"-DSCENEOS_THREAD_GUARD_SELF_TEST={thread_guard_test}",
            f"-DSCENEOS_THREAD_WAIT_SELF_TEST={thread_wait_test}",
            f"-DSCENEOS_THREAD_IDLE_SELF_TEST={thread_idle_test}",
            f"-DSCENEOS_THREAD_PREEMPT_SELF_TEST={thread_preempt_test}",
            f"-DSCENEOS_RING3_SELF_TEST={ring3_test}",
            f"-DSCENEOS_PHYSICAL_SELF_TEST={physical_test}",
            f"-DSCENEOS_HEAP_SELF_TEST={heap_test}",
            f"-DSCENEOS_PCI_SELF_TEST={pci_test}",
            f"-DSCENEOS_SMP_SELF_TEST={smp_test}",
            f"-DSCENEOS_SPACE_SELF_TEST={space_test}",
            f"-DSCENEOS_PROCESS_SELF_TEST={process_test}",
            f"-DSCENEOS_IPC_SELF_TEST={ipc_test}",
            f"-DSCENEOS_PROGRAM_SELF_TEST={program_test}",
            f"-DSCENEOS_BLOCK_SELF_TEST={block_test}",
            f"-DSCENEOS_FILES_SELF_TEST={files_test}",
            f"-DSCENEOS_NETWORK_SELF_TEST={network_test}",
            f"-DSCENEOS_AUDIO_SELF_TEST={audio_test}",
            f"-DSCENEOS_TOOLCHAIN_SELF_TEST={toolchain_test}",
            f"-DSCENEOS_PACKAGE_SELF_TEST={package_test}",
            f"-DSCENEOS_SHELL_SELF_TEST={shell_test}",
            f"-DSCENEOS_FORCE_TSC_CLOCK={force_tsc_clock}",
            f"-DSCENEOS_CLOCK_SELF_TEST={clock_test}",
            f"-DSCENEOS_LOCAL_TIMER_SELF_TEST={local_timer_test}",
            f"-DSCENEOS_USE_LAPIC_SCHEDULER={lapic_scheduler}",
            f"-DSCENEOS_FORCE_PIC={force_pic}",
        ],
        environment=environment,
    )


def command_build(arguments: argparse.Namespace) -> None:
    command_configure(arguments)
    cmake = find_tool("cmake")
    assert cmake is not None
    run([cmake, "--build", "--preset", arguments.preset])


def limine_package_root() -> Path:
    version = load_lock()["limine_binary"]["version"]
    package = SDK_ROOT / "limine" / version
    if not (package / ".sceneos-install.json").is_file():
        raise SceneCtlError(
            "Limine is missing or incomplete; run bootstrap first"
        )
    return package


def find_limine_host_tool(package: Path) -> Path:
    candidates = (
        package / "limine.exe",
        package / "limine-tool-windows-x86" / "limine.exe",
        package / "limine",
    )
    for candidate in candidates:
        if candidate.is_file() and (
            os.name == "nt" or os.access(candidate, os.X_OK)
        ):
            return candidate

    make = shutil.which("make") or shutil.which("gmake")
    compiler = shutil.which("cc") or shutil.which("clang") or shutil.which("gcc")
    if make is None or compiler is None:
        raise SceneCtlError(
            "Limine host utility is not built and no make/C compiler was found"
        )
    run([make, f"CC={compiler}"], cwd=package)
    candidate = package / "limine"
    if not candidate.is_file() or not os.access(candidate, os.X_OK):
        raise SceneCtlError("Limine host utility build completed without an executable")
    return candidate


def checked_build_directory(preset: str) -> Path:
    if BUILD_ROOT.resolve() != ROOT / "build":
        raise SceneCtlError("build root must not redirect outside the repository")
    directory = (BUILD_ROOT / preset).resolve()
    if not directory.is_relative_to(BUILD_ROOT.resolve()):
        raise SceneCtlError("invalid build directory")
    return directory


def select_image_tool(requested: str) -> tuple[str, str]:
    candidates = ("xorriso",)
    if requested != "auto":
        candidates = (requested,)
    for name in candidates:
        executable = find_tool(name)
        if executable is not None:
            return name, executable
    raise SceneCtlError(
        "xorriso was not found; set SCENEOS_XORRISO, use QEMU directory "
        "media on Windows, or build the release ISO in CI"
    )


def build_iso_with_xorriso(
    executable: str,
    image_root: Path,
    image: Path,
) -> None:
    run([
        executable,
        "-as", "mkisofs",
        "-R", "-r", "-J",
        "-b", "boot/limine/limine-bios-cd.bin",
        "-no-emul-boot",
        "-boot-load-size", "4",
        "-boot-info-table",
        "-hfsplus",
        "-apm-block-size", "2048",
        "--efi-boot", "boot/limine/limine-uefi-cd.bin",
        "-efi-boot-part",
        "--efi-boot-image",
        "--protective-msdos-label",
        str(image_root),
        "-o", str(image),
    ])


def initramfs_bytes(programs: dict[str, bytes]) -> bytes:
    """Produce a deterministic uncompressed newc archive of regular files."""
    if len(programs) > newc.FILES:
        raise SceneCtlError(f"boot archive exceeds the kernel's {newc.FILES}-file index")
    for path in programs:
        parts = path.split("/")
        if (not path.isascii() or not path.isprintable() or "\\" in path or len(path) >= newc.NAME_LIMIT
                or len(parts) < 2 or parts[0] not in ("bin", "share")
                or any(part in ("", ".", "..") for part in parts)):
            raise SceneCtlError(f"invalid archive path {path!r}")
    directories = newc.directories(programs)
    if len(directories) > newc.DIRECTORIES or directories.intersection(programs):
        raise SceneCtlError("boot archive directory limit or file/directory collision")
    archive = bytearray()
    for inode, path in enumerate([*sorted(programs), "TRAILER!!!"], 1):
        name = path.encode("ascii") + b"\0"
        data = programs.get(path, b"")
        mode = 0 if path == "TRAILER!!!" else (0o100755 if path.startswith("bin/") else 0o100444)
        fields = (inode, mode, 0, 0, 1, 0, len(data), 0, 0, 0, 0, len(name), 0)
        archive.extend(b"070701")
        archive.extend("".join(f"{value:08x}" for value in fields).encode("ascii"))
        archive.extend(name)
        archive.extend(b"\0" * (-len(archive) % 4))
        archive.extend(data)
        archive.extend(b"\0" * (-len(archive) % 4))
    return bytes(archive)


def prepare_boot_tree(arguments: argparse.Namespace) -> tuple[Path, Path]:
    if (arguments.virtio_gpu or arguments.virgl) and getattr(arguments, "console", False):
        raise SceneCtlError("GPU output requires graphical boot")
    source_file = getattr(arguments, "source", None)
    if source_file is not None:
        if not source_file.is_file():
            raise SceneCtlError("--source requires a regular file")
        with source_file.open("rb") as stream:
            user_code = stream.read(131073)
        if len(user_code) > 131072 or b"\0" in user_code:
            raise SceneCtlError("--source expects up to 128 KiB without NUL bytes")
    package_path = getattr(arguments, "package", None)
    if package_path is not None:
        if not package_path.is_file():
            raise SceneCtlError("--package requires a regular .spk file")
        with package_path.open("rb") as source:
            imported = source.read(scene_package.LIMIT + 1)
        if not imported.startswith(b"SCNPKG01") or len(imported) > scene_package.LIMIT:
            raise SceneCtlError("--package expects SCNPKG01 up to 8 MiB")
    wav = getattr(arguments, "wav", None)
    if wav is not None:
        if not arguments.audio or not wav.is_file():
            raise SceneCtlError("--wav requires --audio and a regular input file")
        # Take the read-only copy before rebuilding the disposable boot tree.
        with wav.open("rb") as source:
            clip = source.read(16 * 1024 * 1024 + 1)
        if (len(clip) > 16 * 1024 * 1024 or clip[:4] != b"RIFF" or clip[8:12] != b"WAVE"):
            raise SceneCtlError("--wav expects RIFF WAVE up to 16 MiB")
    command_build(arguments)

    package = limine_package_root()
    build_directory = checked_build_directory(arguments.preset)
    kernel = build_directory / "bin" / "scene-kernel.elf"
    if not kernel.is_file():
        raise SceneCtlError(f"kernel output is missing: {kernel}")
    if hasattr(arguments, "kernel_asm"):
        if hasattr(arguments, "kernel_c"):
            entry = toolchain_check.entry_object(getattr(arguments, "entry_test", ""), arguments.lapic_scheduler)
            if toolchain_check.entry_defines(build_directory) != set(entry[1:]):
                raise SceneCtlError(f"guest entry {entry[0]} does not match the configured kernel")
        kernel = toolchain_check.link_kernel(build_directory, arguments.kernel_asm, arguments.relinker,
                                             getattr(arguments, "guest_kernel", None),
                                             getattr(arguments, "kernel_c", None),
                                             tests=getattr(arguments, "native_tests", False))

    image_root = build_directory / "media-root"
    if image_root.exists():
        shutil.rmtree(image_root)
    (image_root / "boot" / "limine").mkdir(parents=True)
    (image_root / "EFI" / "BOOT").mkdir(parents=True)

    shutil.copy2(kernel, image_root / "boot" / "scene-kernel.elf")
    programs = {
        f"bin/{name}": (build_directory / "bin" / f"{name}.elf").read_bytes()
        for name in ("init", "echo", "sh", "cat", "ls", "lspci", "cpu", "pwd", "upper", "wc",
                     "desktop", "terminal", "counter", "sleep", "calc", "mkdir", "rmdir", "rm",
                     "cp", "mv", "calculator", "browse", "settings", "play", "netd", "net",
                     "aid", "ai", "intent", "ld-scene", "pkg", "abi", "cc", "mkinit")
    }
    programs.update(toolchain_check.sources())
    if getattr(arguments, "rebuilt", None):
        test = getattr(arguments, "entry_test", "")
        for app in {source for source, _ in toolchain_check.USER_VARIANTS.values()}:
            if f"bin/{app}" not in arguments.rebuilt:
                continue
            expected = [toolchain_check.INIT_TESTS[label][1] + "=1"
                        for source, label in toolchain_check.USER_VARIANTS.values() if source == app and label == test]
            configured = (build_directory / f"user/{app}-defines.txt").read_text(encoding="utf-8").split()
            if configured != expected:
                raise SceneCtlError(f"guest {app} does not match the configured user program")
        programs.update(arguments.rebuilt)
    if getattr(arguments, "toolchain", False):
        programs["bin/toolchain_test"] = (build_directory / "bin" / "toolchain_test.elf").read_bytes()
        programs.update(toolchain_check.rejected(build_directory / "bin"))
    if source_file is not None:
        programs["share/input.c"] = user_code
    for name in ("scene-c@1", "scene-arithmetic@1"):
        programs[f"share/{name}"] = (build_directory / "bin" / f"{name}.elf").read_bytes()
    if getattr(arguments, "network", False):
        programs["bin/net_test"] = (build_directory / "bin" / "net_test.elf").read_bytes()
    if audio_smoke(arguments):
        programs["bin/audio_test"] = (build_directory / "bin" / "audio_test.elf").read_bytes()
        programs.update(audio_check.fixtures())
    if wav is not None:
        programs["share/input.wav"] = clip
    if getattr(arguments, "programs", False):
        programs["bin/lifecycle"] = (build_directory / "bin" / "lifecycle.elf").read_bytes()
    if getattr(arguments, "files", False):
        programs["bin/files"] = (build_directory / "bin" / "files.elf").read_bytes()
    if getattr(arguments, "shell", False):
        abi_check.verify(build_directory / "bin", find_tool("clang"))
        programs.update(abi_check.fixtures())
        programs.update(link_check.fixtures(build_directory / "bin"))
        programs["bin/commands"] = (build_directory / "bin" / "commands.elf").read_bytes()
        programs["share/offsets.bin"] = b"".join(
            value.to_bytes(4, "little") + (value ^ 0xffffffff).to_bytes(4, "little")
            for value in range(512))
    if getattr(arguments, "packages", False):
        programs.update(package_check.fixtures(build_directory / "bin"))
        programs["bin/package_test"] = (build_directory / "bin/package_test.elf").read_bytes()
    if package_path is not None:
        programs["share/input.spk"] = imported
    programs.update(scene_package.examples(build_directory / "bin"))
    programs.update(text_assets.resources(test=getattr(arguments, "programs", False)))
    # The manifest includes itself but omits the optional kernel build
    # inputs. Repacking the boot tree produces a self-contained runtime.
    listing = "share/sdk/boot.list"
    programs[listing] = newc.manifest(sorted([*programs, listing]))
    if getattr(arguments, "kernel_sdk", False):
        sdk = toolchain_check.kernel_sdk(build_directory)
        programs.update(sdk)
        programs.update(toolchain_check.user_sdk())
        if hasattr(arguments, "kernel_asm"):
            cases, arguments.kernel_command = toolchain_check.kernel_cases(
                arguments.kernel_asm, sdk["share/sdk/kernel.rsp"])
            programs.update(cases)
            variants = toolchain_check.variant_commands(arguments.lapic_scheduler)
            programs["share/variants.sh"] = ("\n".join(variants) + "\n").encode("ascii")
            programs["share/utests.sh"] = ("\n".join(toolchain_check.user_variants()) + "\n").encode("ascii")
            programs.update(toolchain_check.archive_lists())
            programs.update(toolchain_check.devices_test(build_directory, find_tool("clang")))
            for test in ("spans.c", "routes.c", "timing.c", "callbacks.c"):
                programs[f"share/sdk/src/kernel/{test}"] = (ROOT / "user/compiler/tests" / test).read_bytes()
            toolchain_check.fill_archive(programs)
    archive = initramfs_bytes(programs)
    if hasattr(arguments, "guest_archive"):
        if arguments.guest_archive != archive:
            raise SceneCtlError("guest newc archive differs from the complete boot tree")
        archive = arguments.guest_archive
        (build_directory / "bin" / "initramfs-native.cpio").write_bytes(archive)
        print(f"Guest-built newc archive matched {len(programs)} files, {len(archive)} bytes")
    (image_root / "boot" / "initramfs.cpio").write_bytes(archive)
    config = (ROOT / "boot" / "limine.conf").read_bytes()
    config, count = re.subn(rb"(?m)^resolution: [0-9]+x[0-9]+x32",
                            f"resolution: {arguments.resolution}x32".encode("ascii"), config)
    if count != 1:
        raise SceneCtlError("expected one 32-bit resolution in boot/limine.conf")
    options = [word for flag, word in (("console", "console"), ("pci_ports", "pci=ports"),
                                       ("usb", "input=usb"), ("audio", "audio=hda"),
                                       ("virtio_gpu", "video=virtio"), ("virgl", "video=virgl"))
               if getattr(arguments, flag, False)]
    if arguments.net:
        options.append("net=" + arguments.net)
    if arguments.disk != "ata":
        options.append("disk=" + arguments.disk)
    if options:
        config += ("\ncmdline: " + " ".join(options) + "\n").encode("ascii")
    for directory in ("boot/limine", "EFI/BOOT"):
        (image_root / directory / "limine.conf").write_bytes(config)

    for name in ("limine-bios.sys", "limine-bios-cd.bin", "limine-uefi-cd.bin"):
        shutil.copy2(package / name, image_root / "boot" / "limine")
    shutil.copy2(package / "BOOTX64.EFI", image_root / "EFI" / "BOOT")
    return build_directory, image_root


def command_image(arguments: argparse.Namespace) -> Path:
    image_tool_name, image_tool = select_image_tool(arguments.image_tool)
    package = limine_package_root()
    limine = find_limine_host_tool(package)
    build_directory, image_root = prepare_boot_tree(arguments)

    image = build_directory / "sceneos.iso"
    if image_tool_name != "xorriso":
        raise SceneCtlError(f"unsupported ISO image tool: {image_tool_name}")
    build_iso_with_xorriso(image_tool, image_root, image)
    run([str(limine), "bios-install", str(image)])
    print(f"Created bootable image: {image}")
    return image


def find_qemu_firmware(emulator: str) -> Path:
    qemu_directory = Path(emulator).resolve().parent
    candidates = (
        qemu_directory / "share" / "edk2-x86_64-code.fd",
        Path("/usr/share/qemu/edk2-x86_64-code.fd"),
        Path("/usr/share/OVMF/OVMF_CODE_4M.fd"),
        Path("/usr/share/OVMF/OVMF_CODE.fd"),
        Path("/usr/share/edk2/x64/OVMF_CODE.fd"),
    )
    for candidate in candidates:
        if candidate.is_file():
            return candidate
    raise SceneCtlError(
        "QEMU UEFI firmware was not found; use --media iso or install OVMF"
    )


def firmware_options(emulator: str, separate_vars: bool) -> list[str]:
    firmware = find_qemu_firmware(emulator)
    args = ["-drive", f"if=pflash,format=raw,readonly=on,file={firmware.as_posix()}"]
    if separate_vars:
        # OVMF may otherwise create NvVars on the first writable FAT volume it sees.
        template = firmware.with_name("edk2-i386-vars.fd" if firmware.name.startswith("edk2-")
                                      else firmware.name.replace("_CODE", "_VARS"))
        if not template.is_file() or template == firmware:
            raise SceneCtlError(f"missing QEMU UEFI variable template: {template}")
        args.extend(["-drive", f"if=pflash,format=raw,snapshot=on,file={template.as_posix()}"])
    return args


def qemu_display(console: bool) -> list[str]:
    if console:
        print("SceneOS console on COM1. Press Ctrl+A then X to exit QEMU.", flush=True)
        return ["-display", "none", "-serial", "mon:stdio"]
    return ["-serial", "stdio"]


def audio_smoke(arguments: argparse.Namespace) -> bool:
    return bool(getattr(arguments, "audio", False)) and arguments.handler == command_smoke


def audio_options(backend: str | None, capture: Path | None = None) -> list[str]:
    if not backend:
        return []
    sound = backend + ",id=output,timer-period=2000"
    if capture is not None:
        sound += ",path=" + capture.as_posix().replace(",", ",,")
    return ["-audiodev", sound + ",out.frequency=48000,out.channels=2,out.format=s16",
            "-device", "intel-hda,id=soundcard",
            "-device", "hda-output,bus=soundcard.0,audiodev=output"]


def net_options(net: str | None, backend: str = "user", short_reads: bool = False) -> list[str]:
    if not net:
        return []
    card = "virtio-net-pci,disable-legacy=on" if net == "virtio" else "e1000"
    limit = ",max-bytes=97,period=5" if short_reads else ""
    return ["-object", "rng-builtin,id=source",
            "-device", "virtio-rng-pci,disable-legacy=on,rng=source" + limit,
            "-netdev", backend + ",id=link",
            "-device", card + ",netdev=link,id=nic,mac=52:54:00:12:34:56,romfile="]


def usb_options(usb: str | None) -> list[str]:
    if not usb:
        return []
    return ["-device", "qemu-xhci,id=xhci",
            "-device", "usb-kbd,bus=xhci.0,port=1,id=keyboard",
            "-device", f"usb-{usb},bus=xhci.0,port=2,id=pointer"]


def gpu_options(enabled: bool, resolution: str, fallback: str | None = None, virgl: bool = False) -> list[str]:
    width, height = resolution.split("x")
    vga = [] if resolution == "1024x768" else [
        "-global", f"VGA.xres={width}", "-global", f"VGA.yres={height}"]
    if not (enabled or virgl):
        return ["-vga", "std", *vga] if vga else []
    device = "virtio-gpu-gl-pci" if virgl else "virtio-gpu-pci"
    device += f",id=scenevideo,addr=8.0,xres={width},yres={height},disable-legacy=on"
    if fallback == "memory":
        device += ",max_hostmem=1048576"
    if virgl or fallback == "firmware":
        return ["-vga", "std", *vga, "-device", device]
    return ["-vga", "none", "-device", device]


def launch_qemu(command: list[str], virgl: bool) -> None:
    if virgl and os.name == "nt":
        virgl_display.run(command)
    else:
        run(command + (["-display", "gtk,gl=on"] if virgl else []))


def run_qemu_iso(emulator: str, image: Path, cpus: int, console: bool, disk: str, resolution: str,
                 usb: str | None, audio: str | None, net: str | None, gpu: bool, virgl: bool) -> None:
    launch_qemu([
        emulator,
        "-machine", "q35,i8042=off" if usb else "q35",
        *gpu_options(gpu, resolution, virgl=virgl),
        *usb_options(usb),
        *audio_options(audio),
        *net_options(net),
        "-smp", str(cpus),
        "-m", "256M",
        *(["-serial", "file:" + (image.parent / "virgl.log").as_posix()] if virgl and os.name == "nt"
          else qemu_display(console)),
        "-no-reboot",
        "-no-shutdown",
        "-cdrom", str(image),
        "-boot", "d",
        *disk_options(data_disk.persistent(image.parent), data_disk.SERIAL, disk),
    ], virgl)


def run_qemu_directory(emulator: str, image_root: Path, cpus: int, console: bool, disk: str, resolution: str,
                       usb: str | None, audio: str | None, net: str | None, gpu: bool, virgl: bool) -> None:
    launch_qemu([
        emulator,
        "-machine", "q35,i8042=off" if usb else "q35",
        *gpu_options(gpu, resolution, virgl=virgl),
        *usb_options(usb),
        *audio_options(audio),
        *net_options(net),
        "-smp", str(cpus),
        "-m", "256M",
        *firmware_options(emulator, disk != "ata" or bool(usb or audio or net or gpu or virgl)),
        *(["-serial", "file:" + (image_root.parent / "virgl.log").as_posix()] if virgl and os.name == "nt"
          else qemu_display(console)),
        "-no-reboot",
        "-no-shutdown",
        "-drive", f"format=raw,file=fat:rw:{image_root.as_posix()}",
        *disk_options(data_disk.persistent(image_root.parent), data_disk.SERIAL, disk),
    ], virgl)


def select_qemu_display(arguments: argparse.Namespace) -> None:
    # Standard VGA rounds the visible width to a multiple of eight even
    # when GOP reports a 1366-pixel framebuffer. Use an exact 2D scanout.
    if arguments.resolution == "1366x768" and not arguments.console:
        if arguments.virgl:
            raise SceneCtlError("QEMU VGA clips 1366x768 with --virgl, use 1600x900 or omit --virgl")
        if not arguments.virtio_gpu:
            print("Using virtio-gpu for an exact 1366x768 scanout.")
            arguments.virtio_gpu = True


def command_run(arguments: argparse.Namespace) -> None:
    if arguments.emulator == "qemu":
        select_qemu_display(arguments)
    if (arguments.virtio_gpu or arguments.virgl) and arguments.emulator != "qemu":
        raise SceneCtlError("GPU output requires QEMU")
    if arguments.net and arguments.emulator != "qemu":
        raise SceneCtlError("--net requires QEMU")
    if arguments.audio and arguments.emulator != "qemu":
        raise SceneCtlError("--audio requires QEMU")
    if arguments.usb and (arguments.console or arguments.emulator != "qemu"):
        raise SceneCtlError("--usb requires a graphical QEMU boot")
    if arguments.emulator == "qemu":
        emulator = find_tool("qemu")
        if emulator is None:
            raise SceneCtlError("QEMU was not found; run doctor for details")

        use_directory = arguments.media == "directory"
        if arguments.media == "auto":
            image_tools = ("xorriso",)
            use_directory = arguments.virgl or not any(find_tool(name) for name in image_tools)

        if use_directory:
            _, image_root = prepare_boot_tree(arguments)
            print("Using QEMU UEFI virtual FAT media (no ISO tool required).")
            run_qemu_directory(emulator, image_root, arguments.cpus, arguments.console,
                               arguments.disk, arguments.resolution, arguments.usb, arguments.audio, arguments.net,
                               arguments.virtio_gpu, arguments.virgl)
        else:
            image = command_image(arguments)
            run_qemu_iso(emulator, image, arguments.cpus, arguments.console,
                         arguments.disk, arguments.resolution, arguments.usb, arguments.audio, arguments.net,
                         arguments.virtio_gpu, arguments.virgl)
        return

    if arguments.disk != "ata":
        raise SceneCtlError("PCI disk requires QEMU")
    if arguments.console:
        raise SceneCtlError("Interactive serial console requires QEMU")
    if arguments.cpus != 1:
        raise SceneCtlError("Multiple CPUs require QEMU")
    if arguments.media == "directory":
        raise SceneCtlError("Bochs requires ISO media; directory media is QEMU-only")
    image = command_image(arguments)

    emulator = find_tool("bochs")
    if emulator is None:
        raise SceneCtlError("Bochs was not found; set SCENEOS_BOCHS or install it")
    build_directory = checked_build_directory(arguments.preset)
    configuration = build_directory / "bochsrc.generated"
    configuration.write_text(
        "\n".join([
            "megs: 256",
            "boot: cdrom",
            f'ata0-master: type=cdrom, path="{image.as_posix()}", status=inserted',
            "log: bochs.log",
            "panic: action=fatal",
            "error: action=report",
            "info: action=report",
            "display_library: win32" if os.name == "nt" else "display_library: x",
            "",
        ]),
        encoding="utf-8",
    )
    run([emulator, "-q", "-f", str(configuration)])


def add_device_arguments(command: argparse.ArgumentParser) -> None:
    command.add_argument("--resolution", choices=("1024x768", "1366x768", "1600x900", "1920x1080"),
                         default="1024x768", help="request a desktop mode at boot (default: 1024x768)")
    video = command.add_mutually_exclusive_group()
    video.add_argument("--virtio-gpu", action="store_true", help="use a non-VGA virtio-gpu 2D scanout")
    video.add_argument("--virgl", action="store_true", help="render the desktop with VirGL on a second GPU")
    command.add_argument("--net", nargs="?", choices=("virtio", "e1000"), const="virtio",
                         help="enable the IPv4 service with virtio-net or e1000")
    modes = command.add_mutually_exclusive_group()
    modes.add_argument("--virtio-disk", dest="disk", action="store_const", const="virtio",
                       help="attach the data disk via modern virtio-blk")
    modes.add_argument("--ahci-disk", dest="disk", action="store_const", const="ahci",
                       help="attach the data disk to a dedicated AHCI controller")
    command.set_defaults(disk="ata")


def disk_options(image: Path, serial: str, kind: str, slow: bool = False, *,
                 inject: bool = False) -> list[str]:
    throttle = ",iops_wr=2" if slow else ""
    if kind == "ahci":
        args = ["-device", "ich9-ahci,id=sceneahci,addr=6.0"]
        if inject:
            # Only disposable block media see EIO. A write retry after the
            # one-shot error would change the host's expected sector 72.
            node = {"driver": "blkdebug", "image": {"driver": "file", "filename": image.as_posix()},
                    "inject-error": [{"event": "read_aio", "sector": 71, "errno": 5},
                                     {"event": "write_aio", "sector": 72, "errno": 5, "once": True}]}
            raw = {"driver": "raw", "file": node}
            if slow:
                args.extend(["-object", "throttle-group,id=rate,x-iops-write=2"])
                raw = {"driver": "throttle", "throttle-group": "rate", "file": raw}
            raw["node-name"] = "scenedata"
            args.extend(["-blockdev", json.dumps(raw, separators=(",", ":"))])
        else:
            args.extend(["-drive", f"if=none,id=scenedata,format=raw,file={image.as_posix()}{throttle}"])
        return [*args, "-device", f"ide-hd,bus=sceneahci.0,drive=scenedata,serial={serial},"
                "rerror=report,werror=report"]
    if kind == "virtio":
        return [
            "-drive", f"if=none,id=scenedata,format=raw,file={image.as_posix()}{throttle}",
            "-device", f"virtio-blk-pci,disable-legacy=on,drive=scenedata,serial={serial}",
        ]
    return [
        "-device", "isa-ide,id=sceneide",
        "-drive", f"if=none,id=scenedata,format=raw,file={image.as_posix()}{throttle}",
        "-device", f"ide-hd,bus=sceneide.0,unit=0,drive=scenedata,serial={serial}",
    ]


def command_smoke(arguments: argparse.Namespace) -> None:
    if arguments.toolchain_virgl and not arguments.toolchain:
        raise SceneCtlError("--toolchain-virgl requires --toolchain")
    console = arguments.console or arguments.headless
    gpu_loss = arguments.gpu_fallback == "loss" and not arguments.virgl
    select_qemu_display(arguments)
    width, height = map(int, arguments.resolution.split("x"))
    mode_test = arguments.display_mode or arguments.resize or arguments.shortcuts
    desktop_test = (mode_test or arguments.desktop or arguments.windows or arguments.launcher or arguments.file_manager
                    or arguments.clipboard or arguments.drag_drop or arguments.settings
                    or arguments.codepoints or arguments.phrases or arguments.bidi or arguments.automation
                    or (arguments.virgl and arguments.programs))
    if arguments.resolution != "1024x768" and not mode_test:
        raise SceneCtlError("use smoke --display-mode, --shortcuts or --resize with --resolution for a non-default mode")
    if arguments.network:
        arguments.net = arguments.net or "virtio"
    if arguments.virgl and (console or not desktop_test or arguments.gpu_fallback not in (None, "loss")):
        raise SceneCtlError("--virgl requires a desktop test and only supports --gpu-fallback loss")
    if arguments.gpu_fallback:
        if arguments.gpu_fallback == "memory" and not arguments.headless:
            raise SceneCtlError("--gpu-fallback memory requires --headless")
        if (arguments.gpu_fallback in ("firmware", "loss") and not arguments.desktop and
                not (arguments.virgl and (arguments.settings or arguments.windows))):
            raise SceneCtlError("use --desktop for GPU loss or firmware, or --virgl with --settings or --windows for loss")
        arguments.virtio_gpu = not arguments.virgl
    gpu = arguments.virtio_gpu or arguments.virgl
    first_settings = arguments.settings and not getattr(arguments, "reboot", False)
    interrupt_gpu = gpu and (arguments.desktop or (arguments.virgl and (first_settings or arguments.windows)))
    reset_gpu = interrupt_gpu and not arguments.gpu_fallback
    lose_renderer = interrupt_gpu and arguments.virgl and arguments.gpu_fallback == "loss"
    if gpu and (
            arguments.console or arguments.keyboard or arguments.mouse or arguments.mouse_wheel or
            arguments.mouse_explorer or arguments.mouse_basic or arguments.text_input or arguments.pci or
            arguments.thread_wait or arguments.thread_preempt or arguments.exception or arguments.page_fault or
            arguments.thread_guard or arguments.network or arguments.audio or arguments.files or arguments.shell or
            arguments.toolchain or arguments.packages):
        raise SceneCtlError("--virtio-gpu requires desktop output or the --headless fallback test")
    if arguments.net and (arguments.pci or arguments.audio or arguments.toolchain or arguments.packages or arguments.files or arguments.shell
                          or arguments.exception or arguments.page_fault or arguments.thread_guard):
        raise SceneCtlError("--net conflicts with a fixed PCI topology or a clean process exit test")
    if arguments.slow_disk and not arguments.block:
        raise SceneCtlError("--slow-disk requires --block")
    if arguments.usb and (console or arguments.pci or arguments.keyboard or arguments.mouse
                          or arguments.mouse_wheel or arguments.mouse_basic or arguments.mouse_explorer
                          or arguments.thread_wait or arguments.thread_preempt or arguments.text_input
                          or arguments.exception or arguments.page_fault or arguments.thread_guard
                          or arguments.shell or arguments.toolchain or arguments.packages or arguments.files):
        raise SceneCtlError("--usb requires a desktop boot without a conflicting device test")
    if arguments.accel != "tcg" and not (
            arguments.process or arguments.programs or arguments.smp or arguments.ipc or arguments.shell
            or arguments.toolchain):
        raise SceneCtlError("hardware acceleration requires --process, --programs, --ipc, --shell, --smp or --toolchain")
    if arguments.cpus is None:
        arguments.cpus = 4 if arguments.smp else 1
    if arguments.cpu_slots is not None and arguments.cpu_slots < arguments.cpus:
        raise SceneCtlError("--cpu-slots must be at least --cpus")
    slots = arguments.cpu_slots or arguments.cpus
    if arguments.smp and (arguments.cpus < 2 or arguments.pic):
        raise SceneCtlError("--smp requires APIC and at least two CPUs")
    if arguments.timeout is None:
        if arguments.toolchain:
            arguments.timeout = 600
        elif arguments.virgl:
            arguments.timeout = 240
        elif arguments.file_manager:
            arguments.timeout = 150
        elif arguments.resize or arguments.shortcuts:
            arguments.timeout = 120
        elif desktop_test:
            arguments.timeout = 75
        elif arguments.packages or arguments.files or arguments.shell or arguments.audio or arguments.network:
            arguments.timeout = 45
        elif arguments.cpus > 1 or console or arguments.programs or arguments.usb or arguments.net or arguments.virtio_gpu:
            arguments.timeout = 25
        else:
            arguments.timeout = 10
    emulator = find_tool("qemu")
    if emulator is None:
        raise SceneCtlError("QEMU was not found; run doctor for details")

    build_directory, image_root = prepare_boot_tree(arguments)
    serial_log = build_directory / "serial.log"
    capture = build_directory / "audio-test.wav"
    serial_log.unlink(missing_ok=True)
    machine = "q35,i8042=off" if arguments.headless or arguments.usb else "q35"
    if getattr(arguments, "no_hpet", False):
        machine += ",hpet=off"
    command = [
        emulator,
        "-machine", machine,
        *gpu_options(arguments.virtio_gpu and (not arguments.headless or arguments.gpu_fallback == "memory"),
                     arguments.resolution, arguments.gpu_fallback, arguments.virgl),
        *usb_options(arguments.usb),
        *net_options(arguments.net, "socket,connect=127.0.0.1:{port}" if arguments.network else
                     "user,restrict=on", short_reads=arguments.network),
        *audio_options("wav" if arguments.audio else None, capture),
        # A toolchain run delegates strict hardware trap checks to its
        # process boot. Keep the bootstrap and desktop checks on TCG.
        "-accel", "tcg" if arguments.toolchain else arguments.accel,
        "-smp", f"cpus={arguments.cpus},maxcpus={slots},sockets={slots},cores=1,threads=1"
        if arguments.cpu_slots else str(arguments.cpus),
        "-m", "256M",
        *firmware_options(emulator, arguments.disk != "ata" or bool(
            arguments.usb or arguments.audio or arguments.net or gpu)),
        "-display", virgl_display.smoke_backend() if arguments.virgl else "none",
        "-no-reboot",
        "-no-shutdown",
        "-drive", f"format=raw,file=fat:rw:{image_root.as_posix()}",
    ]
    if arguments.headless and not arguments.gpu_fallback:
        command.extend(["-vga", "none"])
    if console or gpu_loss:
        command.extend(["-monitor", "none"])
    else:
        command.extend(["-serial", f"file:{serial_log}"])
    if arguments.block:
        disk = build_directory / "block-test.raw"
        expected_disk = bytearray(8192 * 512)
        signature = b"SceneOS disposable block test"
        expected_disk[:len(signature)] = signature
        disk.unlink(missing_ok=True)
        with disk.open("xb") as file:
            file.write(expected_disk)
        if arguments.disk == "virtio":
            readonly = build_directory / "block-readonly.raw"
            probe = b"SceneOS readonly probe".ljust(256 * 512, b"\0")
            readonly.unlink(missing_ok=True)
            with readonly.open("xb") as file:
                file.write(probe)
            # A real backend EIO, limited to a single sector on a separate disk.
            node = {"driver": "blkdebug", "read-only": True,
                    "image": {"driver": "file", "filename": readonly.as_posix()},
                    "inject-error": [{"event": "read_aio", "sector": 71, "errno": 5}]}
            # The raw format layer emits read_aio into its file child.
            raw = {"driver": "raw", "read-only": True, "node-name": "probe", "file": node}
            command.extend(["-blockdev", json.dumps(raw, separators=(",", ":")),
                            "-device", "virtio-blk-pci,disable-legacy=on,drive=probe,"
                            "serial=SCENEOS-PROBE-0001,rerror=report"])
        command.extend(disk_options(disk, "SCENEOS-TEST-0001", arguments.disk, arguments.slow_disk,
                                    inject=arguments.disk == "ahci"))
    else:
        data_path = build_directory / ("files-test.raw" if arguments.files else
                                       "toolchain-test.raw" if arguments.toolchain else
                                       "toolchain-second-boot.raw" if hasattr(arguments, "kernel_command") else
                                       "packages-test.raw" if arguments.packages else "smoke-data.raw")
        if not getattr(arguments, "reboot", False):
            data_path.unlink(missing_ok=True)
            data_disk.create(data_path, legacy=arguments.files and arguments.preset == "dev")
        command.extend(disk_options(data_path, data_disk.SERIAL, arguments.disk))
    interactive_input_test = (
        arguments.keyboard or arguments.mouse or arguments.text_input
        or arguments.mouse_wheel or arguments.mouse_basic or arguments.mouse_explorer
        or arguments.thread_wait or arguments.thread_preempt
    )
    if arguments.pci:
        command.extend(pci_check.devices())
    use_qmp = arguments.mouse_explorer or desktop_test or arguments.keyboard or arguments.pci or arguments.audio
    if use_qmp:
        command.extend(["-qmp", "stdio"])
    elif interactive_input_test:
        command.extend(["-monitor", "stdio"])
    print("+", " ".join(command))
    if arguments.network:
        network_check.verify(command, serial_log, arguments.timeout)
    elif console or gpu_loss:
        console_check.verify(command, serial_log, arguments.timeout, arguments.net,
                             kernel_command=getattr(arguments, "kernel_command", None), gpu_loss=gpu_loss)
    elif arguments.audio:
        audio_check.verify(command, serial_log, arguments.timeout, capture, arguments.pic)
    elif arguments.pci:
        pci_check.verify(command, serial_log, arguments.timeout)
    elif desktop_test:
        desktop_check.verify(command, serial_log, arguments.timeout, windows=arguments.windows,
                             launcher=arguments.launcher,
                             programs=arguments.programs, resize=arguments.resize,
                             shortcuts=arguments.shortcuts, mode=(width, height) if mode_test else None,
                             file_manager=arguments.file_manager, clipboard=arguments.clipboard,
                             drag_drop=arguments.drag_drop, settings=arguments.settings,
                             reboot=getattr(arguments, "reboot", False), codepoints=arguments.codepoints,
                             phrases=arguments.phrases, bidi=arguments.bidi, usb=arguments.usb,
                             automation=arguments.automation, gpu=gpu, virgl=arguments.virgl,
                             firmware=arguments.virgl or arguments.gpu_fallback == "firmware",
                             lose_renderer=lose_renderer, reset_gpu=reset_gpu)
    elif interactive_input_test:
        process = subprocess.Popen(
            command,
            cwd=ROOT,
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE if use_qmp else subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
            text=True,
        )
        deadline = time.monotonic() + arguments.timeout
        if arguments.text_input:
            # Match tests/text_input.c. The guest acknowledges every release
            # before the next chord, so modifiers cannot leak between steps.
            keys = (
                "a", "shift-a", "caps_lock", "a", "shift-a", "shift-1",
                "ctrl-a", "alt-a", "caps_lock", "b", "spc", "ret",
                "backspace", "up", "shift_r-z", "alt_r-e",
            )
            injections = tuple(
                (f"Waiting for text input step: {index}", f"sendkey {key} 30\n")
                for index, key in enumerate(keys)
            )
        elif arguments.thread_preempt:
            injections = (("Waiting for A during preemptive scheduling", "sendkey a 30\n"),)
        elif arguments.thread_wait:
            commands = (
                "sendkey a 30", "mouse_move 12 -7", "mouse_move 0 0 1",
                "mouse_button 1", "mouse_button 0",
            )
            injections = tuple(
                (f"Waiting for thread input step: {index}", f"{command}\n")
                for index, command in enumerate(commands)
            )
        elif arguments.mouse_wheel or arguments.mouse_basic or arguments.mouse_explorer:
            commands = (
                "mouse_move 12 7", "mouse_move -9 -4",
                "mouse_button 1", "mouse_button 3", "mouse_button 7", "mouse_button 0",
                "mouse_move 6 -3",
            )
            if arguments.mouse_wheel or arguments.mouse_explorer:
                # HMP dz uses positive for wheel-up, unlike the PS/2 wire byte.
                commands += ("mouse_move 0 0 1", "mouse_move 0 0 -1")
            if arguments.mouse_explorer:
                commands += (
                    "down side", "down extra", "scroll right", "scroll left",
                    "up side", "up extra",
                )
            injections = tuple(
                (f"Waiting for mouse protocol step: {index}", f"{command}\n")
                for index, command in enumerate(commands)
            )
        elif arguments.keyboard:
            keys = ("a", "pause", "sysrq", "caps_lock", "a", "num_lock", "kp_7",
                    "scroll_lock", "scroll_lock", "num_lock", "kp_7", "caps_lock")
            injections = tuple(
                (f"Waiting for keyboard step: {index}", f"sendkey {key} 30\n")
                for index, key in enumerate(keys)
            )
        else:
            injections = (("Waiting for injected PS/2 mouse motion", "mouse_move 12 7\n"),)
        try:
            monitor = qemu_monitor.Monitor(process, deadline) if use_qmp else None
            for marker, monitor_command in injections:
                ready = False
                while process.poll() is None and time.monotonic() < deadline:
                    if serial_log.is_file():
                        current = serial_log.read_text(
                            encoding="utf-8", errors="replace"
                        )
                        if "[PANIC]" in current or "[EXCEPTION]" in current:
                            raise SceneCtlError("kernel fault during input injection")
                        if marker in current.splitlines():
                            ready = True
                            break
                    time.sleep(0.05)
                if not ready or process.stdin is None:
                    raise SceneCtlError(f"kernel did not reach input marker: {marker}")
                if monitor is None:
                    process.stdin.write(monitor_command)
                    process.stdin.flush()
                elif monitor_command.startswith(("up ", "down ")):
                    action, button = monitor_command.split()
                    monitor.button(button, action == "down")
                elif monitor_command.startswith("scroll "):
                    monitor.wheel(monitor_command.split()[1])
                else:
                    monitor.hmp(monitor_command)
            if getattr(arguments, "native_tests", False):
                # These kernels continue into the desktop after injection.
                while process.poll() is None and time.monotonic() < deadline:
                    log = serial_log.read_bytes()
                    if (b"[PANIC]" in log or b"[EXCEPTION]" in log or
                            (b"Desktop ready" in log and b"BSP idle interrupt wakeup: verified" in log)):
                        break
                    time.sleep(0.1)
                remaining = 0.1
            else:
                remaining = max(0.1, deadline - time.monotonic())
            process.wait(timeout=remaining)
        except subprocess.TimeoutExpired:
            pass
        finally:
            if process.poll() is None:
                process.kill()
            process.wait()
            if process.stdin is not None:
                process.stdin.close()
    elif (arguments.toolchain or arguments.packages or arguments.files or arguments.shell or
          getattr(arguments, "native_tests", False)):
        # A fault test halts after printing the report. Wait for the last
        # line so stopping the VM cannot truncate the expected diagnosis.
        fault_end = (b"IST index: 4" if arguments.exception else
                     b"Page fault privilege: supervisor" if arguments.page_fault or arguments.thread_guard else None)
        # Boot-to-completion tests reap init, including when using guest objects.
        reaps_init = arguments.toolchain or arguments.packages or arguments.files or arguments.shell
        finished = b"Init process reaped" if reaps_init else b"Desktop ready"
        with subprocess.Popen(command, cwd=ROOT) as process:
            try:
                deadline = time.monotonic() + arguments.timeout
                while process.poll() is None and time.monotonic() < deadline:
                    if serial_log.is_file():
                        log = serial_log.read_bytes()
                        if (b"[PANIC]" in log or
                                (b"[EXCEPTION]" in log and (not fault_end or fault_end in log)) or
                                (finished in log and b"BSP idle interrupt wakeup: verified" in log)):
                            break
                    time.sleep(0.1)
            finally:
                if process.poll() is None:
                    process.kill()
    else:
        try:
            subprocess.run(
                command,
                cwd=ROOT,
                check=False,
                timeout=arguments.timeout,
            )
        except subprocess.TimeoutExpired:
            pass

    if not serial_log.is_file():
        raise SceneCtlError("QEMU did not create a serial log")
    output = serial_log.read_text(encoding="utf-8", errors="replace")
    clock_source = (
        "calibrated TSC" if arguments.tsc_clock or getattr(arguments, "no_hpet", False) else "HPET"
    )
    if hasattr(arguments, "guest_kernel"):
        if (f"Clock source: {clock_source}\n" not in output or
                (clock_source == "HPET" and "Clock source stable: yes\n" not in output) or
                not re.search(r"Monotonic clock advance ns: [1-9]\d*\n", output) or
                "PCI ECAM windows: 1\n" not in output or "Interrupt controller: Local APIC + IOAPIC\n" not in output or
                "MADT IOAPICs: 1\n" not in output or "IRQ registration lifecycle: verified\n" not in output or
                f"Online CPUs: {arguments.cpus}\n" not in output):
            raise SceneCtlError(f"guest-built platform failed to initialize APIC, PCI ECAM or {clock_source}")
        if clock_source == "calibrated TSC":
            measured = re.search(r"TSC measured frequency Hz: (\d+)\n", output)
            if (not measured or not 1_000_000 <= int(measured[1]) <= 10_000_000_000 or
                    f"Clock source frequency Hz: {measured[1]}\n" not in output):
                raise SceneCtlError("guest clock did not use the calibrated TSC frequency without HPET")
        print(f"Guest-compiled ACPI, MADT, IRQ and timing served PCI ECAM, APIC and {clock_source}")
    interrupt_controller = "8259A PIC" if arguments.pic else "Local APIC + IOAPIC"
    if arguments.exception:
        expected = (
            "SceneOS kernel bootstrap",
            "Exception IDT: ready",
            "Triggering exception self-test",
            "[EXCEPTION] processor exception",
            "Vector: 3",
            "IST index: 4",
        )
    elif arguments.thread_guard:
        expected = (
            "SceneOS kernel bootstrap",
            f"Interrupt controller: {interrupt_controller}",
            f"Clock source: {clock_source}",
            "PCI config: CF8/CFC" if arguments.pci_ports else "PCI ECAM windows: 1",
            "PCI functions: ",
            "Cooperative BSP threads: ready",
            "Thread guard page expected address: 0xffffc10000000000",
            "Triggering thread stack guard self-test",
            "[EXCEPTION] processor exception",
            "Vector: 14",
            "Fault address: 0xffffc10000000000",
            "Page fault cause: non-present page",
            "Page fault access: write",
            "Page fault privilege: supervisor",
        )
    elif arguments.page_fault:
        expected = (
            "SceneOS kernel bootstrap",
            f"Interrupt controller: {interrupt_controller}",
            "IRQ registration lifecycle: verified",
            "Registered IRQ handlers: 1",
            "Hardware timer ticks observed:",
            f"Clock source: {clock_source}",
            "Clock source frequency Hz:",
            "Timer queue ordering/cancellation: verified",
            "Kernel heap virtual address:",
            "Triggering page-fault self-test",
            "[EXCEPTION] processor exception",
            "Vector: 14",
            "Fault address: 0xffffd00000000000",
            "Page fault cause: non-present page",
            "Page fault access: write",
            "Page fault privilege: supervisor",
        )
    elif arguments.keyboard:
        expected = (
            "SceneOS kernel bootstrap",
            f"Interrupt controller: {interrupt_controller}",
            "IRQ registration lifecycle: verified",
            "PS/2 keyboard: ready",
            "PS/2 mouse: ready",
            "Registered IRQ handlers after input: 3",
            "Hardware timer ticks observed:",
            f"Clock source: {clock_source}",
            "Waiting for injected PS/2 key A",
            "Injected input sequence:",
            "Injected key code: 30",
            "PS/2 scancodes received:",
            "PS/2 key A press: verified",
            "PS/2 prefix recovery and LED retry limits: verified",
            "PS/2 Pause, Print Screen, keypad and LED ACKs: verified",
        )
    elif arguments.mouse:
        expected = (
            "SceneOS kernel bootstrap",
            f"Interrupt controller: {interrupt_controller}",
            "IRQ registration lifecycle: verified",
            "PS/2 keyboard: ready",
            "PS/2 mouse: ready",
            "Registered IRQ handlers after input: 3",
            "Hardware timer ticks observed:",
            f"Clock source: {clock_source}",
            "Waiting for injected PS/2 mouse motion",
            "Injected pointer sequence:",
            "Injected pointer delta X:",
            "Injected pointer delta Y:",
            "PS/2 mouse packets received:",
            "PS/2 mouse motion: verified",
        )
    else:
        expected = (
            "SceneOS kernel bootstrap",
            "Kernel GDT and TSS: ready",
            "Exception IDT: ready",
            "First allocated physical page:",
            "Reclaimed physical page:",
            "Boot page-table root:",
            "SceneOS page-table root:",
            "SceneOS-owned page tables:",
            f"Interrupt controller: {interrupt_controller}",
            "IRQ registration lifecycle: verified",
            "Registered IRQ handlers: 1",
            "Registered IRQ handlers after input: 1" if console or arguments.usb else
            "Registered IRQ handlers after input: 3",
            "PIT timer frequency: 100",
            "Hardware timer ticks observed:",
            f"Clock source: {clock_source}",
            "Clock source frequency Hz:",
            "Monotonic clock advance ns:",
            "Timer queue ordering/cancellation: verified",
            "Timer queue pending events: 0",
            "Released mapped physical page:",
            "Kernel heap virtual address:",
            "Kernel heap split/coalesce/reuse: verified",
            "Kernel heap committed pages:",
            "Kernel heap allocated bytes: 0",
        )
        if arguments.usb:
            expected += ("PCI config: CF8/CFC" if arguments.pci_ports else "PCI ECAM windows: 1",
                         "xHCI: polling ready" if arguments.pic else "xHCI: MSI-X ready",
                         "USB HID keyboard port: ", "USB keyboard LED state: 0",
                         "USB HID mouse port: " if arguments.usb == "mouse" else
                         "USB HID absolute pointer port: ")
            interrupts = [int(n) for n in re.findall(r"USB input online, MSI-X interrupts: (\d+)", output)]
            if arguments.desktop and not gpu_loss and (output.count("USB detached port: ") != 2 or
                                                       len(interrupts) != 3):
                raise SceneCtlError("USB HID hotplug sequence incomplete")
            # Require new interrupt delivery after each hotplug, or no
            # delivery at all when only the legacy PIC is available.
            valid = all(n == 0 if arguments.pic else n > prev for prev, n in zip([0] + interrupts, interrupts))
            if not interrupts or not valid or any(
                    s in output for s in ("PS/2 keyboard: ready", "PS/2 mouse: ready",
                                          "USB input controller failed", "xHCI completion timeout",
                                          "USB unsupported or failed port")):
                raise SceneCtlError(f"USB enumeration or delivery failed, see {serial_log}")
        elif not console:
            expected += ("PS/2 keyboard: ready", "PS/2 mouse: ready")
    if not arguments.exception:
        if not arguments.pic:
            expected += ("PIT interrupt GSI: 2", "MADT IOAPICs: 1",
                         f"MADT processors: {slots}", f"MADT enabled processors: {arguments.cpus}")
        expected += (
            "TSC calibration reference: PIT",
            "TSC measured frequency Hz:",
            "TSC CPUID frequency Hz:",
            "TSC invariant:",
            "TSC frequency check:",
            "TSC frequency tolerance ppm: 50000",
        )
    if arguments.clock_check:
        expected += (
            "Clock diagnostic edge cases: verified",
            "Timer queue delayed insertion: verified",
        )
    if not arguments.exception and not arguments.page_fault:
        expected += (
            "Cooperative BSP threads: ready", "Thread live records: 1",
            "BSP FXSAVE64 context: x87 MMX SSE2",
            f"Online CPUs: {1 if arguments.pic else arguments.cpus}",
            f"Parallel worker CPU mask: {0 if arguments.pic else (1 << arguments.cpus) - 2}",
            "Scheduler timer: Local APIC" if arguments.lapic_scheduler and not arguments.pic
            else "Scheduler timer: PIT",
        )
        if not arguments.thread_guard:
            if not arguments.block:
                expected += ("VFS: queued disk service ready",)
            expected += (
                "Boot initramfs: ready",
                "VFS: boot archive only" if arguments.block else "VFS: mounted FAT32 at /data",
                "ELF64 entry: /bin/init",
                "SceneOS user program launched by init",
                "Init waited for /bin/echo",
                "aid scene.ai/1 ready",
                "aid isolated intent model ready",
                "Bootstrap complete. Entering BSP idle loop.",
            )
            if console:
                expected += (
                    "COM1 input: IRQ 4 ready", "SceneOS serial console", "Console shell exited",
                    "No usable display, selecting console" if arguments.headless else
                    "Console requested by boot command line",
                    "Framebuffer: unavailable" if arguments.headless else "Framebuffer width: 1024",
                )
                if output.count("Console shell exited") != 2 or any(marker in output for marker in (
                    "Desktop ready", "Console shell fault", "PS/2 keyboard: ready", "PS/2 mouse: ready"
                )):
                    raise SceneCtlError("unexpected desktop, input device or shell lifecycle in console")
            else:
                expected += ("BSP idle interrupt wakeup: verified",)
                if arguments.shell or arguments.toolchain or arguments.packages or arguments.files or arguments.audio or arguments.network:
                    expected += ("Automation service reaped", "Init process reaped")
                else:
                    expected += ("Desktop ready", "Desktop bitmap font ready",
                                 "Desktop outline font ready", "Desktop pinyin index ready")
    if mode_test and not arguments.virtio_gpu:
        expected += (f"Framebuffer width: {width}", f"Framebuffer height: {height}")
    if gpu:
        resets = output.count("virtio-gpu: reset recovered,")
        if resets != int(reset_gpu) or output.count("Desktop ready") > 1:
            raise SceneCtlError(f"unexpected GPU recovery or desktop restart, see {serial_log}")
        if resets:
            irq = re.search(r"virtio-gpu: recovery MSI-X interrupts (\d+)", output)
            if not irq or (int(irq[1]) == 0) != arguments.pic:
                raise SceneCtlError(f"GPU interrupt routing after reset failed, see {serial_log}")
        if (arguments.headless or arguments.gpu_fallback == "firmware") and any(
                tag in output for tag in ("virtio-gpu: MSI-X ready", "virtio-gpu: polling ready",
                                          "virtio-gpu: first present", "virtio-gpu: reset failed")):
            raise SceneCtlError(f"unexpected active or pinned GPU during fallback, see {serial_log}")
        if arguments.gpu_fallback == "memory":
            expected += ("virtio-gpu: rejected response 4609", "virtio-gpu: initialization failed",
                         "virtio-gpu: device released, heap, tables and pages restored")
        elif arguments.gpu_fallback == "firmware":
            expected += ("virtio-gpu: retaining firmware framebuffer", "Framebuffer width: 1024")
        elif arguments.headless:
            expected += ("virtio-gpu: non-VGA device absent",)
        else:
            expected += ("virtio-gpu: polling ready" if arguments.pic else "virtio-gpu: MSI-X ready",
                         f"virtio-gpu: scanout width {width}", f"virtio-gpu: scanout height {height}",
                         "virtio-gpu: VirGL composed layers 5" if arguments.virgl else
                         "virtio-gpu: partial transfer and flush complete")
            if arguments.virgl:
                expected += (f"Framebuffer width: {width}", "virtio-gpu: VirGL GLSL ",
                             f"virtio-gpu: VirGL rendered logical width {width}")
                if not arguments.programs:
                    expected += ("virtio-gpu: partial VirGL draw and readback complete",)
                if arguments.windows:
                    expected += ("virtio-gpu: VirGL composed layers 11",
                                 "virtio-gpu: VirGL perspective frame complete")
                    if output.count("VirGL near and far depth verified") != 1 + int(reset_gpu):
                        raise SceneCtlError(f"depth verification after renderer restart failed, see {serial_log}")
                if arguments.programs:
                    expected += ("virtio-gpu: VirGL near and far depth verified",
                                 "virtio-gpu: VirGL rendered logical width 819",
                                 "virtio-gpu: VirGL rendered logical width 682")
                if ((arguments.settings or mode_test) and
                        re.findall(r"VirGL rendered logical width (\d+)", output) != [str(width)]):
                    raise SceneCtlError(f"expected native DPI composition across scale changes, see {serial_log}")
                if ("command timeout" in output or "readback mismatch" in output or
                        output.count("VirGL lost, continuing") != int(lose_renderer) or
                        output.count("virtio-gpu: reset failed, resources remain pinned") != int(lose_renderer)):
                    raise SceneCtlError(f"VirGL transfer or recovery failure, see {serial_log}")
            irq = re.search(r"virtio-gpu: first present, MSI-X interrupts (\d+)", output)
            if not irq or (int(irq[1]) == 0) != arguments.pic:
                raise SceneCtlError(f"virtio-gpu completion or display failure, see {serial_log}")
            if gpu_loss:
                expected += ("virtio-gpu: presentation failed", "virtio-gpu: reset failed, resources remain pinned",
                             "Desktop display lost, switching to COM1", "Recovery console: COM1 input on IRQ 4",
                             "SceneOS serial console")
                if (output.count("Console shell exited") != 2 or "Console shell fault" in output or
                        "Init process reaped" in output or output.count("ELF64 entry: /bin/init") != 1):
                    raise SceneCtlError(f"failed shell recovery after display loss, see {serial_log}")
    if arguments.lapic_scheduler and not (arguments.exception or arguments.page_fault):
        if arguments.pic:
            expected += ("Local scheduler unavailable, retaining PIT",)
        else:
            expected += ("Local timer ARAT:",)
            if "Scheduler watchdog switched to PIT" in output:
                raise SceneCtlError("local scheduler stopped during normal use")
    if arguments.net:
        expected += ("netd IPv4 service ready", "netd DHCP lease acquired",
                     "virtio-rng: polling ready" if arguments.pic else "virtio-rng: MSI-X ready",
                     "e1000: polling ready" if arguments.net == "e1000" else
                     "virtio-net: polling ready" if arguments.pic else "virtio-net: MSI-X ready")
        if arguments.network:
            data_disk.verify_volume(data_path, {"REQUEST.TXT": b"MY REQUEST\n", "REPLY.TXT": b"response\n"})
            expected += ("PCI config: CF8/CFC" if arguments.pci_ports else "PCI ECAM windows: 1",)
            if arguments.net == "virtio" and not arguments.pic:
                expected += ("Network MSI-X delivery verified",)
            elif "Network MSI-X delivery verified" in output:
                raise SceneCtlError("unexpected network interrupts on a polling queue")
            expected += ("Entropy bounds and replenishment verified",
                         "TCP local connect, listen, isolation, backpressure and half close verified",
                         "TCP wire client, retransmission, persist, wrapped sequence and FIN verified",
                         "TCP wire listener and peer close verified",
                         "TCP shell pipes and FAT32 request and reply verified",
                         "Entropy short reads verified", "DNS source, question, compression, retry and aliases verified",
                         "Network service permissions and socket reclamation verified",
                         "Network datagrams, routing and bounds verified",
                         "Network commands and renewal verified", "netd DHCP lease renewed",
                         "Network lease expiry, reacquisition and handle invalidation verified",
                         "Reply from 198.51.100.10", "Incoming datagram from peer",
                         "IPv4 192.0.2.15  mask 255.255.255.0", "Gateway 192.0.2.1  DNS 192.0.2.2",
                         "Network service exit: 0", "Network service fault: 0", "Network DMA released")
        if ("Network service exit" in output and not arguments.network) or "Network queue stopped" in output:
            raise SceneCtlError("network service or device failed")
    if arguments.windows:
        expected += ("Desktop reaped calculator",)
    if arguments.launcher:
        expected += ("Desktop reaped calculator", "Desktop reaped browse", "Desktop reaped counter",
                     "Desktop reaped terminal", "Terminal reaped shell")
    if "Automation service fault" in output:
        raise SceneCtlError("automation service terminated unexpectedly")
    if arguments.automation:
        expected += ("Desktop reaped calculator",)
        header = b'{"protocol":"scene.ai/1","request_id":"cli","ok":'
        data_disk.verify_volume(data_path, {
            "A": b"hello\n", "B": b"hello\n",
            "L": header + b'true,"result":{"visible":2,"minimized":0}}\n',
            "D": header + b'false,"error":"denied"}\n',
            "C": header + b'true,"result":{"created":true,"confirmation_required":true,"bytes":6}}\n',
            "E": header + b'false,"error":"already_exists"}\n',
            "T": b"ai: request timed out\n",
        })
    if arguments.bidi:
        expected += ("Desktop reaped browse",)
        data_disk.verify_volume(data_path, {"ببب": "سلام\n".encode()})
    if arguments.phrases:
        expected += ("Desktop reaped browse",)
        data_disk.verify_volume(data_path, {"背景": "你好世界\n".encode()})
    if arguments.codepoints:
        expected += ("Desktop reaped browse",)
        data_disk.verify_volume(data_path, {
            "\U00020000\U00030000e\u0301": "\U00010400\U0001F680\n".encode(),
            "1": "e\u0301\n".encode(),
        })
    if arguments.shortcuts:
        if getattr(arguments, "reboot", False):
            expected += ("Desktop loaded icon layout",)
            data_disk.verify_volume(data_path, {"ICONS.CFG": b"1\n"})
        else:
            expected += ("Desktop reaped browse", "Desktop reaped settings")
            # Files moved to the last column, second row. All other slots
            # must keep their original application identities.
            record = struct.pack("<8s12B", b"SCICON01", 1, 0, 4, 0, 2, 0,
                                 (width - 16) // 120 - 1, 1, 3, 0, 0, 0)
            checksum = 2166136261
            for byte in record:
                checksum = ((checksum ^ byte) * 16777619) & 0xffffffff
            data_disk.verify_volume(data_path, {"ICONS.CFG": record + struct.pack("<I", checksum)})
    if arguments.settings:
        expected += ("Desktop reaped settings",)
        if getattr(arguments, "reboot", False):
            expected += ("Desktop loaded preferences",)
            data_disk.verify_volume(data_path, {"SCENE.CFG": b"1\n"})
        else:
            record = struct.pack("<8s5I", b"SCENEUI1", 1, 150, 3, 0, 100)
            checksum = 2166136261
            for byte in record:
                checksum = ((checksum ^ byte) * 16777619) & 0xffffffff
            data_disk.verify_volume(data_path, {"SCENE.CFG": record + struct.pack("<I", checksum)})
    if arguments.clipboard:
        expected += ("Desktop reaped calculator", "Desktop reaped browse")
        data_disk.verify_volume(data_path, {"a" * 95 + "你好": b""})
    if arguments.drag_drop:
        expected += ("Desktop reaped browse",)
        data_disk.verify_volume(data_path, {"1 2": b"5\n", "A": b"", "A/1 2": b"5\n",
                                           "A/3": b"4\n", "A/B": b"", "A/B/3": b"4\n"})
    if arguments.file_manager:
        expected += ("Desktop reaped browse",)
        data_disk.verify_volume(data_path, {"HELLO": b"", "HELLO/1": b"5\n", "HELLO/你好": b"5\n",
                                           "2": (ROOT / "third_party/text/width.bin").read_bytes()})
    if (arguments.desktop and not gpu_loss) or arguments.windows:
        expected += ("Desktop reaped counter", "Terminal reaped shell", "Desktop reaped terminal")
    if desktop_test and arguments.cpus > 1 and not arguments.pic:
        expected += (f"Display copy CPUs: {arguments.cpus}", "Display worker threads joined")
    if arguments.audio:
        if "HDA playback stopped" in output or "HDA retained" in output:
            raise SceneCtlError("HDA stopped unexpectedly")
        expected += ("PCI config: CF8/CFC" if arguments.pci_ports else "PCI ECAM windows: 1",
                     "HDA reset, DMA and interrupt release verified",
                     "HDA output: polling ready" if arguments.pic else "HDA output: MSI ready",
                     "Audio ownership, capacity and fault cleanup verified",
                     "Audio blocking producers and partial drain verified",
                     "Audio WAV file, pipe and idle restart verified", "All audio queues reclaimed")
    if arguments.toolchain or arguments.packages or arguments.files or arguments.shell or arguments.audio or arguments.network:
        expected += ("Process and file slab reclamation: verified",)
    if arguments.toolchain:
        expected += ("Native compiler rebuilt itself byte for byte",
                     "Local-exec TLS and dynamic errno verified",
                     "Linked static compiler, shell and cross-file TLS with original libc",
                     "cc link  missing _start", "invalid TLS relocation", "unsupported TLS layout",
                     "thread-local function", "conflicting global type", "thread-local storage too large",
                     "insufficient TLS for runtime", "missing closing parenthesis",
                     "Guest header guards, unsigned math and nested ABI layout verified",
                     "invalid include path", "recursive macro", "static assertion failed",
                     "duplicate or excessive member", "unterminated conditional", "unknown member",
                     "conflicting function type", "Six system commands built from original sources and executed",
                     "cat: no such file /data/missing", "usage: wc [-c] < file",
                     "Relinked compiler identical, cross-file globals and private names verified",
                     "Missing, duplicate, malformed and conflicting link inputs rejected",
                     "cc link  missing main", "cc /data/first.o  duplicate symbol", "undefined variable",
                     "cc /data/sh.spk  expected x86-64 relocatable ELF", "invalid section table", "invalid object section",
                     "invalid object relocations", "invalid object symbol", "unterminated object strings",
                     "invalid relocation range", "unsupported object relocation", "invalid named addend",
                     "invalid local addend", "Invalid assembly rejected without publishing objects",
                     "assembly operand width mismatch", "undefined assembly label", "interrupt vector out of range",
                     "conflicting assembly label", "missing assembly global", "address displacement overflow",
                     "Assembled all normal kernel units from SDK sources",
                     "unterminated assembly conditional", "invalid assembly repetition",
                     "unterminated assembly block", "assembly expression overflow",
                     "assembly nesting limit", "invalid macro argument", "unexpected macro argument",
                     "invalid assembly table target", "expected dq in read-only data",
                     "byte immediate overflow", "assembly expansion budget exceeded",
                     "Guest-built shell ran commands, pipelines, redirection, cd and exit",
                     "sh: syntax error", "sh: cannot run command", "cat: no such file /data/notthere",
                     "too many array initializers", "zero divisor in array bound", "array bound out of range",
                     "incompatible pointer difference", "unknown variable",
                     "Generated PIE recursion, arguments, arrays and pipes verified",
                     "Compiler diagnostics and exclusive output publication verified",
                     "nesting limit", "zero byte in source", "source exceeds 128 KiB",
                     "output exists or cannot be published", "undefined function")
    if arguments.packages:
        if getattr(arguments, "reboot", False):
            expected += ("FAT32 recovered sectors: 2", "Recovered package history, rollback and incompatible ABI majors verified",)
        else:
            expected += ("Package transactions, rejected upgrades and private runtimes verified",
                         "Concurrent unrelated changes accepted and consulted runtime rewrites rejected",
                         "store changed  /data/Packages/scene-units@2",
                         "Manifest binding and lib, store, user and system search order verified",
                         "package format or checksum", "release already installed", "SONAME mismatch")
    if arguments.shell:
        expected += ("ABI discovery, frozen shell, filters, PIE and package verified",)
        expected += tuple("ld-scene  " + error for error in link_check.ERRORS)
        expected += ("ELF dependencies, constructors, dynamic TLS, RELRO, NX and rejection verified",)
        stream_cpus = 1 if arguments.pic else (1 << arguments.cpus) - 1
        expected += (
            f"Pipe read CPU mask: {stream_cpus}",
            f"Pipe write CPU mask: {stream_cpus}",
            f"Archive read CPU mask: {stream_cpus}",
            "All shell pipes reclaimed",
            "Service FIFO, sender identity, cycles, expiry, faults and revocation verified",
            "Automation identity, JSON, scopes, retries, preview and private audit verified",
            "Isolated intent classifier, held-out labels, scores, margins and refusal verified",
            "Shared archive offsets and concurrent pipe readers and writers verified",
            "Shell multi-stage pipeline and FAT32 redirection verified",
            "Shell mkdir, ls -p, rm and rmdir verified",
            "Shell cp and mv, binary payloads and collision protection verified",
            "Shell quoted Unicode paths and 765-byte component verified",
            "Shell sleep deadlines, bounds and pipeline EOF verified",
            "Shell double arithmetic, rounding, errors and pipeline verified",
            "Pipe EOF, broken pipe, backpressure and descriptor cleanup verified",
            "PCI snapshot ABI and lspci verified",
            "CPU affinity, spawn inheritance and pinned pipeline verified",
            "Interactive shell command stream verified",
        )
    if arguments.files:
        disk_cpus = 1 if arguments.pic else (1 << arguments.cpus) - 1
        expected += (
            "Concurrent FAT32 shared append and isolated reader offsets verified",
            f"FAT32 read CPU mask: {disk_cpus}",
            f"FAT32 write CPU mask: {disk_cpus}",
        )
        if getattr(arguments, "reboot", False):
            expected += ("FAT32 recovered sectors: 4", "FAT32 resumed cluster release: 14")
        expected += (
            "Found FAT32 file after reboot" if getattr(arguments, "reboot", False)
            else "FAT32 file created across three clusters",
            "Nested archive directories and header lookup verified",
            "FAT32 data, shared offsets and checked reads verified",
            "VFS paths, truncation, inheritance and directory growth verified",
            "Nested directories, deletion, slot reuse, inherited handles and stat verified",
            "FAT32 rename, reparent, ancestor guards and exclusive publication verified",
            "FAT32 UTF-16 boundaries, Unicode folds, aliases and long moves verified",
            "Directory revisions across aliases, rewrites, moves and publication verified",
            "Guarded file actions rejected stale selections after replacement and rewrite",
            "Stable readers, inherited handles, aliases and directory indices verified",
            "Tracked copy rejected destination replacement and discarded staging",
            "Files long Unicode name, editor capacity and preview paging verified",
            "Found FAT32 Unicode names after reboot" if getattr(arguments, "reboot", False)
            else "Created FAT32 Unicode names and aliases",
            "Found nested FAT32 archive after reboot" if getattr(arguments, "reboot", False)
            else "Created nested FAT32 archive",
        )
    if "[PANIC]" in output:
        raise SceneCtlError("kernel panic during serial smoke test: " + output.split("[PANIC]")[-1][:150])
    if arguments.disk == "ahci" and not (arguments.exception or arguments.page_fault or arguments.thread_guard):
        expected += ("AHCI: polling ready" if arguments.pic else "AHCI: MSI ready",)
        if arguments.block:
            expected += ("AHCI identity, injected read and write errors and same-disk recovery: verified",
                         "Block read failed at LBA: 71", "Block write failed at LBA: 72")
            if output.count("AHCI reset and disk re-identification complete") != 2:
                raise SceneCtlError("expected two AHCI recoveries")
            count = re.search(r"AHCI interrupts: (\d+)", output)
            if not count or (int(count[1]) == 0) != arguments.pic:
                raise SceneCtlError("unexpected AHCI interrupt count")
        elif "AHCI reset and disk" in output or "AHCI offline" in output:
            raise SceneCtlError("unexpected AHCI recovery")
        if "AHCI resources retained" in output:
            raise SceneCtlError("incomplete AHCI shutdown")
    if arguments.disk == "virtio" and not (arguments.exception or arguments.page_fault or arguments.thread_guard):
        expected += ("Virtio block: polling queue ready" if arguments.pic else
                     "Virtio block: MSI-X queue ready",)
        if arguments.block:
            if readonly.read_bytes() != probe:
                raise SceneCtlError("read-only virtio probe disk changed")
            expected += ("Virtio read-only, injected EIO and reset: verified",)
            count = re.search(r"Virtio block interrupts: (\d+)", output)
            if not count or (int(count[1]) == 0) != arguments.pic:
                raise SceneCtlError("unexpected virtio completion interrupt count")
    if arguments.block:
        driver = {"virtio": "Virtio block", "ata": "ATA PIO", "ahci": "AHCI"}[arguments.disk]
        expected += ("PCI config: CF8/CFC" if arguments.pci_ports else "PCI ECAM windows: 1",)
        if arguments.slow_disk:
            expected += (f"{driver} delayed writes: observed",
                         "Disk wait yielded CPU and retained cancelled buffer: verified")
        expected += (
            f"Queued block I/O CPU mask: {1 if arguments.pic else (1 << arguments.cpus) - 1}",
            f"{driver} test device and sector signature: verified",
            "FAT32 disk full, damaged directories and mirror rejection: verified",
            "FAT32 write/flush cuts checked:",
            "VFAT invalid sequences and interrupted long rename: verified",
            "VFAT fragmented three-sector reuse: verified",
            "FAT32 file cursor, mirror checks, rollback and truncation: verified",
            "FAT32 rollback, interrupted replay and damage rejection: verified",
            "Block range and device identity rejection: verified",
            "Block FIFO, barrier, cancellation and failed batch recovery: verified",
            f"{driver} worker writes, cache flush and readback: verified",
        )
        for lba in (63, 8190):
            expected_disk[lba * 512:(lba + 2) * 512] = bytes(
                (i * 17 + lba) & 255 for i in range(1024)
            )
        if disk.read_bytes() != expected_disk:
            raise SceneCtlError(f"{driver} test disk differs from expected sector contents")
    if arguments.programs:
        expected += (
            "Archive file and directory capacity and rollback verified",
            "Archive directory conflicts and unordered entries verified",
            "Rejected malformed initramfs and ELF64 images",
            "ELF64 TLS guard pages, legacy image and allocation rollback: verified",
            "Anonymous page rollback and image collision protection: verified",
            "Linker seal bounds, overlap rollback and immutable permissions: verified",
            "User anonymous isolation, guards, reuse and NX: verified",
            "User monotonic sleep: verified",
            "User full argument vector and length bounds: verified",
            "User TLS template, zero fill, errno and peer isolation: verified",
            "User TLS lower guard fault: verified",
            "User parent received child IPC and recovered fault status",
            "Adopted user child completed",
            "ELF64 process trees and orphan reclamation: verified",
            "Desktop checked invalid mode and blit buffers",
            "Desktop checked composition bounds and layer faults",
            "Desktop checked projection bounds and overlay faults",
            "Desktop pinyin candidates and bounds: verified",
            "Pinyin lookup and prefix order for 48068 phrases: verified",
            "Desktop registration and event pressure: verified",
            "Desktop clipboard transfers, authorization and pressure: verified",
            "Desktop drag routing, timeout, stale peers and pressure: verified",
            "Desktop settings permissions, record integrity and scale edges: verified",
            "Desktop supplementary glyphs and Unicode entry: verified",
            "Unicode 16: 1093 grapheme tests and 19965 NFC tests passed",
            "Unicode 16: 770241 bidi class and 91707 bidi character cases passed",
            "Desktop positioned glyph clipping and invalid requests: verified",
            "Terminal rejected incomplete input: verified",
            "Desktop raw and legacy input retry: verified",
        )
    if arguments.ipc:
        expected += (
            "Mailbox blocking, FIFO wrap and checked user buffers: verified",
            "Mailbox deadline, permission revocation and peer exit: verified",
            f"Mailbox direct send and receive CPU mask: {1 if arguments.pic else (1 << arguments.cpus) - 1}",
            "Mailbox eight blocked senders, ordered drain and receiver teardown: verified",
            "User IPC: verified",
        )
    if arguments.process:
        for trap, observation in (
            ("DIVSD #XM", "ZE and positive infinity"),
            ("LDMXCSR #GP", "reserved bit read back"),
        ):
            if output.count(f"{trap} delivered") == 2:
                continue
            detail = f"{trap} missing with {observation}"
            if arguments.accel != "tcg" or output.count(detail) != 2:
                raise SceneCtlError(f"{arguments.accel} did not verify {trap} in both rounds")
            print(f"WARNING: TCG {detail}. Verify with --accel whpx or --accel kvm.")
        expected += (
            "Process loader and stack guard rollback: verified",
            "User syscalls and preempted private busy loops: verified",
            "Blocking wait and single-consumer exit: verified",
            "User faults isolated from a surviving peer: verified",
            "x87 MMX XMM0-15 state, preemption, #MF and FXSAVE #GP: verified",
            "Distinct FS bases and GS selectors across timer preemption: verified",
            f"User migration AP mask: {0 if arguments.pic else (1 << arguments.cpus) - 2}",
            "User affinity, preemption, syscall and fault handoffs: verified",
            "Process stack, root and heap reclamation: verified",
            "User process lifecycle: verified",
        )
    if arguments.pci:
        expected += ("PCI config: CF8/CFC" if arguments.pci_ports else "PCI ECAM windows: 1",)
        if not arguments.pic:
            expected += ("PCI MSI-X ownership and restoration: verified",)
        expected += ("ACPI ranges, MCFG, device pages and PCI layouts: verified",
                     "PCI exclusive claims, MMIO, DMA and rollback: verified",
                     "HID rollover, repeat, packed axes and descriptor rejection: verified",
                     "xHCI control transfer error: 6",
                     "xHCI full-speed ring wraps, pending endpoint removal and restart: verified",
                     "PCI concurrent config and reclamation: verified")
    if arguments.smp:
        expected += (
            "MADT processor identities, overrides and GSI ranges: verified",
            "Independent AP stacks and shared kernel root: verified",
            "Monotonic clock handoff across all CPUs: verified",
            "Concurrent heap, slab and physical allocations: verified",
            "Remote TLB invalidation and frame reuse: verified",
            "SMP memory test: verified",
            "AP timer preemption, nested deferral and jobs: verified",
            "PIT watchdog recovered stopped AP timer: verified",
            f"Unpinned CPU coverage: {(1 << arguments.cpus) - 2}",
            "AP load distribution, affinity, registers and heap: verified",
            "Unpinned TSS stack snapshots across dispatch: verified",
            "Mixed BSP/AP FIFO, remote wake and cancellation: verified",
            "AP timed wait, spurious wake and interruptible sleep: verified",
            "Wake and cancellation before AP stack switch: verified",
            "Remote wake before BSP stack switch: verified",
            "AP exit, BSP join and stack reclamation: verified",
            "Full, partial and exhausted worker slots: verified",
        )
        if arguments.cpus > 2:
            expected += ("AP migration through every secondary CPU: verified",)
    if arguments.heap:
        expected += (
            "Partial heap growth rollback across page tables: verified",
            "Heap coalescing and exact tail reclamation: verified",
            "Heap capacity and rejection without leaks: verified",
            "Kernel heap self-test: verified",
            "Slab alignment, reuse and ownership: verified",
            "Slab allocation and page reclamation: verified",
        )
    if arguments.physical:
        expected += (
            "Reserved pages survived bitmap placement: verified",
            "Aligned extents, fragmentation and atomic release: verified",
            "Physical exhaustion and recovery: verified",
            "Physical memory self-test: verified",
        )
    if arguments.address_space:
        expected += (
            "Shared kernel table pruning and root synchronization: verified",
            "Private mapping rollback and table reclamation: verified",
            "Cross-page user copy validation: verified",
            "Private roots, shared kernel and blocked lifetime: verified",
            "Shared address space pins and creation rollback: verified",
            "Timer preemption across private roots: verified",
            "Private address spaces: verified",
        )
    if arguments.ring3:
        expected += (
            "User mapping permissions and guards: verified",
            "Ring 3 interrupt frames on distinct worker stacks: verified",
            "Ring 3 PIT delivery and user return: verified",
            "Ring 3 code write, supervisor read, guard and NX faults: verified",
            "Ring 3 leaf and worker reclamation: verified",
            "Ring 3 round trip: verified",
        )
    if arguments.thread_preempt:
        expected += (
            "Non-yielding workers and interrupt register restore: verified",
            "Weighted timer dispatch with busy workers: verified",
            "Timer worker and bootstrap entry stack selection: verified",
            "Deferred preemption at outermost leave: verified",
            "Wait timeout during CPU-bound work: verified",
            "Input IRQ wake with a CPU-bound peer: verified",
            "Preempted IRQ owner and exclusive dispatch: verified",
            "Preemptible physical pages, mappings and heap: verified",
            "Preemptible shared slab cache: verified",
            "Timer preemption stop and restart: verified",
            "Timer worker preemption: verified",
        )
    if arguments.thread_idle:
        expected += (
            "Idle bootstrap context and ready dispatch: verified",
            "Idle interrupt wait and deadline expiry: verified",
            "Idle timer callback wake and bounded dispatch: verified",
            "Timer growth failure and IRQ reserve: verified",
            "Timer cancellation, ordering and segment reclamation: verified",
            "Timer growth under preemption: verified",
            "BSP idle self-test: verified",
        )
    if arguments.threads:
        expected += (
            "Thread API rejection and bootstrap yield: verified",
            "Thread partial stack allocation rollback: verified",
            "Thread round-robin execution order: verified",
            "Thread callee-saved registers and stack alignment: verified",
            "Thread stack isolation and guard mappings: verified",
            "Thread capacity, exit, stale IDs and page reclamation: verified",
            "Thread IRQ exclusion and PIT progress: verified",
            "Nested scheduling exclusion with PIT enabled: verified",
            "Thread growth guard and heap failure rollback: verified",
            "Thread table growth and trailing group reclamation: verified",
            "Worker entry stacks and bootstrap RSP0 restoration: verified",
            "Thread workers completed: 96",
            "Weighted dispatch and bootstrap timer progress: verified",
            "Worker priority updates and low-only idle: verified",
            "Cooperative kernel threads: verified",
        )
    if arguments.thread_wait:
        expected += (
            "Wait queue FIFO and predicate recheck: verified",
            "Wait queue atomic condition and IRQ-safe wake: verified",
            "FIFO waits across worker growth, shrink and reuse: verified",
            "Wait deadlines and FIFO across expiry: verified",
            "Wait cancellation and slot reuse: verified",
            "Worker sleep, join and exit ownership: verified",
            "Join cancellation, deadline, cycle and reuse: verified",
            "Input timeout and cancellation preserve events: verified",
            "Input worker blocked before IRQ injection: verified",
            "Blocking input events consumed: 7",
            "Input events dropped: 0",
            "IRQ-to-thread input wakeups: verified",
            "IRQ input subscribers, filters and slow reader: verified",
            "Freestanding byte operations and overlap: verified",
            "Input subscriber deadlines, closure and reuse: verified",
            "Input subscriber delivery under primary overflow: verified",
            "Input reserve rollback and FIFO growth: verified",
            "Input bounded overflow and quiet reclamation: verified",
            "Thread wait and input wakeup: verified",
        )
    if arguments.text_input:
        expected += (
            "Text layout edge cases: verified",
            "UTF-8 scalar boundaries: verified",
            "AltGr and Latin dead keys: verified",
            "Streaming UTF-8 scalar range and recovery: verified",
            "PS/2 text sequence: aAAa!b Z",
            "PS/2 text event count: 8",
            "Input events dropped: 0",
            "Text key presses/releases and shortcuts: verified",
            "PS/2 text input: verified",
        )
    if arguments.mouse_wheel or arguments.mouse_basic or arguments.mouse_explorer:
        protocol = "standard (3 bytes)" if arguments.mouse_basic else "IntelliMouse (4 bytes)"
        count = 7 if arguments.mouse_basic else 9
        if arguments.mouse_explorer:
            protocol = "Explorer (4 bytes, 5 buttons)"
            count = 15
            expected += ("PS/2 side buttons and horizontal scroll: verified",)
        verification = "basic motion/buttons" if arguments.mouse_basic else "wheel/motion/buttons"
        expected += (
            f"PS/2 mouse protocol: {protocol}",
            "PS/2 mouse negotiation/fallback failures: verified",
            "PS/2 mouse packet/sign/button boundaries: verified",
            "PS/2 runtime polling rejection: verified",
            f"PS/2 pointer event count: {count}",
            "Input events dropped: 0",
            f"PS/2 {verification}: verified",
        )
    if arguments.lapic_timer:
        expected += ("Local timer arithmetic boundaries: verified",)
        if not arguments.tsc_clock:
            expected += ("PIT cadence against HPET: verified",)
        if arguments.pic:
            expected += ("Local timer unavailable: PIT fallback verified",)
        else:
            reference = "PIT" if arguments.tsc_clock else "HPET"
            expected += (
                f"Local timer calibration reference: {reference}",
                "Local timer counter frequency Hz:",
                "Local timer periodic interrupts:",
                "Local timer periodic delivery/stop: verified",
                "Local timer one-shot delivery: verified",
                "Local timer pending interrupt drain/rearm: verified",
                "PIT compatibility ticks: verified",
                "Local timer preemption without IRQ0: verified",
                "Local timer idle wait and callback without IRQ0: verified",
                "Local timer stall and PIT recovery: verified",
            )
    allowed_failure = ("virtio-gpu: initialization failed" if arguments.gpu_fallback == "memory" else
                       "virtio-gpu: presentation failed" if gpu_loss else None)
    if any(output.count(marker) != int(marker == allowed_failure) for marker in desktop_check.FAILURES):
        raise SceneCtlError("desktop or window client failed during serial smoke test")
    if "[EXCEPTION]" in output and not (
        arguments.exception or arguments.page_fault or arguments.thread_guard
    ):
        raise SceneCtlError("unexpected processor exception during serial smoke test")
    missing = [text for text in expected if text not in output]
    if missing:
        raise SceneCtlError(
            "serial smoke test missed: " + ", ".join(missing)
        )
    if arguments.toolchain:
        linker = find_tool("lld")
        if not linker:
            raise SceneCtlError("LLVM linker required to verify guest objects")
        programs, units = toolchain_check.verify(data_path, linker)
        shutil.copy2(serial_log, build_directory / "toolchain-first-boot.log")
        # Start from the ordinary kernel configuration and a new data disk.
        # Relink that configuration with every NASM object replaced and
        # boot the result with the verified guest-built static programs.
        second = parser().parse_args(["smoke", "--preset", arguments.preset, "--console",
                                      "--cpus", str(arguments.cpus), "--timeout", str(arguments.timeout)])
        second.disk = arguments.disk
        second.lapic_scheduler = arguments.lapic_scheduler
        second.rebuilt = programs
        second.kernel_asm = units
        second.kernel_sdk = True
        second.relinker = linker
        command_smoke(second)
        after = data_disk.read_volume(build_directory / "toolchain-second-boot.raw")
        if any(after.get(toolchain_check.KERNEL_ASM[name]) != raw for name, raw in units.items()):
            raise SceneCtlError("post-boot kernel assembly differs")
        if after.get("SH.ELF") != programs["bin/sh"]:
            raise SceneCtlError("post-boot shell rebuild differs")
        if after.get("MKINIT.ELF") != programs["bin/mkinit"]:
            raise SceneCtlError("post-boot mkinit rebuild differs")
        if after.get("CC.ELF") != programs["bin/cc"]:
            raise SceneCtlError("post-boot static compiler rebuild differs")
        print("Rebuilt all seven kernel assembly objects byte for byte after reboot")
        print("Guest-built static compiler, shell and libc booted and ran over COM1")
        print("Static compiler, shell and mkinit rebuilt byte for byte after reboot")
        if (after.get("HOLD.ELF") != b"keep\n" or "BAD.ELF" in after or "BAD.CPI" in after or "BAD.SPK" in after or
                any(k.endswith((".CCT", ".MKT")) for k in after)):
            raise SceneCtlError("failed kernel or archive build changed the disk or left staging files")
        tiny = initramfs_bytes({"bin/init": (build_directory / "bin" / "init.elf").read_bytes(),
                                "share/new": b"keep\n", "share/empty": b""})
        if after.get("TINY.CPI") != tiny or not after.get("BOOT.CPI"):
            raise SceneCtlError("custom newc archive mismatch or missing boot archive")
        if after.get("MAPPED.CPI") != tiny:
            raise SceneCtlError("mixed line endings or UTF-8 source failed in newc map")
        sources = toolchain_check.archive_lists()
        sources["bin/init"] = (build_directory / "bin/init.elf").read_bytes()
        maximum = initramfs_bytes({name: sources[path[1:]] for name, path in toolchain_check.capacity_map()})
        if after.get("MAX.CPI") != maximum:
            raise SceneCtlError("full replacement map produced incorrect contents")
        print(f"Verified {newc.FILES} replacements from a {newc.LIST_LIMIT}-byte map")
        full = build_directory / "media-root/boot/initramfs.cpio"
        if after.get("FULL.CPI") != full.read_bytes():
            raise SceneCtlError("guest repack of the full boot archive differs")
        print(f"Guest rebuilt {newc.FILES} files and {newc.DIRECTORIES} implicit directories byte for byte")
        users, user_tests = toolchain_check.verify_users(after, build_directory, linker)
        programs.update(users)
        if not after.get("KERNEL.ELF"):
            raise SceneCtlError("missing guest-linked kernel")
        if after.get("AR.ELF") != after["KERNEL.ELF"]:
            raise SceneCtlError("multi-member archive changed the kernel")
        print("Source-only kernel build matches the two-member assembly archive link")
        if not after.get("CHECK.ELF") or not after.get("EMPTY.O") or not after.get("TABLE.O"):
            raise SceneCtlError("missing boundary kernel link")
        if not after.get("ADDRESS.O"):
            raise SceneCtlError("missing null pointer initializer test")
        toolchain_check.check_cleared_address(after["ADDRESS.O"])
        lapic = arguments.lapic_scheduler
        pools = toolchain_check.reference_tables(build_directory, find_tool("clang"), lapic=lapic)
        native_c = toolchain_check.kernel_c_objects(after, pools, lapic=lapic)
        toolchain_check.link_kernel(build_directory, units, linker, after["CHECK.ELF"],
                                    native_c, extra=(after["TABLE.O"], after["EMPTY.O"]))
        shutil.copy2(serial_log, build_directory / "toolchain-second-boot.log")
        # These instrumentation builds keep the normal guest objects but
        # require a fresh LLD link with the original CMake test harnesses.
        variants = {name: toolchain_check.kernel_c_objects(after, pools, test=name, lapic=lapic)
                    for name in toolchain_check.test_objects(lapic)}
        for label in ("physical", "address-space", "heap", "threads", "thread-preempt",
                      "thread-idle", "smp", "process", "programs", "thread-wait", "text-input",
                      "exception", "page-fault", "thread-guard", "pic", "lapic-timer",
                      "pci", "pci-ports", "block-ata", "block-virtio", "block-ahci",
                      "block-virtio-pic", "block-ahci-pic", "network-virtio", "network-e1000",
                      "network-virtio-pic", "network-e1000-pic", "audio", "audio-pic", "usb-pic", "gpu-pic",
                      "files", "shell", "ipc", "ipc-pic", "packages"):
            # Several boots share a set of instrumented objects. Keep all
            # other production units, including the PCI bus driver, unchanged.
            family, _, device = label.partition("-")
            devices = ("block", "network", "pci", "audio", "usb", "gpu")
            test = family if family in devices or family == "ipc" else label
            if test == "pic":
                flags = ["--pic", "--thread-preempt"]
            elif test == "usb":
                flags = ["--desktop", "--usb", "mouse"]
            elif test == "gpu":
                flags = ["--desktop", "--virtio-gpu"]
            else:
                flags = ["--" + test]
            if test == "network":
                flags.extend(("--net", device.removesuffix("-pic")))
            if label == "pci-ports":
                flags.append("--pci-ports")
            if label == "ipc-pic":
                flags.append("--pic")
            elif label.endswith("-pic"):
                flags.extend(("--pic", "--pci-ports"))
            minimum = 2 if test in devices or test in ("files", "shell", "packages") else 1
            if label in ("smp", "block-ata", "network-virtio", "audio"):
                minimum = 4
            if label == "ipc":
                minimum = 8
            stress = parser().parse_args(["smoke", "--preset", arguments.preset, *flags,
                                          "--cpus", str(max(arguments.cpus, minimum)), "--timeout", str(arguments.timeout)])
            stress.disk = device.removesuffix("-pic") if stress.block else arguments.disk
            stress.slow_disk = stress.block
            stress.lapic_scheduler = label == "smp" or (arguments.lapic_scheduler and not stress.lapic_timer)
            if stress.lapic_timer:
                # Keep offline MADT entries while exercising delivery, drain and PIT recovery.
                stress.cpu_slots = 8
            stress.no_hpet = label in ("smp", "ipc-pic")
            if stress.process or (stress.ipc and not stress.pic):
                stress.accel = arguments.accel
            stress.rebuilt = {**programs, **user_tests.get(test, {})}
            stress.kernel_asm = units
            stress.relinker = linker
            # Match the guest C configuration to the selected CMake test.
            stress.entry_test = "thread-preempt" if test == "pic" else test
            stress.kernel_c = variants.get(stress.entry_test, native_c)
            if stress.pic:
                # The harness and PIC fallback select independent defines.
                stress.kernel_c = {**stress.kernel_c, "interrupts.c": variants["pic"]["interrupts.c"]}
            stress.native_tests = True
            # These tests add their own executables or fixtures to the boot filesystem.
            if not (stress.programs or stress.network or stress.audio or stress.files or
                    stress.shell or stress.packages):
                stress.guest_archive = after["BOOT.CPI"]
            command_smoke(stress)
            if stress.files or stress.packages:
                shutil.copy2(build_directory / f"{label}-first-boot.log",
                             build_directory / f"toolchain-{label}-first-boot.log")
            shutil.copy2(serial_log, build_directory / f"toolchain-{label}-boot.log")
            if stress.audio:
                shutil.copy2(build_directory / "audio-test.wav", build_directory / f"toolchain-{label}.wav")
            if label == "pci-ports":
                pci_check.compare_access_paths(build_directory / "toolchain-pci-boot.log", serial_log)
        # Reuse the exact same guest outputs with fresh disks. The USB boot
        # disables i8042, so it cannot cover the PS/2 or COM1 receive paths.
        # Remove the HPET device on the first COM1 boot to test runtime fallback
        # without recompiling the guest kernel with a different configuration.
        boots = [("tsc", ["--console"]), ("serial", ["--console"]),
                 ("serial-virtio", ["--console", "--net", "virtio"]),
                 ("serial-e1000", ["--console", "--net", "e1000"]),
                 ("ps2", ["--desktop"]), ("usb", ["--desktop", "--usb"]),
                 ("gpu", ["--desktop", "--virtio-gpu", "--usb"])]
        # Neither the ordinary compiler bootstrap nor 2D scanout needs a
        # host OpenGL context. The CI graphics job provides one via Mesa.
        if arguments.toolchain_virgl:
            boots.extend([("virgl", ["--windows", "--virgl", "--usb"]),
                          ("virgl-loss", ["--windows", "--virgl", "--gpu-fallback", "loss"])])
        for label, flags in boots:
            native = parser().parse_args(["smoke", "--preset", arguments.preset, *flags,
                                          "--cpus", str(arguments.cpus), "--timeout", str(arguments.timeout)])
            native.disk = arguments.disk
            native.lapic_scheduler = arguments.lapic_scheduler
            native.no_hpet = label == "tsc"
            native.rebuilt = programs
            native.kernel_asm = units
            native.relinker = linker
            native.guest_kernel = after["KERNEL.ELF"]
            native.kernel_c = native_c
            native.guest_archive = after["BOOT.CPI"]
            command_smoke(native)
            shutil.copy2(serial_log, build_directory / f"toolchain-{label}-boot.log")
        print("Guest-linked kernel and guest newc archive passed TSC/HPET, COM1, TCP, PS/2, USB and virtio-gpu" +
              (", VirGL reset and renderer loss" if arguments.toolchain_virgl else ""))
        return
    if arguments.packages or arguments.files or arguments.settings or arguments.shortcuts:
        if arguments.packages:
            data_disk.verify_volume(data_path, package_check.expected(
                build_directory / "bin", getattr(arguments, "reboot", False)))
        if arguments.files:
            data_disk.verify_test_file(data_path)
        if not getattr(arguments, "reboot", False):
            name = ("files" if arguments.files else "packages" if arguments.packages else
                    "shortcuts" if arguments.shortcuts else "settings")
            shutil.copy2(serial_log, build_directory / (name + "-first-boot.log"))
            if arguments.files:
                data_disk.interrupt_test_file(data_path)
            if arguments.packages:
                data_disk.interrupt_package_switch(data_path)
            arguments.reboot = True
            command_smoke(arguments)
            return
    print(f"Serial smoke test passed: {serial_log}")


def command_clean(arguments: argparse.Namespace) -> None:
    cmake = find_tool("cmake")
    directory = checked_build_directory(arguments.preset)
    if cmake is None:
        raise SceneCtlError("CMake was not found")
    if not directory.is_dir():
        print(f"Nothing to clean for preset {arguments.preset}")
        return
    run([cmake, "--build", str(directory), "--target", "clean"])


def parser() -> argparse.ArgumentParser:
    result = argparse.ArgumentParser(prog="scenectl")
    subcommands = result.add_subparsers(dest="command", required=True)

    doctor = subcommands.add_parser("doctor", help="diagnose host tools")
    doctor.set_defaults(handler=command_doctor)

    bootstrap = subcommands.add_parser(
        "bootstrap",
        help="download pinned project-local boot dependencies",
    )
    bootstrap.add_argument(
        "--yes",
        action="store_true",
        help="accept the displayed project-local download plan",
    )
    bootstrap.set_defaults(handler=command_bootstrap)

    for name, handler in (
        ("configure", command_configure),
        ("build", command_build),
        ("image", command_image),
        ("clean", command_clean),
    ):
        command = subcommands.add_parser(name)
        command.add_argument("--preset", choices=("dev", "release"), default="dev")
        if name in ("configure", "build"):
            command.add_argument(
                "--fresh",
                action="store_true",
                help="regenerate CMake cache after moving the repository",
            )
        if name != "clean":
            command.add_argument("--lapic-scheduler", action="store_true")
        if name == "image":
            command.add_argument("--kernel-sdk", action="store_true",
                                 help="include kernel and user program sources, headers and build scripts in /share/sdk")
            command.add_argument("--audio", action="store_true", help="enable HDA output")
            command.add_argument("--source", type=Path, help="include C or assembly source as /share/input.c")
            command.add_argument("--package", type=Path, help="include an application or library as /share/input.spk")
            command.add_argument("--wav", type=Path, help="include WAV as /share/input.wav with --audio")
            command.add_argument("--usb", action="store_true", help="use xHCI HID input")
            add_device_arguments(command)
            command.add_argument("--console", action="store_true", help="boot to COM1")
            command.add_argument(
                "--image-tool",
                choices=("auto", "xorriso"),
                default="auto",
            )
        command.set_defaults(handler=handler)

    run_command = subcommands.add_parser("run")
    run_command.add_argument("--kernel-sdk", action="store_true",
                             help="include kernel and user program sources, headers and build scripts in /share/sdk")
    run_command.add_argument("--source", type=Path, help="include C or assembly source as /share/input.c")
    run_command.add_argument("--package", type=Path, help="include an application or library as /share/input.spk")
    run_command.add_argument("--wav", type=Path, help="include WAV as /share/input.wav with --audio")
    run_command.add_argument("--audio", nargs="?", choices=("dsound", "sdl", "pa", "alsa", "coreaudio"),
                             const="dsound" if os.name == "nt" else "sdl", help="enable HDA output")
    run_command.add_argument("--usb", nargs="?", choices=("tablet", "mouse"), const="tablet",
                             help="use an xHCI keyboard and tablet or relative mouse without PS/2")
    add_device_arguments(run_command)
    run_command.add_argument("--console", action="store_true", help="use the QEMU serial shell")
    run_command.add_argument("--cpus", type=int, choices=range(1, 9), default=1)
    run_command.add_argument("--lapic-scheduler", action="store_true")
    run_command.add_argument("--preset", choices=("dev", "release"), default="dev")
    run_command.add_argument("--emulator", choices=("qemu", "bochs"), default="qemu")
    run_command.add_argument(
        "--image-tool",
        choices=("auto", "xorriso"),
        default="auto",
    )
    run_command.add_argument(
        "--media",
        choices=("auto", "iso", "directory"),
        default="auto",
        help="auto uses QEMU UEFI directory media if no ISO tool is available",
    )
    run_command.set_defaults(handler=command_run)

    smoke = subcommands.add_parser(
        "smoke",
        help="run a bounded headless QEMU UEFI serial test",
    )
    smoke.add_argument("--preset", choices=("dev", "release"), default="dev")
    add_device_arguments(smoke)
    smoke.add_argument("--toolchain-virgl", action="store_true",
                       help="extend --toolchain with VirGL window reset and loss tests using host OpenGL")
    smoke.add_argument("--gpu-fallback", choices=("memory", "firmware", "loss"),
                       help="limit GPU memory with --headless, keep VGA or lose the live GPU with --desktop, "
                            "or lose VirGL with --settings or --windows")
    smoke.add_argument("--usb", nargs="?", choices=("tablet", "mouse"), const="tablet",
                       help="use only xHCI HID keyboard and tablet or relative mouse")
    smoke.add_argument("--pci-ports", action="store_true", help="force legacy PCI configuration access")
    smoke.add_argument("--cpu-slots", type=int, choices=range(1, 9),
                       help="firmware processor slots, including offline CPUs")
    smoke.add_argument("--cpus", type=int, choices=range(1, 9), help="QEMU CPUs (1, or 4 for --smp)")
    smoke.add_argument("--lapic-scheduler", action="store_true",
                       help="prefer local APIC slices and one-shot idle wakeups, with PIT fallback")
    smoke.add_argument("--timeout", type=int, help="seconds per boot (10, 25 for USB, net, GPU, multiple CPUs, programs or serial console, 45 for packages, files, shell, audio or network, 75 for graphical tests, 240 for VirGL, 600 for toolchain)")
    smoke.add_argument("--slow-disk", action="store_true",
                       help="limit disposable --block media to two write requests per second")
    smoke.add_argument("--accel", choices=("tcg", "whpx", "kvm"), default="tcg",
                       help="use hardware for --process (all SIMD traps required), --programs, --ipc, "
                            "--shell or --smp. Within --toolchain this applies to --process and APIC --ipc")
    fault_tests = smoke.add_mutually_exclusive_group()
    fault_tests.add_argument("--console", action="store_true",
                             help="exercise COM1 and the shell with a usable framebuffer")
    fault_tests.add_argument("--headless", action="store_true",
                             help="boot without VGA or PS/2 and exercise console fallback")
    fault_tests.add_argument("--file-manager", action="store_true",
                             help="drive Files and Terminal on a disposable disk and verify the volume")
    fault_tests.add_argument("--clipboard", action="store_true",
                             help="verify selections and cross-window clipboard transfers through PS/2")
    fault_tests.add_argument("--drag-drop", action="store_true",
                             help="drag paths into Terminal and transfer files across Files windows")
    fault_tests.add_argument("--settings", action="store_true",
                             help="verify scaled input and preferences across two desktop boots")
    fault_tests.add_argument("--codepoints", action="store_true",
                             help="type and verify supplementary Unicode in Terminal and Files")
    fault_tests.add_argument("--phrases", action="store_true",
                             help="verify offline Pinyin phrases and multi-syllable edits")
    fault_tests.add_argument("--bidi", action="store_true",
                             help="verify mixed direction text, Arabic typing, selection and file paths")
    fault_tests.add_argument("--automation", action="store_true",
                             help="review aid requests on the desktop and verify files and window launch")
    fault_tests.add_argument("--display-mode", action="store_true",
                             help="verify the requested scanout, desktop layout and pointer coordinates")
    fault_tests.add_argument("--resize", action="store_true",
                             help="snap, resize, maximize and restore Terminal and verify transcript reflow")
    fault_tests.add_argument("--launcher", action="store_true",
                             help="verify Start search, task previews, per-window menus and keyboard navigation")
    fault_tests.add_argument("--shortcuts", action="store_true",
                             help="drive desktop icons, context menus, DPI reflow and saved layouts across boots")
    fault_tests.add_argument("--windows", action="store_true",
                             help="drive Win shortcuts, Start, overlapping clients and Calculator")
    fault_tests.add_argument(
        "--desktop",
        action="store_true",
        help="drive the ordinary desktop via PS/2 and verify actual QEMU screen pixels",
    )
    fault_tests.add_argument(
        "--network",
        action="store_true",
        help="verify DHCP, ARP, ICMP, UDP, TCP and DNS over a private Ethernet link",
    )
    fault_tests.add_argument(
        "--audio",
        action="store_true",
        help="verify HDA playback via a private QEMU WAV capture",
    )
    fault_tests.add_argument(
        "--toolchain",
        action="store_true",
        help="bootstrap the compiler, link the kernel in SceneOS and boot its USB desktop",
    )
    fault_tests.add_argument(
        "--packages",
        action="store_true",
        help="validate application packages, library search, transactions and rollback across reboots",
    )
    fault_tests.add_argument(
        "--shell",
        action="store_true",
        help="validate the user shell, pipelines, tools and FAT32 redirection",
    )
    fault_tests.add_argument(
        "--files",
        action="store_true",
        help="boot twice on one isolated FAT32 disk and verify stored data and file descriptors",
    )
    fault_tests.add_argument(
        "--block",
        action="store_true",
        help="exercise the selected driver on an isolated disposable virtual disk",
    )
    fault_tests.add_argument(
        "--programs",
        action="store_true",
        help="check malformed ELF and initramfs, user spawn, wait, IPC and orphan reaping",
    )
    fault_tests.add_argument(
        "--ipc",
        action="store_true",
        help="validate process messages, wait deadlines, permissions and peer exit",
    )
    fault_tests.add_argument(
        "--process",
        action="store_true",
        help="validate preemptible user processes, system calls, fault isolation and wait",
    )
    fault_tests.add_argument(
        "--pci",
        action="store_true",
        help="cross-check PCI functions, bridges and BARs against QEMU",
    )
    fault_tests.add_argument(
        "--smp",
        action="store_true",
        help="exercise CPU topology, clocks, TLB shootdowns, allocation, preemption and migration",
    )
    fault_tests.add_argument(
        "--heap",
        action="store_true",
        help="validate heap rollback, capacity, slab ownership and page reclamation",
    )
    fault_tests.add_argument(
        "--physical",
        action="store_true",
        help="validate boot reservations, aligned physical extents and exhaustion recovery",
    )
    fault_tests.add_argument(
        "--address-space",
        action="store_true",
        help="validate shared and private table reclamation, switching and user copies",
    )
    fault_tests.add_argument(
        "--ring3",
        action="store_true",
        help="validate the built-in x86-64 Ring 3 probe and privilege-entry stacks",
    )
    fault_tests.add_argument(
        "--thread-preempt",
        action="store_true",
        help="validate worker preemption, interrupt returns and deferred switching",
    )
    fault_tests.add_argument(
        "--thread-idle",
        action="store_true",
        help="validate the BSP idle loop, deadline wakeups and bounded timer dispatch",
    )
    fault_tests.add_argument(
        "--thread-wait",
        action="store_true",
        help="validate waits, deadlines, cancellation, and PS/2 IRQ wakeups",
    )
    fault_tests.add_argument(
        "--threads",
        action="store_true",
        help="validate cooperative threads, priorities, switching and stack reclamation",
    )
    fault_tests.add_argument(
        "--thread-guard",
        action="store_true",
        help="write a worker stack guard and validate the resulting page fault",
    )
    fault_tests.add_argument(
        "--text-input",
        action="store_true",
        help="validate US layout, Unicode/UTF-8, and injected PS/2 text",
    )
    fault_tests.add_argument(
        "--lapic-timer",
        action="store_true",
        help="validate local timer calibration, delivery, stop, and rearm",
    )
    fault_tests.add_argument(
        "--clock-check",
        action="store_true",
        help="validate CPUID decoding and clock diagnostic boundary cases",
    )
    fault_tests.add_argument(
        "--exception",
        action="store_true",
        help="trigger int3 and validate the exception dispatch path",
    )
    fault_tests.add_argument(
        "--page-fault",
        action="store_true",
        help="write an unmapped address and validate page-fault diagnostics",
    )
    fault_tests.add_argument(
        "--keyboard",
        action="store_true",
        help="inject a key through QEMU and validate PS/2 input delivery",
    )
    fault_tests.add_argument(
        "--mouse",
        action="store_true",
        help="inject motion through QEMU and validate PS/2 pointer delivery",
    )
    fault_tests.add_argument(
        "--mouse-wheel",
        action="store_true",
        help="validate IntelliMouse negotiation, packet boundaries, buttons and scrolling",
    )
    fault_tests.add_argument(
        "--mouse-explorer",
        action="store_true",
        help="verify five-button Explorer input and both scroll axes through QMP",
    )
    fault_tests.add_argument(
        "--mouse-basic",
        action="store_true",
        help="skip wheel negotiation and validate three-byte motion and buttons",
    )
    smoke.add_argument(
        "--tsc-clock",
        action="store_true",
        help="disable HPET and validate the calibrated-TSC fallback",
    )
    smoke.add_argument(
        "--pic",
        action="store_true",
        help="keep the legacy PIC controller and validate compatibility",
    )
    smoke.set_defaults(handler=command_smoke)

    return result


def main() -> int:
    arguments = parser().parse_args()
    try:
        result = arguments.handler(arguments)
        if isinstance(result, Path):
            return 0
        return 0
    except (SceneCtlError, OSError, ValueError) as error:
        print(f"error: {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
